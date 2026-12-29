#pragma once

#include <set>
#include <string>
#include <vector>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "Model.h"
#include "Shader.h"
#include "../util/ShadowViews.h"

// Draws the scene mesh from the lights that cast shadows, for View > Cast Shadows, and gives the scene's shader the
// result. A map is drawn again only when its view or the scene mesh changes.
class ShadowMaps {
public:
    // Points the shader's shadow maps at texture units that nothing else uses. They must have these even while there
    // are no shadows, as OpenGL doesn't draw with different types of texture on one unit.
    static void initShader(const Shader& shader);

    // Leaves @p shader in use, with the shadows of @p lights. The PRIMs in @p backdrops, such as the sky, cast none.
    void update(const Shader& shader, const SceneLighting::ShaderLights& lights, const glm::vec3& camera,
        const Model& model, const std::set<std::string>& backdrops);

    // Makes @p shader light everything in reach of its lights.
    static void disable(const Shader& shader, size_t lightCount);

private:
    struct Maps {
        unsigned int texture = 0;
        int size = 0;
        std::vector<glm::mat4> drawn; // the views its layers were last drawn from
    };

    static bool create(Maps& maps, int size, size_t layers);

    void draw(Maps& maps, const std::vector<glm::mat4>& views, const Model& model);

    bool init();

    Shader depthShader;
    unsigned int framebuffer = 0;
    bool failed = false;
    Maps sun;
    Maps local;
    const Model* drawnModel = nullptr;
    unsigned int modelRevision = 0;
    std::set<std::string> withoutShadows;
    ShadowViews::Bounds bounds;
};
