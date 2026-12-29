#include "../../include/NavKit/util/SceneGeometryAssembly.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <ranges>
#include <set>
#include <utility>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/render/Mesh.h"
#include "../../include/NavKit/util/AbsolutionCollision.h"
#include "../../include/NavKit/util/AbsolutionPrim.h"
#include "../../include/NavKit/util/GlacierCollision.h"
#include "../../include/NavKit/util/GlacierPrim.h"
#include "../../include/NavKit/util/Threading.h"

namespace SceneGeometryAssembly {
    namespace {
        using Surface = SceneGeometry::Surface;

        SceneGeometry::Shape alocShape(const std::vector<uint8_t>& data, const bool isAbsolution) {
            if (!isAbsolution) {
                const GlacierCollision::Collision collision = GlacierCollision::parse(data);
                SceneGeometry::Part part;
                // What moves is no part of the level.
                if (collision.type != GlacierCollision::COLLISION_TYPE_RIGID_BODY) {
                    for (const GlacierCollision::Shape& shape : collision.shapes) {
                        part.add(shape.positions, shape.indices);
                    }
                }
                return {std::move(part)};
            }
            SceneGeometry::Part rest{.surface = Surface::Collision};
            SceneGeometry::Part stairs{.surface = Surface::Stairs};
            for (const AbsolutionCollision::Shape& shape : AbsolutionCollision::parse(data)) {
                if (shape.layer != AbsolutionCollision::SHOT_ONLY_LAYER) {
                    (AbsolutionCollision::STAIRS_LAYERS.contains(shape.layer) ? stairs : rest)
                        .add(shape.positions, shape.indices);
                }
            }
            return {std::move(rest), std::move(stairs)};
        }

        /// The levels of detail of @p meshes to have: all of @p lodMask, or only the best that any of them has.
        template <typename Meshes> uint8_t lodsOf(const Meshes& meshes, const uint8_t lodMask, const bool bestOnly) {
            if (!bestOnly) {
                return lodMask;
            }
            uint8_t all = 0;
            for (const auto& mesh : meshes) {
                all |= mesh.lodMask;
            }
            const uint8_t enabled = all & lodMask;
            return static_cast<uint8_t>(enabled & -enabled);
        }

        /// @p matis replaces the materials that the PRIM references, unless it is empty.
        SceneGeometry::Shape primShape(const Resource& prim, const Input& input, const Surface surface,
            const std::vector<std::string>& matis) {
            const std::vector<std::string>& materials = matis.empty() ? prim.references : matis;
            std::map<std::string, SceneGeometry::Part> parts;
            const auto addMeshes = [&](const auto& meshes) {
                const uint8_t lods = lodsOf(meshes, input.lodMask, input.kind == Kind::View);
                for (const auto& mesh : meshes) {
                    if ((mesh.lodMask & lods) == 0) {
                        continue;
                    }
                    // Collision and water are drawn without a texture.
                    const bool hasMaterial = input.kind != Kind::Alocs && surface != Surface::Water &&
                        mesh.materialId < materials.size();
                    const std::string material = hasMaterial ? materials[mesh.materialId] : "";
                    SceneGeometry::Part& part = parts[material];
                    part.surface = surface;
                    part.material = material;
                    part.add(mesh.positions, mesh.indices);
                    if (input.kind != Kind::Alocs) {
                        part.normals.insert(part.normals.end(), mesh.normals.begin(), mesh.normals.end());
                        part.uvs.insert(part.uvs.end(), mesh.uvs.begin(), mesh.uvs.end());
                    }
                }
            };
            if (input.isAbsolution) {
                addMeshes(AbsolutionPrim::parse(prim.data));
            } else {
                addMeshes(GlacierPrim::parse(prim.data));
            }
            SceneGeometry::Shape shape;
            for (SceneGeometry::Part& part : parts | std::views::values) {
                shape.push_back(std::move(part));
            }
            return shape;
        }

        glm::mat4 matrixOf(const Json::Vec3& position, const Json::Rotation& rotation, const Json::Vec3& scale) {
            const glm::quat quaternion(rotation.w, rotation.x, rotation.y, rotation.z);
            const float length = glm::length(quaternion);
            glm::mat4 matrix = length > 0 ? glm::mat4_cast(quaternion / length) : glm::mat4(1.0f);
            matrix[0] *= scale.x;
            matrix[1] *= scale.y;
            matrix[2] *= scale.z;
            matrix[3] = glm::vec4(position.x, position.y, position.z, 1.0f);
            return matrix;
        }

        glm::mat4 matrixOf(const Json::Transform& transform) {
            const auto column = [](const Json::Vec3& axis, const float w) {
                return glm::vec4(axis.x, axis.y, axis.z, w);
            };
            return {column(transform.x, 0), column(transform.y, 0), column(transform.z, 0), column(transform.t, 1)};
        }

        struct Bounds {
            glm::vec3 min{std::numeric_limits<float>::max()};
            glm::vec3 max{std::numeric_limits<float>::lowest()};
        };

        struct Sphere {
            glm::vec3 centre{};
            float radius = 0;
        };

        /// The sphere, as wide as the bounds are seen from above, that Glacier2Glb.py culls by.
        Sphere sphereOf(const Bounds& bounds, const glm::mat4& matrix) {
            Sphere sphere{glm::vec3(matrix * glm::vec4((bounds.min + bounds.max) * 0.5f, 1.0f))};
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec4 position((corner & 1) != 0 ? bounds.max.x : bounds.min.x,
                    (corner & 2) != 0 ? bounds.max.y : bounds.min.y, (corner & 4) != 0 ? bounds.max.z : bounds.min.z,
                    1.0f);
                const glm::vec3 offset = glm::vec3(matrix * position) - sphere.centre;
                sphere.radius = std::max(sphere.radius, glm::length(glm::vec2(offset)));
            }
            return sphere;
        }

        Bounds boundsOf(const SceneGeometry::Shape& shape) {
            Bounds bounds;
            for (const SceneGeometry::Part& part : shape) {
                for (size_t i = 0; i < part.positions.size(); i += 3) {
                    const glm::vec3 vertex(part.positions[i], part.positions[i + 1], part.positions[i + 2]);
                    bounds.min = glm::min(bounds.min, vertex);
                    bounds.max = glm::max(bounds.max, vertex);
                }
            }
            return bounds;
        }

        class Builder {
        public:
            explicit Builder(const Input& input) : input(input) {}

            Result build() {
                addMeshes(input.meshes);
                if (input.kind == Kind::View) {
                    addMeshes(input.backdrops);
                }
                // The NPCs, which a camera sequence is framed on, are in no navmesh: their names keep them out.
                for (const Json::Actor& actor : input.actors) {
                    const std::string& actorName = !actor.actorName.empty() ? actor.actorName
                        : !actor.name.empty()                               ? actor.name
                                                                            : actor.id;
                    for (const Json::ActorMesh& mesh : actor.meshes) {
                        if (!mesh.primHash.empty()) {
                            wanted.push_back({{mesh.primHash, true, Surface::Plain, mesh.matiHashes},
                                ACTOR_OBJECT_NAME_PREFIX + actorName + " " +
                                    (mesh.name.empty() ? mesh.primHash : mesh.name),
                                matrixOf(mesh.transform), true});
                        }
                    }
                }
                readShapes();
                std::optional<Sphere> include;
                if (input.includeBox) {
                    const Json::PfBox& box = *input.includeBox;
                    include =
                        sphereOf({glm::vec3(-0.5f), glm::vec3(0.5f)}, matrixOf(box.pos, box.rotation, box.scale));
                }
                for (Wanted& object : wanted) {
                    const std::optional<size_t> shape = shapes.at(object.source);
                    if (!shape) {
                        continue;
                    }
                    if (include && !object.isActor) {
                        const Sphere sphere = sphereOf(bounds[*shape], object.matrix);
                        if (glm::distance(sphere.centre, include->centre) > sphere.radius + include->radius) {
                            ++result.outsideIncludeBox;
                            continue;
                        }
                    }
                    result.geometry.objects.push_back({std::move(object.name), *shape, object.matrix});
                }
                return std::move(result);
            }

        private:
            /// What a shape is read from.
            struct Source {
                std::string hash;
                bool isPrim = false;
                Surface surface = Surface::Plain;
                std::vector<std::string> matis;

                auto operator<=>(const Source&) const = default;
            };

            struct Wanted {
                Source source;
                std::string name;
                glm::mat4 matrix;
                bool isActor = false;
            };

            [[nodiscard]] bool isWanted(const Json::Mesh& mesh) const {
                const bool hasPrim = SceneMesh::hasPrim(mesh);
                switch (input.kind) {
                case Kind::Alocs:
                    return mesh.hasCollision && (SceneMesh::hasAloc(mesh) || (mesh.isWater && hasPrim));
                case Kind::Prims:
                    // Hitman: Absolution's scenes say what has collision; the others' hidden meshes are no ground.
                    return hasPrim && (input.isAbsolution ? mesh.hasCollision : mesh.isVisible || mesh.isWater);
                default:
                    return hasPrim && (mesh.isVisible || mesh.isWater);
                }
            }

            void addMeshes(const std::vector<Json::Mesh>& meshes) {
                for (const Json::Mesh& mesh : meshes) {
                    if (!isWanted(mesh)) {
                        continue;
                    }
                    const bool isPrim = input.kind != Kind::Alocs || (mesh.isWater && SceneMesh::hasPrim(mesh));
                    const std::string& hash = isPrim ? mesh.primHash : mesh.alocHash;
                    const Json::Entity& entity = mesh.entity;
                    std::string name = hash + "_" + entity.id;
                    // A scene may have a mesh as a backdrop too.
                    if (input.kind == Kind::View && !names.insert(name).second) {
                        continue;
                    }
                    wanted.push_back({{hash, isPrim, mesh.isWater ? Surface::Water : Surface::Plain, {}},
                        std::move(name), matrixOf(entity.position, entity.rotation, entity.scale.data)});
                }
            }

            /// Reads each resource once.
            void readShapes() {
                std::vector<std::pair<const Source*, SceneGeometry::Shape>> read;
                for (const Wanted& object : wanted) {
                    if (const auto [entry, isNew] = shapes.try_emplace(object.source); isNew) {
                        read.push_back({&entry->first, {}});
                    }
                }
                std::vector<std::string> problems(read.size());
                Threading::parallelFor(read.size(), [&](const size_t index) {
                    auto& [source, shape] = read[index];
                    try {
                        shape = source->isPrim
                            ? primShape(input.readPrim(source->hash), input, source->surface, source->matis)
                            : alocShape(input.readAloc(source->hash).data, input.isAbsolution);
                        std::erase_if(shape, [](const SceneGeometry::Part& part) { return part.indices.empty(); });
                        if (source->surface == Surface::Water) {
                            for (SceneGeometry::Part& part : shape) {
                                part.surface = Surface::Water;
                            }
                        }
                    } catch (const std::exception& error) {
                        problems[index] = source->hash + " (" + error.what() + ")";
                    }
                });
                for (size_t index = 0; index < read.size(); ++index) {
                    auto& [source, shape] = read[index];
                    if (!problems[index].empty()) {
                        result.problems.push_back(std::move(problems[index]));
                    } else if (!shape.empty()) {
                        shapes[*source] = result.geometry.shapes.size();
                        bounds.push_back(boundsOf(shape));
                        result.geometry.shapes.push_back(std::move(shape));
                    }
                }
            }

            const Input& input;
            Result result;
            std::vector<Wanted> wanted;
            std::set<std::string> names;
            std::vector<Bounds> bounds; // of each shape
            /// Which shape each source has. None for one that has no triangles or can't be read.
            std::map<Source, std::optional<size_t>> shapes;
        };
    } // namespace

    Result build(const Input& input) {
        return Builder(input).build();
    }
} // namespace SceneGeometryAssembly
