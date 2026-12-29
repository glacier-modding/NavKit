#include "../../include/NavKit/render/ShadowMaps.h"

#include <GL/glew.h>
#include <glm/common.hpp>

#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/util/FileUtil.h"

namespace {
    constexpr int sunMapSize = 2048;
    constexpr int localMapSize = 1024;
    // The last of the 16 texture units that OpenGL 3.3 has at least.
    constexpr int sunMapsUnit = 14;
    constexpr int localMapsUnit = 15;
} // namespace

void ShadowMaps::initShader(const Shader& shader) {
    shader.use();
    shader.setInt("sunShadowMaps", sunMapsUnit);
    shader.setInt("localShadowMaps", localMapsUnit);
    glUseProgram(0);
}

bool ShadowMaps::create(Maps& maps, const int size, const size_t layers) {
    maps.size = size;
    glGenTextures(1, &maps.texture);
    glBindTexture(GL_TEXTURE_2D_ARRAY, maps.texture);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, size, size, static_cast<GLsizei>(layers), 0,
        GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, maps.texture, 0, 0);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    return complete;
}

// Expects the caller to put back the framebuffer.
bool ShadowMaps::init() {
    if (framebuffer != 0 || failed) {
        return !failed;
    }
    depthShader.loadShaders(FileUtil::getApplicationResourcePath("shadow_vertex.glsl").string().c_str(),
        FileUtil::getApplicationResourcePath("shadow_fragment.glsl").string().c_str());
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    failed = !create(sun, sunMapSize, ShadowViews::sunCascades) || !create(local, localMapSize, ShadowViews::localMaps);
    if (failed) {
        Logger::log(NK_ERROR, "Could not make the shadow maps, so lights cast no shadows.");
    }
    return !failed;
}

void ShadowMaps::draw(Maps& maps, const std::vector<glm::mat4>& views, const Model& model) {
    glViewport(0, 0, maps.size, maps.size);
    maps.drawn.resize(std::max(maps.drawn.size(), views.size()), glm::mat4(0.0f));
    for (size_t i = 0; i < views.size(); ++i) {
        if (maps.drawn[i] == views[i]) {
            continue;
        }
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, maps.texture, 0, static_cast<GLint>(i));
        glClear(GL_DEPTH_BUFFER_BIT);
        depthShader.setMat4("lightViewProjection", views[i]);
        model.drawDepth(depthShader, views[i], withoutShadows);
        maps.drawn[i] = views[i];
    }
}

void ShadowMaps::disable(const Shader& shader, const size_t lightCount) {
    shader.setIntArray("lightShadowMaps", std::vector<int>(lightCount, -1));
}

void ShadowMaps::update(const Shader& shader, const SceneLighting::ShaderLights& lights, const glm::vec3& camera,
    const Model& model, const std::set<std::string>& backdrops) {
    if (drawnModel != &model || modelRevision != model.revision || withoutShadows != backdrops) {
        drawnModel = &model;
        modelRevision = model.revision;
        withoutShadows = backdrops;
        sun.drawn.clear();
        local.drawn.clear();
        bounds = model.bounds(backdrops);
    }
    const ShadowViews::Views views = ShadowViews::build(lights, camera, bounds);

    GLint previousFramebuffer;
    GLint previousViewport[4];
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGetIntegerv(GL_VIEWPORT, previousViewport);
    const GLboolean culled = glIsEnabled(GL_CULL_FACE);
    GLint frontFace = GL_CW;
    glGetIntegerv(GL_FRONT_FACE, &frontFace);
    const GLboolean blended = glIsEnabled(GL_BLEND);
    const GLboolean offset = glIsEnabled(GL_POLYGON_OFFSET_FILL);
    const bool ready = init();
    if (ready) {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        // The scene's meshes are loaded with their front faces clockwise.
        glFrontFace(GL_CW);
        glDisable(GL_BLEND);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.5f, 2.0f);
        depthShader.use();
        depthShader.setInt("diffuseTexture", 0);
        draw(sun, views.sun, model);
        draw(local, views.local, model);
        glPolygonOffset(0.0f, 0.0f);
    }
    (culled ? glEnable : glDisable)(GL_CULL_FACE);
    glFrontFace(frontFace);
    (blended ? glEnable : glDisable)(GL_BLEND);
    (offset ? glEnable : glDisable)(GL_POLYGON_OFFSET_FILL);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFramebuffer));
    glViewport(previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);

    shader.use();
    if (!ready) {
        disable(shader, lights.size());
        return;
    }
    shader.setIntArray("lightShadowMaps", views.firstMaps);
    shader.setMat4Array("sunShadowViews", views.sun);
    shader.setMat4Array("localShadowViews", views.local);
    glActiveTexture(GL_TEXTURE0 + sunMapsUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, sun.texture);
    glActiveTexture(GL_TEXTURE0 + localMapsUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, local.texture);
    glActiveTexture(GL_TEXTURE0);
}
