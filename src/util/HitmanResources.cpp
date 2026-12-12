#include "../../include/NavKit/util/HitmanResources.h"

#include <fstream>
#include <stdexcept>
#include <utility>
#include <vector>

#include "../../include/NavKit/util/GlacierBrick.h"

namespace HitmanResources {
    std::string texturePath(
        const std::string& sourceGame, const std::string& name, const std::string& platformExtension) {
        return GlacierBrick::convertedPath(sourceGame, "textures", name, "texture", platformExtension);
    }

    std::string materialPath(const std::string& sourceGame, const std::string& name) {
        return GlacierBrick::convertedPath(sourceGame, "materials", name, "mi", "pc_mi");
    }

    void writeFile(const std::filesystem::path& path, const void* data, const size_t size) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        if (!file) {
            throw std::runtime_error("could not write '" + path.string() + "'");
        }
    }

    void writeTexture(const std::string& sourceGame, const std::string& name, const GlacierTexture::Texture& texture,
        const std::filesystem::path& content) {
        const GlacierTexture::Resource resource = GlacierTexture::write(texture);
        const auto write = [&](const std::string& path, const std::string& type, const std::vector<uint8_t>& data,
                               const std::vector<std::pair<std::string, std::string>>& references) {
            const std::filesystem::path file =
                content / (GlacierBrick::pathHash(path, GlacierBrick::GAME_HM3) + "." + type);
            writeFile(file, data.data(), data.size());
            const std::string meta =
                GlacierBrick::referencingMetaJson(path, type, data.size(), resource.videoMemory, references);
            writeFile(file.string() + ".meta.json", meta.data(), meta.size());
        };
        const std::string texd = texturePath(sourceGame, name, "pc_mipblock1");
        write(texd, "TEXD", resource.texd, {});
        write(texturePath(sourceGame, name, "pc_texture"), "TEXT", resource.text, {{texd, "9F"}});
    }

    void writeMaterial(const std::string& path, const GlacierMaterial::HitmanMaterial& material,
        const std::filesystem::path& content) {
        const std::filesystem::path file = content / (GlacierBrick::pathHash(path, GlacierBrick::GAME_HM3) + ".MATI");
        writeFile(file, material.data.data(), material.data.size());
        const std::string meta =
            GlacierBrick::referencingMetaJson(path, "MATI", material.data.size(), 0xFFFFFFFF, material.references);
        writeFile(file.string() + ".meta.json", meta.data(), meta.size());
    }
} // namespace HitmanResources
