#pragma once

#include "../../NavWeakness/Vec3.h"
#include "../util/Math.h"
#include "../render/Shader.h"
#include "../render/ShadowMaps.h"
#include <glm/mat4x4.hpp>
#include <SDL.h>

typedef double GLdouble;
typedef int GLint;

enum HitTestType { NONE = 0, NAVMESH_AREA = 240, AIRG_WAYPOINT = 241, PF_SEED_POINT = 242, PF_EXCLUSION_BOX = 243 };

class HitTestResult {
public:
    HitTestResult(HitTestType type, int selectedIndex) : type(type), selectedIndex(selectedIndex) {}

    HitTestType type;
    int selectedIndex;
};

class SceneMeshHitTestResult {
public:
    SceneMeshHitTestResult() : hitTime(0.0f), hitIndex(-1) {
        rayStart[0] = rayStart[1] = rayStart[2] = 0.0f;
        rayEnd[0] = rayEnd[1] = rayEnd[2] = 0.0f;
    }

    float rayStart[3];
    float rayEnd[3];
    float hitTime;
    int hitIndex;
};

class Renderer {
public:
    enum FullscreenMode { WINDOWED, MAXIMIZED, BORDERLESS_FULLSCREEN };
    // View > Material Preview lights the scene mesh with one fixed light; View > Rendered with the scene's own lights.
    enum class ViewMode { MATERIAL_PREVIEW, RENDERED };

    Renderer();

    ~Renderer();

    void handleMoved();

    void initShaders();

    static Renderer& getInstance() {
        static Renderer instance;
        return instance;
    }

    void initFrameBuffer(int width, int height);

    void resizeFrameBufferToView();

    void drawText(const std::string& text, Vec3 pos, Vec3 color = {0.0, 0.0, 0.0}, double size = 32.0) const;

    void drawBox(Vec3 pos, Vec3 size, Math::Quaternion rotation, bool filled, Vec3 fillColor, bool outlined,
        Vec3 outlineColor, float alpha) const;

    bool initWindowAndRenderer();

    void closeWindow() const;

    void loadSettings();

    void initFrameRate(float frameRateValue);

    void updateFrameRate();

    void handleResize();

    void toggleOrthographicTopView();

    void setViewMode(ViewMode mode);

    void setCastShadows(bool cast);

    void persistWindowSettings();

    void handleFullscreen(FullscreenMode mode) const;

    /// Gives @p shader, which is in use, the lights that Rendered view lights the scene with.
    static void setLights(const Shader& shader, const SceneLighting::ShaderLights& lights, float exposure);

    void renderFrame();

    void finalizeFrame() const;

    void drawBounds(float brightness = 1.0f);

    void drawAxes(float brightness = 1.0f, bool drawLabels = true);

    HitTestResult hitTestRender(int mx, int my) const;

    unsigned int framebuffer;
    unsigned int color_rb;
    unsigned int depth_rb;
    int framebufferWidth;
    int framebufferHeight;
    int width;
    int height;
    int windowX;
    int windowY;
    float frameRate;
    float initialFrameRate;
    float cameraEulers[2];
    float cameraPos[3];
    bool orthographicTopView = false;
    ViewMode viewMode = ViewMode::MATERIAL_PREVIEW;
    // Whether the lights of Rendered view cast shadows.
    bool castShadows = true;
    ShadowMaps shadowMaps;
    // Rendered view's exposure, which eases towards the light at the camera.
    float lightExposure = 1.0f;
    float savedCameraEulers[2]{};
    float savedCameraPos[3]{};
    float camr;
    float origCameraEulers[2];
    GLdouble projectionMatrix[16];
    GLdouble modelviewMatrix[16];
    GLint viewport[4];
    Shader shader;

    SDL_Window* window;
    glm::mat4 projection;
    glm::mat4 view;
    Uint32 prevFrameTime;
};

void drawLine(const Vec3 start, const Vec3 end, Shader& shader, const glm::mat4& view, const glm::mat4& projection,
    const Vec3 color = {-1, -1, -1}, float alpha = 1.0f);
