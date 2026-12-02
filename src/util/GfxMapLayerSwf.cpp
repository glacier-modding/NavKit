#include "../../include/NavKit/util/GfxMapLayerSwf.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <pugixml.hpp>

namespace {
    constexpr std::string_view sliceSuffix = "_ZMapView";
    constexpr std::string_view templateSlice = "SLICE_00";

    pugi::xml_node findTag(const pugi::xml_node& tags, const std::string_view type) {
        for (pugi::xml_node item : tags.children("item")) {
            if (std::string_view(item.attribute("type").as_string()) == type) {
                return item;
            }
        }
        return {};
    }

    std::vector<pugi::xml_node> findTags(const pugi::xml_node& tags, const std::string_view type) {
        std::vector<pugi::xml_node> found;
        for (pugi::xml_node item : tags.children("item")) {
            if (std::string_view(item.attribute("type").as_string()) == type) {
                found.push_back(item);
            }
        }
        return found;
    }

    pugi::xml_document copyNode(const pugi::xml_node& node) {
        pugi::xml_document copy;
        if (!node || !copy.append_copy(node)) {
            throw std::runtime_error("Could not copy a GFX template tag.");
        }
        return copy;
    }

    void setAttribute(pugi::xml_node node, const char* name, const char* value) {
        pugi::xml_attribute attribute = node.attribute(name);
        if (!attribute) {
            attribute = node.append_attribute(name);
        }
        attribute.set_value(value);
    }

    void setAttribute(pugi::xml_node node, const char* name, const unsigned int value) {
        setAttribute(node, name, std::to_string(value).c_str());
    }

    bool allDigits(const std::string_view text) {
        return !text.empty() &&
            std::ranges::all_of(text, [](const char c) { return std::isdigit(static_cast<unsigned char>(c)); });
    }

    // A map layer's name: "SLICE_NN" (at least two digits), or a floor "F<n>" or basement "B<n>".
    bool isLayerName(const std::string_view name) {
        if (name.starts_with("SLICE_")) {
            return name.size() >= 8 && allDigits(name.substr(6));
        }
        return name.size() >= 2 && (name.front() == 'F' || name.front() == 'B') && allDigits(name.substr(1));
    }

    // Splits "<package>.<layer>_ZMapView" into its package and layer name.
    bool parseLayerClassName(const std::string_view name, std::string& package, std::string& layer) {
        if (!name.ends_with(sliceSuffix)) {
            return false;
        }
        const std::string_view className = name.substr(0, name.size() - sliceSuffix.size());
        const size_t dot = className.rfind('.');
        if (dot == std::string_view::npos || dot == 0 || !isLayerName(className.substr(dot + 1))) {
            return false;
        }
        package = std::string(className.substr(0, dot));
        layer = std::string(className.substr(dot + 1));
        return true;
    }

    struct SymbolClassEntry {
        unsigned int characterId;
        std::string name;
    };

    std::vector<SymbolClassEntry> readNamePairs(const pugi::xml_node& tag) {
        std::vector<SymbolClassEntry> entries;
        for (auto id = tag.child("tags").child("item"), name = tag.child("names").child("item"); id && name;
            id = id.next_sibling("item"), name = name.next_sibling("item")) {
            entries.push_back({id.text().as_uint(), name.text().as_string()});
        }
        return entries;
    }

    void writeNamePairs(pugi::xml_node tag, const std::vector<SymbolClassEntry>& entries) {
        tag.remove_child("tags");
        tag.remove_child("names");
        pugi::xml_node ids = tag.append_child("tags");
        pugi::xml_node names = tag.append_child("names");
        for (const auto& [characterId, name] : entries) {
            ids.append_child("item").text().set(std::to_string(characterId).c_str());
            names.append_child("item").text().set(name.c_str());
        }
    }

    std::string replaceAll(std::string text, const std::string_view from, const std::string_view to) {
        for (size_t position = text.find(from); position != std::string::npos;
            position = text.find(from, position + to.size())) {
            text.replace(position, from.size(), to);
        }
        return text;
    }

    // Returns the class names defined by each script of an FFDec DoABC/DoABC2 XML tag, in script order.
    std::vector<std::string> scriptClassNames(const pugi::xml_node& abc) {
        const pugi::xml_node constants = abc.child("constants");
        std::vector<std::string> strings;
        for (pugi::xml_node item : constants.child("constant_string").children("item")) {
            strings.emplace_back(item.text().as_string());
        }
        std::vector<pugi::xml_node> multinames;
        for (pugi::xml_node item : constants.child("constant_multiname").children("item")) {
            multinames.push_back(item);
        }
        std::vector<std::string> names;
        for (pugi::xml_node script : abc.child("script_info").children("item")) {
            std::string name;
            for (pugi::xml_node trait : script.child("traits").child("traits").children("item")) {
                if (std::string_view(trait.attribute("type").as_string()) != "TraitClass") {
                    continue;
                }
                const size_t multiname = trait.attribute("name_index").as_uint();
                if (multiname < multinames.size()) {
                    const size_t string = multinames[multiname].attribute("name_index").as_uint();
                    if (string < strings.size()) {
                        name = strings[string];
                    }
                }
                break;
            }
            names.push_back(std::move(name));
        }
        return names;
    }

    // Makes a DoABC2 tag that defines only "<package>.<layer>" and "<package>.<layer>_ZMapView", by renaming the
    // template's SLICE_00 classes. The common base classes they extend resolve to the template's own ABC block.
    pugi::xml_document createSliceAbc(const pugi::xml_node& templateAbcTag, const std::string& slice) {
        pugi::xml_document copy = copyNode(templateAbcTag);
        pugi::xml_node tag = copy.first_child();
        setAttribute(tag, "name", ("NavKit_" + slice).c_str());
        pugi::xml_node abc = tag.child("abc");
        for (pugi::xml_node item : abc.child("constants").child("constant_string").children("item")) {
            const std::string text = item.text().as_string();
            if (text.find(templateSlice) != std::string::npos) {
                item.text().set(replaceAll(text, templateSlice, slice).c_str());
            }
        }

        const std::vector<std::string> classNames = scriptClassNames(abc);
        pugi::xml_node scripts = abc.child("script_info");
        std::vector<pugi::xml_node> removed;
        size_t kept = 0;
        size_t index = 0;
        for (pugi::xml_node script : scripts.children("item")) {
            const std::string& name = classNames[index++];
            if (name == slice || name == slice + std::string(sliceSuffix)) {
                ++kept;
            } else {
                removed.push_back(script);
            }
        }
        if (kept != 2) {
            throw std::runtime_error("The GFX template's ActionScript does not define " + std::string(templateSlice) +
                " and " + std::string(templateSlice) + std::string(sliceSuffix) + " in their own scripts.");
        }
        for (pugi::xml_node script : removed) {
            scripts.remove_child(script);
        }
        return copy;
    }

    // Replaces `from` with `to` in every attribute value and text of `node` and its descendants.
    void renameEverywhere(pugi::xml_node node, const std::string_view from, const std::string_view to) {
        for (pugi::xml_attribute attribute : node.attributes()) {
            if (const std::string value = attribute.value(); value.find(from) != std::string::npos) {
                attribute.set_value(replaceAll(value, from, to).c_str());
            }
        }
        for (pugi::xml_node child : node.children()) {
            if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) {
                if (const std::string value = child.value(); value.find(from) != std::string::npos) {
                    child.set_value(replaceAll(value, from, to).c_str());
                }
            } else {
                renameEverywhere(child, from, to);
            }
        }
    }

    std::string formatTwoDigits(const size_t value) {
        std::ostringstream text;
        text.width(2);
        text.fill('0');
        text << value;
        return text.str();
    }
} // namespace

namespace GfxMapLayerSwf {
    unsigned int backgroundShapeId(const size_t layerIndex) {
        return static_cast<unsigned int>(layerIndex * 3 + 1);
    }

    unsigned int layerShapeId(const size_t layerIndex) {
        return static_cast<unsigned int>(layerIndex * 3 + 2);
    }

    unsigned int spriteId(const size_t layerIndex) {
        return static_cast<unsigned int>(layerIndex * 3 + 3);
    }

    std::string sliceName(const size_t layerIndex) {
        return "SLICE_" + formatTwoDigits(layerIndex);
    }

    bool isBackgroundMapSpaceName(const std::string_view name) {
        std::string lower(name);
        std::ranges::transform(lower, lower.begin(), [](const unsigned char c) { return std::tolower(c); });
        // The game's scenes name it "...Background" or, with a satellite image, "..._SAT".
        return lower.find("background") != std::string::npos || lower == "sat" ||
            (lower.size() > 4 && lower.ends_with("_sat"));
    }

    std::string mapLayerPackage(const std::string_view className) {
        const size_t dot = className.rfind('.');
        if (dot == std::string_view::npos || dot == 0 || !isLayerName(className.substr(dot + 1))) {
            return {};
        }
        return std::string(className.substr(0, dot));
    }

    std::string mapLayerName(const std::string_view className) {
        if (mapLayerPackage(className).empty()) {
            return {};
        }
        return std::string(className.substr(className.rfind('.') + 1));
    }

    std::vector<std::string> orderedLayerNames(std::vector<std::string> names) {
        std::erase_if(names, [](const std::string& name) { return !isLayerName(name); });
        const auto key = [](const std::string& name) {
            if (name.starts_with("SLICE_")) {
                return std::pair{2, std::stoll(name.substr(6))};
            }
            const long long number = std::stoll(name.substr(1));
            return name.front() == 'B' ? std::pair{0, -number} : std::pair{1, number};
        };
        std::ranges::sort(names, [&](const std::string& a, const std::string& b) { return key(a) < key(b); });
        names.erase(std::unique(names.begin(), names.end()), names.end());
        return names;
    }

    std::string spriteLayerName(const std::string_view folderName) {
        const size_t slicePosition = folderName.find(".SLICE_");
        const size_t floorPosition = folderName.find(".F");
        size_t dotPosition = std::string_view::npos;
        size_t numberStart = std::string_view::npos;
        if (slicePosition != std::string_view::npos) {
            dotPosition = slicePosition;
            numberStart = slicePosition + 7;
        } else if (floorPosition != std::string_view::npos) {
            dotPosition = floorPosition;
            numberStart = floorPosition + 2;
        } else if (const size_t bareSlice = folderName.find("SLICE_"); bareSlice != std::string_view::npos) {
            // A class without a package.
            numberStart = bareSlice + 6;
        } else {
            return {};
        }
        size_t numberEnd = numberStart;
        while (numberEnd < folderName.size() && std::isdigit(static_cast<unsigned char>(folderName[numberEnd]))) {
            ++numberEnd;
        }
        if (numberEnd == numberStart || folderName.find("ZMapView", numberEnd) == std::string_view::npos) {
            return {};
        }
        const std::string level = "Level " + std::string(folderName.substr(numberStart, numberEnd - numberStart));

        // FFDec prefixes the class name with "DefineSprite_<id>_".
        size_t packageStart = 0;
        if (constexpr std::string_view prefix = "DefineSprite_"; folderName.starts_with(prefix)) {
            size_t idEnd = prefix.size();
            while (idEnd < folderName.size() && std::isdigit(static_cast<unsigned char>(folderName[idEnd]))) {
                ++idEnd;
            }
            if (idEnd < folderName.size() && folderName[idEnd] == '_') {
                packageStart = idEnd + 1;
            }
        }
        if (dotPosition == std::string_view::npos || dotPosition <= packageStart) {
            return level;
        }
        return std::string(folderName.substr(packageStart, dotPosition - packageStart)) + ": " + level;
    }

    int layerSliceNumber(const std::string_view layerName) {
        const size_t levelPosition = layerName.rfind("Level ");
        if (levelPosition == std::string_view::npos ||
            (levelPosition != 0 && !layerName.substr(0, levelPosition).ends_with(": "))) {
            return -1;
        }
        const std::string_view digits = layerName.substr(levelPosition + 6);
        if (digits.empty() ||
            !std::ranges::all_of(digits, [](const char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
            return -1;
        }
        return std::stoi(std::string(digits));
    }

    bool isValidMapPackageName(const std::string_view package) {
        const auto isIdentifierStart = [](const char c) {
            return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$';
        };
        return !package.empty() && isIdentifierStart(package.front()) &&
            std::ranges::all_of(package,
                [&](const char c) { return isIdentifierStart(c) || std::isdigit(static_cast<unsigned char>(c)); });
    }

    std::optional<std::pair<double, double>> svgCanvasSize(const std::string_view svg) {
        const size_t start = svg.find("<svg");
        if (start == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view tag = svg.substr(start, svg.find('>', start) - start);
        const auto attribute = [&tag](const std::string_view name) -> std::optional<std::string> {
            const std::string key = " " + std::string(name) + "=\"";
            const size_t position = tag.find(key);
            if (position == std::string_view::npos) {
                return std::nullopt;
            }
            const size_t valueStart = position + key.size();
            const size_t valueEnd = tag.find('"', valueStart);
            if (valueEnd == std::string_view::npos) {
                return std::nullopt;
            }
            return std::string(tag.substr(valueStart, valueEnd - valueStart));
        };
        try {
            if (const auto viewBox = attribute("viewBox")) {
                std::istringstream values(*viewBox);
                double x = 0;
                double y = 0;
                double width = 0;
                double height = 0;
                if (values >> x >> y >> width >> height && width > 0 && height > 0) {
                    return std::pair{width, height};
                }
            }
            const auto width = attribute("width");
            const auto height = attribute("height");
            if (width && height && std::stod(*width) > 0 && std::stod(*height) > 0) {
                return std::pair{std::stod(*width), std::stod(*height)};
            }
        } catch (const std::exception&) {
        }
        return std::nullopt;
    }

    std::string materialName(const std::string_view mati) {
        const size_t end = mati.find(std::string_view(".mi\0", 4));
        if (end == std::string_view::npos) {
            return {};
        }
        size_t start = end;
        const auto isNamePart = [](const char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        };
        while (start > 0 && isNamePart(mati[start - 1])) {
            --start;
        }
        return start == end ? std::string() : std::string(mati.substr(start, end + 3 - start));
    }

    namespace {
        bool containsAny(const std::string_view name, const std::initializer_list<std::string_view> parts) {
            std::string lowerName(name);
            std::ranges::transform(
                lowerName, lowerName.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return std::ranges::any_of(
                parts, [&lowerName](const std::string_view part) { return lowerName.find(part) != std::string::npos; });
        }
    } // namespace

    bool isSurfaceMaterial(const std::string_view name, const std::string_view extra) {
        if (containsAny(name, {"decal", "snow"})) {
            return false;
        }
        for (size_t start = 0; start <= extra.size();) {
            const size_t end = std::min(extra.find(',', start), extra.size());
            std::string token(extra.substr(start, end - start));
            std::erase_if(token, [](const char c) { return c == ' ' || c == '\t'; });
            std::ranges::transform(token, token.begin(), [](const unsigned char c) { return std::tolower(c); });
            if (!token.empty() && containsAny(name, {token})) {
                return true;
            }
            start = end + 1;
        }
        return containsAny(name,
            {"fx_mesh_water", "fx_fountain_water", "plowed", "plank", "plywood_normal", "asphalt", "gravel", "pebble",
                "pavement", "cobble", "curb", "paving", "road", "stone_path", "terrace_stone", "tarmac"});
    }

    // Like isLandMaterial, but distant mountains are land.
    static bool isNearLandMaterial(const std::string_view name) {
        return (containsAny(name, {"water", "ocean", "river"}) &&
                   !containsAny(name, {"hyacinth", "hose", "watermelon", "decal"})) ||
            !containsAny(name,
                {"decal", "fx_", "sky_", "skyline", "occlu", "hyacinth", "hose", "canop", "cloud", "fog", "smoke",
                    "mist", "light", "glow", "flare", "godray", "tree", "leaves", "leaf", "palm", "foliage", "bush",
                    "ivy", "hedge", "scatter", "fur_shader", "glass", "shadow", "invisible", "billboard", "banner",
                    "poster", "_sign", "umbrella", "sunsail", "_net_", "neon", "flag", "wire", "cable"});
    }

    bool isLandMaterial(const std::string_view name, const bool mountains) {
        return isNearLandMaterial(name) &&
            (mountains || !containsAny(name, {"mountain"}) || containsAny(name, {"water", "ocean", "river"}));
    }

    Point layerCanvasOffset(
        const Point& canvas, const std::optional<Point>& layer, const std::optional<Point>& background) {
        if (!layer && !background) {
            return {};
        }
        Point origin = layer ? *layer : *background;
        if (background) {
            origin.x = std::min(origin.x, background->x);
            origin.y = std::max(origin.y, background->y);
        }
        return {canvas.x - origin.x, origin.y - canvas.y};
    }

    std::vector<std::string> layerNamesByHeight(
        const std::vector<std::string>& names, const std::vector<std::optional<double>>& bottoms) {
        if (names.size() != bottoms.size() ||
            !std::ranges::all_of(bottoms, [](const std::optional<double>& bottom) { return bottom.has_value(); })) {
            return names;
        }
        std::vector<size_t> order(bottoms.size());
        for (size_t layer = 0; layer < order.size(); ++layer) {
            order[layer] = layer;
        }
        std::ranges::stable_sort(order, [&](const size_t a, const size_t b) { return *bottoms[a] < *bottoms[b]; });
        std::vector<std::string> layerNames(names.size());
        for (size_t rank = 0; rank < order.size(); ++rank) {
            layerNames[order[rank]] = names[rank];
        }
        return layerNames;
    }

    std::string createMapLayerSwfXml(const std::string_view templateXml, const size_t layerCount,
        const double canvasWidth, const double canvasHeight, const std::string_view newPackage,
        const std::vector<std::string>& layerNames, const std::vector<Point>& layerOffsets) {
        if (layerCount == 0) {
            throw std::runtime_error("The loaded scene has no map layers.");
        }
        if (!layerNames.empty() && layerNames.size() != layerCount) {
            throw std::runtime_error("The map layer names do not match the number of map layers.");
        }
        std::vector<std::string> names = layerNames;
        if (names.empty()) {
            for (size_t layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
                names.push_back(sliceName(layerIndex));
            }
        }
        if (!std::ranges::all_of(names, [](const std::string& name) { return isLayerName(name); }) ||
            std::set<std::string>(names.begin(), names.end()).size() != names.size()) {
            throw std::runtime_error("The map layer names are not distinct SLICE_NN, F<n> or B<n> names.");
        }
        // Shape bounds are signed twips; keep well inside FFDec's 31-bit limit.
        if (!(canvasWidth > 0) || !(canvasHeight > 0) || canvasWidth > 1e6 || canvasHeight > 1e6) {
            throw std::runtime_error("The map canvas size is not valid.");
        }
        if (!layerOffsets.empty() && layerOffsets.size() != layerCount) {
            throw std::runtime_error("The map layer offsets do not match the number of map layers.");
        }
        if (!std::ranges::all_of(layerOffsets,
                [](const Point& offset) { return std::abs(offset.x) <= 1e6 && std::abs(offset.y) <= 1e6; })) {
            throw std::runtime_error("The map layer offsets are not valid.");
        }
        // Character IDs are 16-bit; each layer uses three of them.
        if (layerCount > (std::numeric_limits<std::uint16_t>::max() - 1) / 3) {
            throw std::runtime_error("The scene has too many map layers for a GFX file.");
        }

        pugi::xml_document document;
        if (const pugi::xml_parse_result result = document.load_buffer(templateXml.data(), templateXml.size());
            !result) {
            throw std::runtime_error("Could not parse FFDec's GFX template XML: " + std::string(result.description()));
        }
        pugi::xml_node swf = document.child("swf");
        pugi::xml_node tags = swf.child("tags");
        const pugi::xml_node shapeTemplate = findTag(tags, "DefineShape3Tag");
        const pugi::xml_node spriteTemplate = findTag(tags, "DefineSpriteTag");
        const pugi::xml_node showFrame = findTag(tags, "ShowFrameTag");
        const pugi::xml_node fileAttributes = findTag(tags, "FileAttributesTag");
        const pugi::xml_node abcTemplate = findTag(tags, "DoABC2Tag");
        const pugi::xml_node symbolClassTemplate = findTag(tags, "SymbolClassTag");
        const pugi::xml_node exportTemplate = findTag(tags, "ExportAssetsTag");
        if (!swf || !tags || !shapeTemplate || !shapeTemplate.child("shapeBounds") || !spriteTemplate || !showFrame ||
            !fileAttributes) {
            throw std::runtime_error("The GFX template is missing required shape, sprite, or frame tags.");
        }
        if (!abcTemplate || !symbolClassTemplate || !exportTemplate) {
            throw std::runtime_error("The GFX template is missing its ActionScript, SymbolClass, or export tags.");
        }
        const pugi::xml_node placeTemplate = findTag(spriteTemplate.child("subTags"), "PlaceObject2Tag");
        if (!placeTemplate || !placeTemplate.child("matrix")) {
            throw std::runtime_error("The GFX template sprite has no replaceable shape placement.");
        }

        // The template binds its map sprites to "<package>.SLICE_NN_ZMapView" and the main timeline (ID 0) to the
        // document class; the generated GFX keeps that ActionScript and binding.
        std::string package;
        std::string mainClass;
        std::set<std::string> templateSlices;
        for (const auto& [characterId, name] : readNamePairs(symbolClassTemplate)) {
            std::string slicePackage;
            std::string layer;
            if (characterId == 0) {
                mainClass = name;
            } else if (parseLayerClassName(name, slicePackage, layer)) {
                if (!package.empty() && package != slicePackage) {
                    throw std::runtime_error("The GFX template binds map layers from more than one package.");
                }
                package = slicePackage;
                templateSlices.insert(layer);
            }
        }
        if (package.empty() || mainClass.empty() || !templateSlices.contains(std::string(templateSlice))) {
            throw std::runtime_error("The GFX template does not bind a document class and SLICE_00 map layer.");
        }
        if (!newPackage.empty() && newPackage != package) {
            if (!isValidMapPackageName(newPackage)) {
                throw std::runtime_error(
                    "The map class package '" + std::string(newPackage) + "' is not an ActionScript identifier.");
            }
            // The package names the ActionScript namespace and classes, the SymbolClass and export names, the
            // document class and the ABC tag, so it is renamed wherever the template has it.
            renameEverywhere(swf, package, newPackage);
            mainClass = replaceAll(mainClass, package, newPackage);
            package = std::string(newPackage);
        }

        const pugi::xml_document shapeCopy = copyNode(shapeTemplate);
        const pugi::xml_document spriteCopy = copyNode(spriteTemplate);
        const pugi::xml_document placeCopy = copyNode(placeTemplate);
        const pugi::xml_document showFrameCopy = copyNode(showFrame);
        const pugi::xml_document abcCopy = copyNode(abcTemplate);
        const pugi::xml_document symbolClassCopy = copyNode(symbolClassTemplate);
        const pugi::xml_document exportCopy = copyNode(exportTemplate);
        // FFDec's -importShapes fits each SVG into these bounds, so they are the canvas at one unit per metre.
        const long long widthTwips = std::llround(canvasWidth * 20.0);
        const long long heightTwips = std::llround(canvasHeight * 20.0);
        // Like the game's map GFX files, a layer's shapes are drawn away from the sprite's origin rather than placed
        // with a translation.
        const auto setBounds = [&](const pugi::xml_node shape, const size_t layerIndex) {
            const Point offset = layerOffsets.empty() ? Point{} : layerOffsets[layerIndex];
            const long long left = std::llround(offset.x * 20.0);
            const long long top = std::llround(offset.y * 20.0);
            const long long right = left + widthTwips;
            const long long bottom = top + heightTwips;
            int bits = 1;
            while ((1LL << (bits - 1)) <=
                std::max({std::llabs(left), std::llabs(top), std::llabs(right), std::llabs(bottom)})) {
                ++bits;
            }
            pugi::xml_node bounds = shape.child("shapeBounds");
            bounds.attribute("Xmin").set_value(left);
            bounds.attribute("Ymin").set_value(top);
            bounds.attribute("Xmax").set_value(right);
            bounds.attribute("Ymax").set_value(bottom);
            bounds.attribute("nbits").set_value(bits);
        };

        std::vector<pugi::xml_document> headerCopies;
        for (const std::string_view type :
            {"ExporterInfo", "FileAttributesTag", "MetadataTag", "SetBackgroundColorTag", "FrameLabelTag"}) {
            if (const pugi::xml_node item = findTag(tags, type)) {
                headerCopies.push_back(copyNode(item));
            }
        }

        tags.remove_children();
        for (const pugi::xml_document& header : headerCopies) {
            tags.append_copy(header.first_child());
        }
        findTag(tags, "FileAttributesTag").attribute("actionScript3").set_value(true);
        swf.attribute("frameCount").set_value(1);

        const auto addPlacement = [&placeCopy](pugi::xml_node subTags, const unsigned int characterId,
                                      const unsigned int depth) {
            pugi::xml_node placement = subTags.append_copy(placeCopy.first_child());
            placement.attribute("characterId").set_value(characterId);
            placement.attribute("depth").set_value(depth);
            pugi::xml_node matrix = placement.child("matrix");
            matrix.attribute("scaleX").set_value("1.0");
            matrix.attribute("scaleY").set_value("1.0");
            matrix.attribute("translateX").set_value(0);
            matrix.attribute("translateY").set_value(0);
        };

        std::vector<SymbolClassEntry> layerClasses;
        for (size_t layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
            pugi::xml_node background = tags.append_copy(shapeCopy.first_child());
            background.attribute("shapeId").set_value(backgroundShapeId(layerIndex));
            setBounds(background, layerIndex);
            pugi::xml_node shape = tags.append_copy(shapeCopy.first_child());
            shape.attribute("shapeId").set_value(layerShapeId(layerIndex));
            setBounds(shape, layerIndex);

            // Like the game's map GFX files, a layer sprite has no frames of its own: just its shape placements.
            pugi::xml_node sprite = tags.append_copy(spriteCopy.first_child());
            sprite.attribute("spriteId").set_value(spriteId(layerIndex));
            sprite.attribute("frameCount").set_value(0);
            pugi::xml_node subTags = sprite.child("subTags");
            subTags.remove_children();
            addPlacement(subTags, backgroundShapeId(layerIndex), 1);
            addPlacement(subTags, layerShapeId(layerIndex), 2);
            layerClasses.push_back(
                {spriteId(layerIndex), package + "." + names[layerIndex] + std::string(sliceSuffix)});
        }

        pugi::xml_node exportAssets = tags.append_copy(exportCopy.first_child());
        writeNamePairs(exportAssets, layerClasses);
        tags.append_copy(abcCopy.first_child());
        for (size_t layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
            if (!templateSlices.contains(names[layerIndex])) {
                const pugi::xml_document sliceAbc = createSliceAbc(abcCopy.first_child(), names[layerIndex]);
                tags.append_copy(sliceAbc.first_child());
            }
        }
        std::vector<SymbolClassEntry> symbolClasses = layerClasses;
        symbolClasses.push_back({0, mainClass});
        pugi::xml_node symbolClass = tags.append_copy(symbolClassCopy.first_child());
        writeNamePairs(symbolClass, symbolClasses);
        tags.append_copy(showFrameCopy.first_child());

        std::ostringstream output;
        document.save(output, "  ", pugi::format_default, pugi::encoding_utf8);
        return output.str();
    }

    std::string validateMapLayerSwfXml(
        const std::string_view gfxXml, const size_t layerCount, const std::vector<std::string>& layerNames) {
        std::vector<std::string> names = layerNames;
        if (names.empty()) {
            for (size_t layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
                names.push_back(sliceName(layerIndex));
            }
        }
        pugi::xml_document document;
        if (const pugi::xml_parse_result result = document.load_buffer(gfxXml.data(), gfxXml.size()); !result) {
            return "Could not parse FFDec's GFX XML: " + std::string(result.description());
        }
        const pugi::xml_node swf = document.child("swf");
        const pugi::xml_node tags = swf.child("tags");
        if (!swf || !tags) {
            return "The GFX XML has no tags.";
        }
        if (!swf.attribute("gfx").as_bool()) {
            return "The output is not a GFX file.";
        }
        const pugi::xml_node fileAttributes = findTag(tags, "FileAttributesTag");
        if (!fileAttributes || !fileAttributes.attribute("actionScript3").as_bool()) {
            return "The GFX file does not enable ActionScript 3.";
        }
        const std::vector<pugi::xml_node> abcTags = findTags(tags, "DoABC2Tag");
        const pugi::xml_node symbolClass = findTag(tags, "SymbolClassTag");
        const pugi::xml_node exportAssets = findTag(tags, "ExportAssetsTag");
        if (abcTags.empty() || !symbolClass || !exportAssets) {
            return "The GFX file is missing its ActionScript, SymbolClass, or export tags.";
        }

        std::set<std::string> definedClasses;
        for (const pugi::xml_node& abcTag : abcTags) {
            const pugi::xml_node abc = abcTag.child("abc");
            const pugi::xml_node constants = abc.child("constants");
            std::vector<std::string> strings;
            for (pugi::xml_node item : constants.child("constant_string").children("item")) {
                strings.emplace_back(item.text().as_string());
            }
            std::vector<pugi::xml_node> namespaces;
            for (pugi::xml_node item : constants.child("constant_namespace").children("item")) {
                namespaces.push_back(item);
            }
            std::vector<pugi::xml_node> multinames;
            for (pugi::xml_node item : constants.child("constant_multiname").children("item")) {
                multinames.push_back(item);
            }
            for (pugi::xml_node script : abc.child("script_info").children("item")) {
                for (pugi::xml_node trait : script.child("traits").child("traits").children("item")) {
                    if (std::string_view(trait.attribute("type").as_string()) != "TraitClass") {
                        continue;
                    }
                    const size_t multinameIndex = trait.attribute("name_index").as_uint();
                    if (multinameIndex >= multinames.size()) {
                        continue;
                    }
                    const pugi::xml_node multiname = multinames[multinameIndex];
                    const size_t nameIndex = multiname.attribute("name_index").as_uint();
                    const size_t namespaceIndex = multiname.attribute("namespace_index").as_uint();
                    if (nameIndex >= strings.size() || namespaceIndex >= namespaces.size()) {
                        continue;
                    }
                    const size_t packageIndex = namespaces[namespaceIndex].attribute("name_index").as_uint();
                    const std::string packageName = packageIndex < strings.size() ? strings[packageIndex] : "";
                    definedClasses.insert(
                        packageName.empty() ? strings[nameIndex] : packageName + "." + strings[nameIndex]);
                }
            }
        }

        std::map<unsigned int, std::string> boundClasses;
        for (const auto& [characterId, name] : readNamePairs(symbolClass)) {
            boundClasses[characterId] = name;
        }
        std::map<unsigned int, std::string> exportedNames;
        for (const auto& [characterId, name] : readNamePairs(exportAssets)) {
            exportedNames[characterId] = name;
        }
        const auto mainClass = boundClasses.find(0);
        if (mainClass == boundClasses.end() || !definedClasses.contains(mainClass->second)) {
            return "The GFX file does not bind its document class.";
        }

        std::map<unsigned int, pugi::xml_node> sprites;
        std::set<unsigned int> shapes;
        size_t layerSprites = 0;
        for (pugi::xml_node item : tags.children("item")) {
            const std::string_view type = item.attribute("type").as_string();
            if (type.starts_with("DefineShape")) {
                shapes.insert(item.attribute("shapeId").as_uint());
            } else if (type == "DefineSpriteTag") {
                sprites[item.attribute("spriteId").as_uint()] = item;
            }
        }

        std::string package;
        for (const auto& [characterId, className] : boundClasses) {
            std::string classPackage;
            std::string slice;
            if (characterId == 0 || !parseLayerClassName(className, classPackage, slice)) {
                continue;
            }
            ++layerSprites;
            if (std::ranges::find(names, slice) == names.end()) {
                return "The GFX file binds an unexpected map layer " + slice + ".";
            }
            if (!package.empty() && classPackage != package) {
                return "The GFX file binds map layers from more than one package.";
            }
            package = classPackage;
            if (!definedClasses.contains(className) || !definedClasses.contains(classPackage + "." + slice)) {
                return "The GFX file's ActionScript does not define the classes for map layer " + slice + ".";
            }
            const auto exported = exportedNames.find(characterId);
            if (exported == exportedNames.end() || exported->second != className) {
                return "The GFX file does not export map layer " + slice + " under its class name.";
            }
            const auto sprite = sprites.find(characterId);
            if (sprite == sprites.end()) {
                return "The GFX file binds map layer " + slice + " to a missing sprite.";
            }
            if (sprite->second.attribute("frameCount").as_uint(1) != 0) {
                return "Map layer " + slice + " is not a frameless sprite like the game's map layers.";
            }
            unsigned int expectedDepth = 1;
            for (pugi::xml_node subTag : sprite->second.child("subTags").children("item")) {
                if (std::string_view(subTag.attribute("type").as_string()) != "PlaceObject2Tag") {
                    return "Map layer " + slice + " contains a " + subTag.attribute("type").as_string() +
                        "; the game's map layers only place shapes.";
                }
                const pugi::xml_node matrix = subTag.child("matrix");
                if (subTag.attribute("depth").as_uint() != expectedDepth++ ||
                    !shapes.contains(subTag.attribute("characterId").as_uint()) || !matrix ||
                    matrix.attribute("scaleX").as_double() != 1.0 || matrix.attribute("scaleY").as_double() != 1.0 ||
                    matrix.attribute("translateX").as_int() != 0 || matrix.attribute("translateY").as_int() != 0) {
                    return "Map layer " + slice + " does not place its shapes like the game's map layers.";
                }
            }
            if (expectedDepth == 1) {
                return "Map layer " + slice + " has no shapes.";
            }
        }
        if (layerSprites != layerCount) {
            return "The GFX file has " + std::to_string(layerSprites) + " map layers instead of " +
                std::to_string(layerCount) + ".";
        }
        return {};
    }
} // namespace GfxMapLayerSwf
