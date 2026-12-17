#pragma once
#include <GL/glew.h>
#include <array>
#include <glm/glm.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "CoreProfileDraw.h"

/// A text label drawn in the world, facing the camera.
struct WorldTextLabel {
    std::string text;
    glm::vec3 position;
    glm::vec3 color;
    float size;
};

/// Draws the screen overlay (text and rounded rectangles, in pixels from the bottom left) and world text labels,
/// from fonts baked once with stb_truetype. Screen drawing is queued and drawn in two draw calls by flushScreen.
class TextRenderer {
    TextRenderer() = default;

public:
    static TextRenderer& getInstance() {
        static TextRenderer instance;
        return instance;
    }

    static constexpr float SCREEN_LINE_HEIGHT = 20.0f;

    /// Bakes the font. Needs a current GL context.
    bool init(const std::string& fontPath);
    void destroy();

    void addScreenText(float x, float y, std::string_view text, const glm::vec4& color);
    /// Where each character of @p text starts when drawn by addScreenText, in pixels from the text's x, followed by
    /// where the text ends: text.size() + 1 positions.
    [[nodiscard]] std::vector<float> screenTextCaretPositions(std::string_view text) const;
    void addScreenRect(float x, float y, float width, float height, float radius, const glm::vec4& color);
    /// Draws the queued rectangles, then the queued text over them.
    void flushScreen();

    [[nodiscard]] bool isWorldTextInRange(const glm::vec3& position) const;
    void drawWorldText(const std::vector<WorldTextLabel>& labels);

private:
    struct Glyph {
        unsigned short x0, y0, x1, y1;
        float xoff, yoff, xadvance;
    };
    struct Font {
        std::array<Glyph, 96> glyphs{};
        int textureSize = 0;
        GLuint texture = 0;
    };

    Font screenFont;
    Font worldFont;
    std::vector<CoreProfileVertex> rectVertices;
    std::vector<CoreProfileVertex> textVertices;
    std::vector<CoreProfileVertex> worldVertices;
    std::vector<glm::vec2> polygonScratch;

    static bool bakeFont(const std::vector<unsigned char>& ttf, float pixelHeight, int textureSize, Font& font);
    void addPolygon(const std::vector<glm::vec2>& points, const glm::vec4& color);
};
