#include "../../include/NavKit/render/TextRenderer.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <numbers>

#include "../../include/NavKit/module/Renderer.h"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../../extern/stb_truetype.h"

namespace {
    constexpr int FIRST_CHAR = 32;
    constexpr int CHAR_COUNT = 96;
    constexpr float SCREEN_FONT_PIXELS = 15.0f;
    constexpr int SCREEN_FONT_TEXTURE_SIZE = 512;
    constexpr float WORLD_FONT_PIXELS = 72.0f;
    constexpr int WORLD_FONT_TEXTURE_SIZE = 1024;
    constexpr float WORLD_TEXT_SCALE = 0.0002f;
    constexpr float MAX_WORLD_TEXT_DISTANCE_SQUARED = 100.0f * 100.0f;
    constexpr float TAB_STOPS[] = {150, 210, 270, 330};
    constexpr int CORNER_SEGMENTS = 8;
    /// Width of the edge that fades to transparent, which antialiases rectangles.
    constexpr float FRINGE_WIDTH = 1.0f;

    CoreProfileVertex screenVertex(
        const float x, const float y, const glm::vec4& color, const float u = 0.0f, const float v = 0.0f) {
        return {{x, y, 0.0f}, {0.0f, 0.0f, 1.0f}, color, {u, v}};
    }

    void pushQuad(std::vector<CoreProfileVertex>& vertices, const CoreProfileVertex& bottomLeft,
        const CoreProfileVertex& bottomRight, const CoreProfileVertex& topRight, const CoreProfileVertex& topLeft) {
        vertices.insert(vertices.end(), {bottomLeft, topRight, bottomRight, bottomLeft, topLeft, topRight});
    }

    float advanceTab(const float x, const float origin) {
        for (const float stop : TAB_STOPS) {
            if (x < origin + stop) {
                return origin + stop;
            }
        }
        return x;
    }
} // namespace

bool TextRenderer::bakeFont(
    const std::vector<unsigned char>& ttf, const float pixelHeight, const int textureSize, Font& font) {
    std::vector<unsigned char> bitmap(static_cast<size_t>(textureSize) * textureSize);
    std::array<stbtt_bakedchar, CHAR_COUNT> baked{};
    if (stbtt_BakeFontBitmap(ttf.data(), 0, pixelHeight, bitmap.data(), textureSize, textureSize, FIRST_CHAR,
            CHAR_COUNT, baked.data()) <= 0) {
        return false;
    }
    for (int i = 0; i < CHAR_COUNT; ++i) {
        const stbtt_bakedchar& b = baked[i];
        font.glyphs[i] = {b.x0, b.y0, b.x1, b.y1, b.xoff, b.yoff, b.xadvance};
    }
    font.textureSize = textureSize;
    glGenTextures(1, &font.texture);
    glBindTexture(GL_TEXTURE_2D, font.texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, textureSize, textureSize, 0, GL_RED, GL_UNSIGNED_BYTE, bitmap.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

bool TextRenderer::init(const std::string& fontPath) {
    std::ifstream file(fontPath, std::ios::binary);
    if (!file) {
        return false;
    }
    const std::vector<unsigned char> ttf((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (ttf.empty() || !bakeFont(ttf, SCREEN_FONT_PIXELS, SCREEN_FONT_TEXTURE_SIZE, screenFont) ||
        !bakeFont(ttf, WORLD_FONT_PIXELS, WORLD_FONT_TEXTURE_SIZE, worldFont)) {
        destroy();
        return false;
    }
    return true;
}

void TextRenderer::destroy() {
    for (Font* font : {&screenFont, &worldFont}) {
        if (font->texture) {
            glDeleteTextures(1, &font->texture);
            font->texture = 0;
        }
    }
}

void TextRenderer::addScreenText(float x, const float y, const std::string_view text, const glm::vec4& color) {
    if (!screenFont.texture) {
        return;
    }
    const float origin = x;
    const auto size = static_cast<float>(screenFont.textureSize);
    for (const char character : text) {
        const int c = static_cast<unsigned char>(character);
        if (c == '\t') {
            x = advanceTab(x, origin);
            continue;
        }
        if (c < FIRST_CHAR || c >= FIRST_CHAR + CHAR_COUNT) {
            continue;
        }
        const Glyph& glyph = screenFont.glyphs[c - FIRST_CHAR];
        // y grows upwards on screen and downwards in the font bitmap.
        const float left = std::floor(x + glyph.xoff);
        const float top = std::floor(y - glyph.yoff);
        const float right = left + static_cast<float>(glyph.x1 - glyph.x0);
        const float bottom = top - static_cast<float>(glyph.y1 - glyph.y0);
        const float u0 = glyph.x0 / size, v0 = glyph.y0 / size, u1 = glyph.x1 / size, v1 = glyph.y1 / size;
        pushQuad(textVertices, screenVertex(left, bottom, color, u0, v1), screenVertex(right, bottom, color, u1, v1),
            screenVertex(right, top, color, u1, v0), screenVertex(left, top, color, u0, v0));
        x += glyph.xadvance;
    }
}

std::vector<float> TextRenderer::screenTextCaretPositions(const std::string_view text) const {
    std::vector<float> positions;
    positions.reserve(text.size() + 1);
    float x = 0.0f;
    for (const char character : text) {
        positions.push_back(x);
        if (!screenFont.texture) {
            continue;
        }
        // Advances as addScreenText does.
        const int c = static_cast<unsigned char>(character);
        if (c == '\t') {
            x = advanceTab(x, 0.0f);
        } else if (c >= FIRST_CHAR && c < FIRST_CHAR + CHAR_COUNT) {
            x += screenFont.glyphs[c - FIRST_CHAR].xadvance;
        }
    }
    positions.push_back(x);
    return positions;
}

void TextRenderer::addScreenRect(float x, float y, float width, float height, float radius, const glm::vec4& color) {
    // Inset by half a pixel so the fringe straddles the rectangle's edge.
    x += 0.5f;
    y += 0.5f;
    width -= 1.0f;
    height -= 1.0f;
    radius = std::clamp(radius, 0.0f, std::min(width, height) * 0.5f);
    polygonScratch.clear();
    const glm::vec2 corners[4] = {{x + width - radius, y + height - radius}, {x + radius, y + height - radius},
        {x + radius, y + radius}, {x + width - radius, y + radius}};
    for (int corner = 0; corner < 4; ++corner) {
        for (int step = 0; step <= CORNER_SEGMENTS; ++step) {
            const float angle = (static_cast<float>(corner) + static_cast<float>(step) / CORNER_SEGMENTS) *
                std::numbers::pi_v<float> / 2.0f;
            polygonScratch.push_back(corners[corner] + radius * glm::vec2(std::cos(angle), std::sin(angle)));
            if (radius == 0.0f) {
                break;
            }
        }
    }
    addPolygon(polygonScratch, color);
}

void TextRenderer::addPolygon(const std::vector<glm::vec2>& points, const glm::vec4& color) {
    const size_t count = points.size();
    if (count < 3) {
        return;
    }
    const glm::vec4 transparent(glm::vec3(color), 0.0f);
    // Each point's fringe is pushed out along the average of its two edges' outward normals (the polygon is
    // counterclockwise), scaled so the fringe keeps its width at corners.
    std::vector<glm::vec2> fringe(count);
    for (size_t i = 0; i < count; ++i) {
        const glm::vec2& previous = points[(i + count - 1) % count];
        const glm::vec2& current = points[i];
        const glm::vec2& next = points[(i + 1) % count];
        const auto outward = [](const glm::vec2& from, const glm::vec2& to) {
            const glm::vec2 edge = to - from;
            const float length = glm::length(edge);
            return length > 0.0f ? glm::vec2(edge.y, -edge.x) / length : glm::vec2(0.0f);
        };
        glm::vec2 normal = (outward(previous, current) + outward(current, next)) * 0.5f;
        if (const float lengthSquared = glm::dot(normal, normal); lengthSquared > 0.000001f) {
            normal *= std::min(1.0f / lengthSquared, 10.0f);
        }
        fringe[i] = current + normal * FRINGE_WIDTH;
    }
    for (size_t i = 0, j = count - 1; i < count; j = i++) {
        pushQuad(rectVertices, screenVertex(points[j].x, points[j].y, color),
            screenVertex(points[i].x, points[i].y, color), screenVertex(fringe[i].x, fringe[i].y, transparent),
            screenVertex(fringe[j].x, fringe[j].y, transparent));
    }
    for (size_t i = 2; i < count; ++i) {
        rectVertices.insert(rectVertices.end(),
            {screenVertex(points[0].x, points[0].y, color), screenVertex(points[i - 1].x, points[i - 1].y, color),
                screenVertex(points[i].x, points[i].y, color)});
    }
}

void TextRenderer::flushScreen() {
    const Renderer& renderer = Renderer::getInstance();
    const glm::mat4 projection =
        glm::ortho(0.0f, static_cast<float>(renderer.width), 0.0f, static_cast<float>(renderer.height));
    const glm::mat4 identity(1.0f);
    drawCoreProfileVertices(rectVertices, GL_TRIANGLES, identity, identity, projection, 0, false, false);
    drawCoreProfileVertices(
        textVertices, GL_TRIANGLES, identity, identity, projection, screenFont.texture, true, false);
    rectVertices.clear();
    textVertices.clear();
}

bool TextRenderer::isWorldTextInRange(const glm::vec3& position) const {
    const Renderer& renderer = Renderer::getInstance();
    const glm::vec3 cameraDelta =
        position - glm::vec3(renderer.cameraPos[0], renderer.cameraPos[1], renderer.cameraPos[2]);
    return glm::dot(cameraDelta, cameraDelta) <= MAX_WORLD_TEXT_DISTANCE_SQUARED;
}

void TextRenderer::drawWorldText(const std::vector<WorldTextLabel>& labels) {
    if (!worldFont.texture || labels.empty()) {
        return;
    }
    const Renderer& renderer = Renderer::getInstance();
    const auto size = static_cast<float>(worldFont.textureSize);
    worldVertices.clear();
    for (const WorldTextLabel& label : labels) {
        if (!isWorldTextInRange(label.position)) {
            continue;
        }
        // Built in view space, so the text faces the camera.
        const glm::vec3 anchor = renderer.view * glm::vec4(label.position, 1.0f);
        const glm::vec4 color(label.color, 1.0f);
        const float scale = label.size * WORLD_TEXT_SCALE;
        const size_t labelStart = worldVertices.size();
        float x = 0.0f;
        float lowest = 0.0f;
        for (const char character : label.text) {
            const int c = static_cast<unsigned char>(character);
            if (c == '\t') {
                x = advanceTab(x, 0.0f);
                continue;
            }
            if (c < FIRST_CHAR || c >= FIRST_CHAR + CHAR_COUNT) {
                continue;
            }
            const Glyph& glyph = worldFont.glyphs[c - FIRST_CHAR];
            const float left = std::floor(x + glyph.xoff);
            const float top = std::floor(-glyph.yoff);
            const float right = left + static_cast<float>(glyph.x1 - glyph.x0);
            const float bottom = top - static_cast<float>(glyph.y1 - glyph.y0);
            const float u0 = glyph.x0 / size, v0 = glyph.y0 / size, u1 = glyph.x1 / size, v1 = glyph.y1 / size;
            const auto vertex = [&](const float px, const float py, const float u, const float v) {
                return CoreProfileVertex{
                    {anchor.x + px * scale, anchor.y + py * scale, anchor.z}, {0.0f, 0.0f, 1.0f}, color, {u, v}};
            };
            pushQuad(worldVertices, vertex(left, bottom, u0, v1), vertex(right, bottom, u1, v1),
                vertex(right, top, u1, v0), vertex(left, top, u0, v0));
            lowest = worldVertices.size() == labelStart + 6 ? bottom : std::min(lowest, bottom);
            x += glyph.xadvance;
        }
        // Sit the text's lowest point on its position.
        for (size_t i = labelStart; i < worldVertices.size(); ++i) {
            worldVertices[i].position.y -= lowest * scale;
        }
    }
    const glm::mat4 identity(1.0f);
    drawCoreProfileVertices(
        worldVertices, GL_TRIANGLES, identity, identity, renderer.projection, worldFont.texture, true, true);
}
