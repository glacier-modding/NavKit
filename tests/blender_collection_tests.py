"""Run with blender -b --factory-startup --python-exit-code 1 -P this_file."""
import importlib.util
import json
import os
import struct
from pathlib import Path
import tempfile
import types
import unittest
import unittest.mock

import bpy
import mathutils
import numpy as np


spec = importlib.util.spec_from_file_location(
    "glacier", Path(__file__).resolve().parents[1] / "src/resource/Glacier2Glb.py")
glacier = importlib.util.module_from_spec(spec)
spec.loader.exec_module(glacier)
spec = importlib.util.spec_from_file_location(
    "animations", Path(__file__).resolve().parents[1] / "src/resource/AbsolutionAnimations.py")
animations = importlib.util.module_from_spec(spec)
spec.loader.exec_module(animations)


def read_glb_json(path):
    """The JSON chunk of a GLB, which is what the scene mesh build writes, whatever the output's extension."""
    data = Path(path).read_bytes()
    json_length = struct.unpack_from("<I", data, 12)[0]
    return json.loads(data[20:20 + json_length])


class CollectionHierarchyTests(unittest.TestCase):
    def setUp(self):
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj, do_unlink=True)
        for collection in list(bpy.data.collections):
            bpy.data.collections.remove(collection)

    def load_areas(self, parents, count=1):
        glacier.load_volume_boxes({
            "aiAreaWorld": [{"name": "AIWorld", "id": "world"}],
            "volumeBoxes": [], "volumeSpheres": [],
            "aiArea": [{"name": "Area", "id": str(index),
                        "logicalParent": parents, "areaVolumeNames": []}
                       for index in range(count)],
        }, ["aiArea"])

    def test_distinct_parents_with_same_name(self):
        self.load_areas(["Scenario_Falcon (inner)", "Scenario_Falcon (outer)", "AIWorld (world)"])
        world = bpy.data.collections["AIWorld"]
        outer, = world.children
        inner, = outer.children
        area, = inner.children
        self.assertNotEqual(inner, outer)
        self.assertEqual(area.name, "Area")

    def test_shared_parent_is_linked_only_once(self):
        self.load_areas(["Scenario_Falcon (outer)", "AIWorld (world)"], count=2)
        outer, = bpy.data.collections["AIWorld"].children
        self.assertEqual(len(outer.children), 2)

    def test_names_truncated_by_blender_remain_distinct(self):
        name = "Scenario_" + "x" * 80
        self.load_areas([name + " (inner)", name + " (outer)", "AIWorld (world)"])
        outer, = bpy.data.collections["AIWorld"].children
        inner, = outer.children
        self.assertNotEqual(inner, outer)

    def test_parent_name_can_contain_parentheses(self):
        self.load_areas(["Scenario (Falcon) (outer)", "AIWorld (world)"])
        outer, = bpy.data.collections["AIWorld"].children
        self.assertEqual(outer.name, "Scenario (Falcon)")

    def test_parent_name_does_not_reuse_unrelated_collection(self):
        unrelated = bpy.data.collections.new("Scenario_Falcon")
        self.load_areas(["Scenario_Falcon (outer)", "AIWorld (world)"])
        outer, = bpy.data.collections["AIWorld"].children
        self.assertNotEqual(outer, unrelated)
        self.assertEqual(len(unrelated.children), 0)


class InstanceBuildCullingTests(unittest.TestCase):
    """The instance build with the include-box filter, using a stand-in for PRIM loading."""

    def setUp(self):
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj, do_unlink=True)
        for collection in list(bpy.data.collections):
            bpy.data.collections.remove(collection)
        self.original_load_prim = glacier.load_prim

        def load_unit_cube(filepath, lod_mask, temp_coll):
            name = Path(filepath).stem
            data = bpy.data.meshes.new(name)
            data.from_pydata([(x, y, z) for x in (-0.5, 0.5) for y in (-0.5, 0.5) for z in (-0.5, 0.5)], [],
                             [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)])
            data.update()
            obj = bpy.data.objects.new(name, data)
            temp_coll.objects.link(obj)
            return [obj], [0]

        glacier.load_prim = load_unit_cube

    def tearDown(self):
        glacier.load_prim = self.original_load_prim

    @staticmethod
    def mesh_entry(prim_hash, entity_id, x):
        return {"alocHash": "", "primHash": prim_hash, "roomName": "Room", "roomFolderName": "Folder",
                "entity": {"id": entity_id, "name": prim_hash, "position": {"x": x, "y": 0.0, "z": 0.0},
                           "rotation": {"x": 0.0, "y": 0.0, "z": 0.0, "w": 1.0},
                           "scale": {"type": "SVector3", "data": {"x": 1.0, "y": 1.0, "z": 1.0}}}}

    def test_mesh_with_every_instance_culled_is_not_left_at_the_origin(self):
        # Like Hantu Port's backdrop skyscrapers: a mesh whose every instance is far outside the include box.
        nav_data = {
            "pfBoxes": [{"id": "include", "type": {"data": "PFBT_INCLUDE_MESH_COLLISION"},
                         "position": {"x": 100.0, "y": 0.0, "z": 0.0},
                         "rotation": {"x": 0.0, "y": 0.0, "z": 0.0, "w": 1.0},
                         "scale": {"data": {"x": 10.0, "y": 10.0, "z": 10.0}}}],
            "meshes": [self.mesh_entry("00000000000000AA", "near", 100.0),
                       self.mesh_entry("00000000000000BB", "far-a", 2000.0),
                       self.mesh_entry("00000000000000BB", "far-b", -2000.0)],
        }
        with tempfile.TemporaryDirectory() as output_dir:
            output_dir = Path(output_dir)
            (output_dir / "prim").mkdir()
            for prim_hash in ("00000000000000AA", "00000000000000BB"):
                (output_dir / "prim" / (prim_hash + ".prim")).write_bytes(b"")
            nav_json = output_dir / "scene.nav.json"
            nav_json.write_text(json.dumps(nav_data), encoding="utf-8")
            self.assertEqual(glacier.glacier2glb(str(nav_json), str(output_dir / "output.glb"), "PRIM", "11111111",
                                                 "instance", True, False, False), 0)
            self.assertTrue((output_dir / "output.glb").exists())

        vertices = [obj.matrix_world @ vertex.co for obj in bpy.context.scene.objects if obj.type == "MESH"
                    for vertex in obj.data.vertices]
        self.assertTrue(vertices, "the instance inside the include box should be exported")
        self.assertTrue(all(abs(vertex.x - 100.0) <= 1.0 for vertex in vertices),
                        "only the instance inside the include box should be exported, at its own position")
        self.assertNotIn("00000000000000BB", [obj.name for obj in bpy.context.scene.objects])

    def test_water_in_an_aloc_build_comes_from_its_prim_with_the_water_material(self):
        water = self.mesh_entry("00000000000000CC", "water", 0.0)
        water["isWater"] = True
        nav_data = {"pfBoxes": [], "meshes": [water]}
        with tempfile.TemporaryDirectory() as output_dir:
            output_dir = Path(output_dir)
            (output_dir / "aloc").mkdir()
            (output_dir / "prim").mkdir()
            (output_dir / "prim" / "00000000000000CC.PRIM").write_bytes(b"")
            # A PRIM extracted for an earlier PRIM build that this ALOC build must not pick up.
            (output_dir / "prim" / "00000000000000DD.PRIM").write_bytes(b"")
            nav_json = output_dir / "scene.nav.json"
            nav_json.write_text(json.dumps(nav_data), encoding="utf-8")
            self.assertEqual(glacier.glacier2glb(str(nav_json), str(output_dir / "output.gltf"), "ALOC", "11111111",
                                                 "instance", False, False, False), 0)
            gltf = read_glb_json(output_dir / "output.gltf")

        self.assertEqual([material["name"] for material in gltf.get("materials", [])],
                         [glacier.NAVKIT_WATER_MATERIAL])
        self.assertEqual(len(gltf["meshes"]), 1)
        self.assertTrue(all(primitive.get("material") == 0 for primitive in gltf["meshes"][0]["primitives"]))

    def test_instance_build_glb_has_a_node_per_entity_named_by_hash_and_id(self):
        # NavKit's hit test names what was clicked by the GLB node's <hash>_<entity ID>.
        rotated = self.mesh_entry("00000000000000AA", "00000000000000a2", -20.0)
        rotated["entity"]["rotation"] = {"x": 0.0, "y": 0.0, "z": 0.7071068, "w": 0.7071068}
        rotated["entity"]["scale"]["data"] = {"x": 2.0, "y": 1.0, "z": 3.0}
        nav_data = {"pfBoxes": [], "meshes": [self.mesh_entry("00000000000000AA", "00000000000000a1", 10.0), rotated]}
        with tempfile.TemporaryDirectory() as output_dir:
            output_dir = Path(output_dir)
            (output_dir / "prim").mkdir()
            (output_dir / "prim" / "00000000000000AA.prim").write_bytes(b"")
            nav_json = output_dir / "scene.nav.json"
            nav_json.write_text(json.dumps(nav_data), encoding="utf-8")
            self.assertEqual(glacier.glacier2glb(str(nav_json), str(output_dir / "output.gltf"), "PRIM", "11111111",
                                                 "instance", False, False, False), 0)
            gltf = read_glb_json(output_dir / "output.gltf")

        mesh_nodes = {node["name"]: node for node in gltf["nodes"] if "mesh" in node}
        self.assertEqual(sorted(mesh_nodes), ["00000000000000AA_00000000000000a1", "00000000000000AA_00000000000000a2"])
        self.assertEqual(len(gltf["meshes"]), 1, "the entities should share one mesh")
        objects = {obj.name: obj for obj in bpy.context.scene.objects if obj.type == "MESH"}
        self.assertEqual(sorted(objects), sorted(mesh_nodes))
        plain = objects["00000000000000AA_00000000000000a1"].matrix_world
        self.assertAlmostEqual((plain.translation - mathutils.Vector((10.0, 0.0, 0.0))).length, 0.0, places=5)
        expected = mathutils.Matrix.LocRotScale(
            mathutils.Vector((-20.0, 0.0, 0.0)), mathutils.Quaternion((0.7071068, 0.0, 0.0, 0.7071068)),
            mathutils.Vector((2.0, 1.0, 3.0)))
        actual = objects["00000000000000AA_00000000000000a2"].matrix_world
        for row in range(4):
            for column in range(4):
                self.assertAlmostEqual(actual[row][column], expected[row][column], places=5)

    def test_rooms_nest_under_their_folder_and_empty_rooms_are_removed(self):
        def entry(prim_hash, entity_id, x, folder, room):
            mesh = self.mesh_entry(prim_hash, entity_id, x)
            mesh["roomFolderName"], mesh["roomName"] = folder, room
            return mesh

        nav_data = {
            "pfBoxes": [{"id": "include", "type": {"data": "PFBT_INCLUDE_MESH_COLLISION"},
                         "position": {"x": 0.0, "y": 0.0, "z": 0.0},
                         "rotation": {"x": 0.0, "y": 0.0, "z": 0.0, "w": 1.0},
                         "scale": {"data": {"x": 100.0, "y": 100.0, "z": 100.0}}}],
            "meshes": [entry("00000000000000AA", "a", 0.0, "Rooms_Gardener (f)", "700_Room (a)"),
                       entry("00000000000000AA", "b", 10.0, "Rooms_Gardener (f)", "701_Room (b)"),
                       entry("00000000000000AA", "c", 5000.0, "Rooms_Gardener (f)", "702_Room (c)"),
                       entry("00000000000000AA", "d", 5000.0, "No_Room", "Setpiece (d)")],
        }
        with tempfile.TemporaryDirectory() as output_dir:
            output_dir = Path(output_dir)
            (output_dir / "prim").mkdir()
            (output_dir / "prim" / "00000000000000AA.prim").write_bytes(b"")
            nav_json = output_dir / "scene.nav.json"
            nav_json.write_text(json.dumps(nav_data), encoding="utf-8")
            self.assertEqual(glacier.glacier2glb(str(nav_json), str(output_dir / "output.blend"), "PRIM", "11111111",
                                                 "instance", True, False, False), 0)

        environment = bpy.data.collections["Environment"]
        folder, = environment.children
        self.assertEqual(folder.name, "Rooms_Gardener (f)")
        self.assertEqual(sorted(child.name for child in folder.children), ["700_Room (a)", "701_Room (b)"])
        self.assertNotIn("702_Room (c)", bpy.data.collections)
        self.assertNotIn("No_Room", bpy.data.collections)


class PersonTests(unittest.TestCase):
    """Fits a person of Hitman: Absolution's to the bones of HITMAN 3's."""

    @staticmethod
    def rig(bones):
        """A rig of @p bones: the name, parent and place of each."""
        rig = glacier.BoneRig.__new__(glacier.BoneRig)
        rig.count = len(bones)
        rig.bones = b"".join(struct.pack("<3fi3f34sh", *place, parent, 0, 0, 0, name.encode(), 0)
                             for name, parent, place in bones)
        rig.matrices = b"".join(struct.pack("<12f", 1, 0, 0, 0, 1, 0, 0, 0, 1, *(-value for value in place))
                                for _, _, place in bones)
        return rig

    def setUp(self):
        self.bones = [(name.upper(), -1, (0, 0, index / 10)) for index, name in enumerate(glacier.PERSON_BONES)]
        self.head = glacier.PERSON_BONES.index("head")
        self.hand = glacier.PERSON_BONES.index("l_hand")
        self.source = self.rig(self.bones + [("fa_left_eye", self.head, (0, 0, 5)),
                                             ("l_hand_attacher", self.hand, (0, 0, 6))])
        # In another order, with the hand elsewhere, and the attacher where the game wants it.
        moved = [(name, parent, (1, 0, place[2]) if index == self.hand else place)
                 for index, (name, parent, place) in enumerate(self.bones)]
        self.target = self.rig([("l_hand_attacher", -1, (9, 9, 9))] + moved)

    def test_vertices_go_with_their_bones(self):
        mesh = types.SimpleNamespace(
            sub_type=glacier.ABSOLUTION_WEIGHTED, positions=np.zeros((3, 3)),
            bones=np.array([[self.hand, 0, 0, 0], [len(self.bones), self.head, 0, 0], [len(self.bones) + 1, 0, 0, 0]]),
            weights=np.array([[0.5, 0.5, 0, 0], [0.25, 0.75, 0, 0], [1.0, 0, 0, 0]]),
            **{name: np.tile([1.0, 0, 0, 1], (3, 1)) for name in ("normals", "tangents", "bitangents")})
        glacier.fit_to_rig([mesh], self.source, self.target)
        # Half with the hand; an eye stays in its head; and what is at an attacher goes with the hand.
        np.testing.assert_allclose(mesh.positions, [[0.5, 0, 0], [0, 0, 0], [1, 0, 0]], atol=1e-6)
        np.testing.assert_allclose(mesh.normals, np.tile([1.0, 0, 0, 1], (3, 1)), atol=1e-6)
        self.assertEqual(mesh.bones[:, 0].tolist(), [self.hand + 1, self.head + 1, self.hand + 1])
        np.testing.assert_allclose(mesh.weights[1], [1, 0, 0, 0])

    def test_only_people_are_fitted(self):
        self.assertAlmostEqual(glacier.rig_difference(self.source, self.source), 0)
        self.assertGreater(glacier.rig_difference(self.source, self.target), 0)
        with self.assertRaises(ValueError):
            glacier.rig_difference(self.rig([("pelvis", -1, (0, 0, 0)), ("tail", 0, (0, 0, 0))]), self.target)


class TerrainTests(unittest.TestCase):
    setUp = CollectionHierarchyTests.setUp

    @staticmethod
    def up_area(triangles):
        """Twice the signed area of each triangle of rows and columns, positive when it faces up."""
        first, second, third = (triangles[:, point].astype(float) for point in range(3))
        a, b = second - first, third - first
        return a[:, 1] * b[:, 0] - a[:, 0] * b[:, 1]

    def test_simplified_terrain_covers_the_ground_without_the_holes(self):
        size = 32
        rows, columns = np.mgrid[0:size + 1, 0:size + 1]
        heights = np.where(columns > 16, np.sin(rows / 3) * (columns - 16) / 4, 0).astype(np.float32)
        holes = np.zeros((size, size), dtype=bool)
        holes[3:5, 7] = True
        holes[20:, :6] = True
        triangles = glacier.simplify_terrain(heights, holes, 0.05)
        areas = self.up_area(triangles)
        self.assertTrue((areas > 0).all())
        self.assertEqual(areas.sum() / 2, (~holes).sum())
        self.assertLess(len(triangles), 2 * (~holes).sum())
        # Without cracks, the sides that only one triangle has are those around the ground and its holes.
        sides = {}
        for triangle in triangles.tolist():
            for index in range(3):
                side = tuple(sorted((tuple(triangle[index]), tuple(triangle[(index + 1) % 3]))))
                sides[side] = sides.get(side, 0) + 1
        self.assertLessEqual(max(sides.values()), 2)
        padded = np.pad(~holes, 1)
        outline = (padded[1:] != padded[:-1]).sum() + (padded[:, 1:] != padded[:, :-1]).sum()
        length = sum(abs(a[0] - b[0]) + abs(a[1] - b[1]) for (a, b), count in sides.items() if count == 1)
        self.assertEqual(length, outline)

    def test_flat_terrain_is_two_triangles(self):
        self.assertEqual(len(glacier.simplify_terrain(
            np.ones((65, 65), dtype=np.float32), np.zeros((64, 64), dtype=bool), 0.05)), 2)

    def test_terrain_levels(self):
        self.assertEqual(glacier.terrain_level(341, 0.5, 0.5), (4, 85, 0.5))
        self.assertEqual(glacier.terrain_level(341, 0.5, 1), (3, 21, 1))
        self.assertEqual(glacier.terrain_level(21, 2, 100), (0, 0, 8))

    def test_terrain_is_placed_around_its_entity(self):
        """A terrain of two chunks of one node each, whose second chunk is a hole."""
        def bin1(payload):
            return b"BIN1" + bytes(12) + payload

        def array(start, length):
            return struct.pack("<QQQ", start, start + length, start + length)

        points = glacier.TERRAIN_NODE_QUADS + 1
        nodes, arrays = b"", b""
        for chunk in range(2):
            heights = np.full(points * points, 3, dtype="<f4").tobytes()
            flags = np.full(points * points, glacier.TERRAIN_HOLE_FLAG if chunk else 0, dtype=np.uint8).tobytes()
            start = 24 + 2 * 0xA8 + len(arrays)
            node = struct.pack("<II", chunk, 0) + bytes(16) + array(start, len(heights)) + bytes(24) + \
                array(start + len(heights), len(flags))
            nodes += node.ljust(0xA8, b"\0")
            arrays += heights + flags
        tdat = array(24, 48) + array(72, 8) + array(80, 8) + struct.pack("<IIII", 1, 2, 1, 2)
        with tempfile.TemporaryDirectory() as terrain_dir:
            (Path(terrain_dir) / "00000000000000AA.TDAT").write_bytes(bin1(tdat))
            (Path(terrain_dir) / "0000000100000002.TDPK").write_bytes(bin1(array(24, 2 * 0xA8) + nodes + arrays))
            glacier.load_terrains([{
                "id": "b1", "name": "Terrain", "terrainData": "00000000000000AA", "chunksX": 2, "chunksY": 1,
                "pointDistance": 1, "collisionPointDistance": 1, "hasCollision": True,
                "transform": {"x": {"x": 1, "y": 0, "z": 0}, "y": {"x": 0, "y": 1, "z": 0},
                              "z": {"x": 0, "y": 0, "z": 1}, "t": {"x": 1000, "y": 0, "z": 10}}}], terrain_dir, True)
        bpy.context.view_layer.update()
        obj, = bpy.data.collections["Terrain"].objects
        corners = [obj.matrix_world @ vertex.co for vertex in obj.data.vertices]
        self.assertEqual([(min(corner[axis] for corner in corners), max(corner[axis] for corner in corners))
                          for axis in range(3)], [(872, 1000), (-64, 64), (13, 13)])

    @staticmethod
    def slope_tile(side=32):
        """A tile that rises by a half a metre to each metre along x."""
        rows, columns = (grid.ravel() for grid in np.mgrid[0:side + 1, 0:side + 1])
        corners = (np.arange(side)[:, None] * (side + 1) + np.arange(side)).ravel()
        triangles = np.concatenate([
            np.stack([corners, corners + 1, corners + side + 2], 1),
            np.stack([corners, corners + side + 2, corners + side + 1], 1)])
        vertices = np.stack([columns, rows, columns / 2], 1).astype(float)
        normal = np.array([-0.5, 0, 1]) / np.hypot(0.5, 1)
        return glacier.TerrainTile(0, 0, vertices, triangles, vertices[:, :2] / side, np.tile(normal, (len(rows), 1)))

    def test_terrain_prim_reads_back(self):
        tile = self.slope_tile()
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "tile.PRIM"
            with open(path, "wb") as file:
                glacier.terrain_prim(tile).write(glacier.BinaryReader(file))
            prim = glacier.RenderPrimitive()
            with open(path, "rb") as file:
                prim.read(glacier.BinaryReader(file))
        mesh, = prim.header.object_table
        vertices = mesh.sub_mesh.vertexBuffer.vertices
        np.testing.assert_allclose([vertex.position[:3] for vertex in vertices], tile.vertices, atol=1e-4)
        np.testing.assert_allclose([vertex.uv[0] for vertex in vertices], tile.uvs, atol=1e-3)
        np.testing.assert_allclose(vertices[0].normal[:3], tile.normals[0], atol=0.01)
        self.assertEqual(len(mesh.sub_mesh.indices), tile.triangles.size)
        self.assertEqual(len(mesh.sub_mesh.collision.box_entries), len(tile.triangles) // 32)

    def test_large_tile_is_split(self):
        tile = self.slope_tile()
        parts = glacier.split_mesh(tile, tile.triangles, 300)
        self.assertTrue(all(len(np.unique(part)) <= 300 for part in parts))
        self.assertEqual(sorted(map(tuple, np.concatenate(parts).tolist())), sorted(map(tuple, tile.triangles.tolist())))

    @unittest.skipUnless(os.environ.get("NAVKIT_TEST_ALOCGEN_DIR"), "NAVKIT_TEST_ALOCGEN_DIR is not set")
    def test_terrain_collision_reads_back(self):
        tile = self.slope_tile()
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "tile.ALOC")
            glacier.CollisionWriter(os.environ["NAVKIT_TEST_ALOCGEN_DIR"]).write(tile.vertices, tile.triangles, path)
            aloc = glacier.read_aloc(path)
        self.assertEqual(aloc.data_type, glacier.PhysicsDataType.TRIANGLE_MESH)
        self.assertEqual(aloc.collision_type, glacier.PhysicsCollisionType.STATIC)

    @unittest.skipUnless(os.environ.get("NAVKIT_TEST_ALOCGEN_DIR"), "NAVKIT_TEST_ALOCGEN_DIR is not set")
    def test_static_collision_is_converted(self):
        alocgen = os.environ["NAVKIT_TEST_ALOCGEN_DIR"]
        tile = self.slope_tile()
        with tempfile.TemporaryDirectory() as folder:
            source, output = os.path.join(folder, "wall.ALOC"), os.path.join(folder, "output")
            glacier.CollisionWriter(alocgen).write(tile.vertices, tile.triangles, source)
            paths = os.path.join(folder, "alocs.txt")
            with open(paths, "w", encoding="utf-8") as file:
                file.write(source + "\n" + os.path.join(folder, "missing.ALOC") + "\nmoving " + source + "\n")
            glacier.convert_alocs(paths, output, alocgen)
            with open(os.path.join(output, glacier.CONVERTED_ALOCS_FILE), encoding="utf-8") as file:
                results = file.read().splitlines()
            vertices, triangles = glacier.static_collision(os.path.join(output, "wall.ALOC"))
            moving = glacier.read_aloc(os.path.join(output, "wall_moving.ALOC"))
        self.assertEqual(results[0], "CONVERTED wall.ALOC")
        self.assertTrue(results[1].startswith("FAILED missing.ALOC"), results[1])
        self.assertEqual(results[2], "CONVERTED wall_moving.ALOC")
        self.assertEqual(moving.data_type, glacier.PhysicsDataType.CONVEX_MESH)
        self.assertEqual(moving.collision_type, glacier.PhysicsCollisionType.RIGIDBODY)
        self.assertEqual(len(triangles), len(tile.triangles))
        np.testing.assert_allclose(vertices.min(axis=0), tile.vertices.min(axis=0), atol=1e-3)
        np.testing.assert_allclose(vertices.max(axis=0), tile.vertices.max(axis=0), atol=1e-3)


class AnimationTests(unittest.TestCase):
    @staticmethod
    def clip(height, frames=30):
        """Three bones, one of which turns, that walk a meter"""
        turn = np.linspace(0, 1, frames)
        rotations = np.zeros((frames, 3, 4))
        rotations[..., 3] = 1
        rotations[:, 2, 2], rotations[:, 2, 3] = np.sin(turn), np.cos(turn)
        positions = np.zeros((frames, 3, 3))
        positions[:, 1, 2] = height
        trajectory = np.zeros((frames, 8))
        trajectory[:, 3] = trajectory[:, 7] = 1
        trajectory[:, 4] = turn
        return animations.Clip(rotations, positions, trajectory)

    def test_clip_is_written(self):
        data = animations.write_clip(self.clip(1.0))
        # The skeleton is the MJBA's only reference, and its length and speed come before the bones.
        self.assertEqual(struct.unpack_from("<2q", data), (0, -1))
        self.assertIn(struct.pack("<If", 30, animations.FPS), data)
        trajectory = np.frombuffer(data[-30 * 8 * 4:], "<f4").reshape(30, 8)
        np.testing.assert_allclose(trajectory[-1, 4], 1.0, atol=1e-6)

    def test_clips_are_joined(self):
        joined = animations.join([self.clip(1.0), self.clip(2.0)])
        self.assertEqual(len(joined), 59)
        # Each goes on from where the one before it ended, and blends into the next one's pose.
        np.testing.assert_allclose(joined.trajectory[-1, 4], 2.0, atol=1e-6)
        np.testing.assert_allclose(joined.positions[28:31, 1, 2], [1.875, 2.0, 2.0], atol=0.2)

    def test_loop_stays_in_place(self):
        with unittest.mock.patch.object(animations, "read_clip", return_value=self.clip(1.0)):
            enter, loop, leave = animations.convert_act(None, [b""], None)
        np.testing.assert_allclose(loop.trajectory[-1, 4:7], 0, atol=1e-6)
        self.assertEqual((len(enter), len(loop), len(leave)), (10, 30, 10))


suite = unittest.TestSuite()
for test_case in (CollectionHierarchyTests, InstanceBuildCullingTests, PersonTests, TerrainTests, AnimationTests):
    suite.addTests(unittest.defaultTestLoader.loadTestsFromTestCase(test_case))
if not unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful():
    raise RuntimeError("Blender collection regression tests failed")
