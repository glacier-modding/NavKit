#include "../../include/NavKit/util/GfxMapStyle.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <stdexcept>

#include <simdjson.h>

namespace GfxMapStyle {
    namespace {
        struct Tone {
            std::string name;
            std::string label;
            std::string color; // of the official maps, as GfxMap.py's GFX_TONES has it
            std::string help;
        };

        // Function-local, as ProjectSettings.cpp's static defaults use the tones before this file's statics exist.
        const std::vector<Tone>& toneList() {
            static const std::vector<Tone> list = {
                {"ground", "Ground", "#bec3c6", "Outdoor floor and the land around it."},
                {"indoor", "Indoor floor", "#a7adb2", "Floor under a roof, tall grass, roads and fields."},
                {"stairs", "Stairs", "#d5d8da", "Stairs."},
                {"middle", "Middle", "#9ba2a7", "A tone between indoor floor and solid, which some maps use."},
                {"solid", "Solid", "#767f86", "Walls, closed-off areas and buildings."},
                {"rock", "Rock", "#555c61", "Rocks and cliffs."},
                {"dark", "Dark", "#363a3d", "A dark tone, such as of shores."},
                {"empty", "Empty", "#1c1e20",
                    "The map's canvas, and water. NavKit shows the scene through it rather than this colour."}};
            return list;
        }

        const std::vector<Choice>& toneChoices() {
            static const std::vector<Choice> choices = [] {
                std::vector<Choice> result;
                for (const Tone& tone : toneList()) {
                    result.emplace_back(tone.name, tone.label);
                }
                return result;
            }();
            return choices;
        }

        // The tones, and what comes before and after them.
        std::vector<Choice> tonesWith(std::vector<Choice> before, const std::vector<Choice>& after = {}) {
            before.insert(before.end(), toneChoices().begin(), toneChoices().end());
            before.insert(before.end(), after.begin(), after.end());
            return before;
        }

        Choice automatic() {
            return {"auto", "Automatic"};
        }

        Choice hidden() {
            return {"hidden", "Show what is below"};
        }

        Option tone(std::string key, std::string group, std::string label, std::string defaultValue, std::string help) {
            return {std::move(key), std::move(group), std::move(label), std::move(help), Kind::Choice,
                std::move(defaultValue), tonesWith({}, {hidden()})};
        }

        // A tone that is like another option's unless it is chosen.
        Option otherTone(std::string key, std::string group, std::string label, std::string help) {
            return {std::move(key), std::move(group), std::move(label), std::move(help), Kind::Choice, "auto",
                tonesWith({{"auto", "The same"}}, {hidden()})};
        }

        Option choice(std::string key, std::string group, std::string label, std::string defaultValue,
            std::vector<Choice> choices, std::string help) {
            return {std::move(key), std::move(group), std::move(label), std::move(help), Kind::Choice,
                std::move(defaultValue), std::move(choices)};
        }

        Option number(std::string key, std::string group, std::string label, std::string defaultValue, double minimum,
            double maximum, double step, std::string help) {
            return {std::move(key), std::move(group), std::move(label), std::move(help), Kind::Number,
                std::move(defaultValue), {}, minimum, maximum, step};
        }

        bool isColor(const std::string_view text) {
            return text.size() == 7 && text[0] == '#' && std::all_of(text.begin() + 1, text.end(), [](const char c) {
                return std::isxdigit(static_cast<unsigned char>(c)) != 0;
            });
        }

        std::string lowerCase(std::string text) {
            std::ranges::transform(
                text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        }

        std::vector<Option> makeStyleOptions();

        std::vector<Option> makeOptions() {
            std::vector<Option> colors;
            for (const Tone& tone : toneList()) {
                colors.push_back({colorKey(tone.name), "Colours", tone.label,
                    tone.help + " Changing it recolours the map NavKit built at once.", Kind::Color, tone.color});
            }
            std::vector<Option> all = makeStyleOptions();
            all.insert(all.begin(), colors.begin(), colors.end());
            return all;
        }

        std::vector<Option> makeStyleOptions() {
            const std::string level = "This level";
            const std::string details = "Details";
            const std::string lower = "Levels below";
            const std::string upper = "Levels above";
            const std::string land = "Surroundings";
            return {
                tone("outdoorFloor", level, "Outdoor floor", "ground", "Walkable floor under the open sky."),
                tone("indoorFloor", level, "Indoor floor", "indoor", "Walkable floor under a roof."),
                tone("stairs", level, "Stairs", "stairs", "Stairs of the level."),
                tone("walls", level, "Walls", "solid", "Walls and what stands in the way."),
                tone("solids", level, "Closed-off areas", "solid",
                    "Areas that nobody can walk in, closed off by walls."),
                otherTone("lowSolids", level, "Low closed-off areas",
                    "Closed-off areas with nothing high on them, such as flower beds, lawns and open courtyards. The "
                    "same: like other closed-off areas."),
                choice("naturalSolids", level, "Natural closed-off areas", "auto", tonesWith({automatic()}, {hidden()}),
                    "Closed-off areas that are rocks, or natural ground (see Details). Automatic: like rock in scenes "
                    "without a background map space, else like other closed-off areas."),
                tone("tallGrassTone", level, "Tall grass", "indoor", "Tall grass that one can hide in."),
                tone("roadTone", level, "Roads and fields", "indoor",
                    "Roads, paths, fields, planks and the extra materials (see Details), where they stand out."),

                choice("indoors", details, "What is indoors", "auto",
                    {{"auto", "Rooms and what is under a low roof"},
                        {"enclosed", "The same, without roofs with open sides"}, {"rooms", "The scene's rooms"},
                        {"roofs", "What is under a low roof"}},
                    "Which floor is indoors. Canopies and pavilions have roofs with open sides."),
                number("roofHeight", details, "Low roofs are up to (m)", "8", 2.0, 100.0, 1.0,
                    "Floor outside the scene's rooms is indoors under a roof that is at most this high above it."),
                number("highCeiling", details, "High ceilings are outdoors from (m)", "0", 0.0, 100.0, 1.0,
                    "Floor with a ceiling higher than this, such as in atriums and hangars, looks like outdoor floor. "
                    "0: no ceiling does that."),
                number("wallThickness", details, "Wall thickness (m)", "0.6", 0.2, 2.0, 0.1,
                    "How thick walls are drawn at least."),
                choice("obstacles", details, "Obstacles", "all",
                    {{"all", "All"}, {"large", "Large ones"}, {"walls", "Walls only"}},
                    "How much of what stands in the way, besides walls, is drawn: counters, planters, hedges, "
                    "furniture."),
                choice("naturalKind", details, "Natural closed-off areas are", "rocks",
                    {{"rocks", "Rocks and cliffs"}, {"ground", "Any natural ground"}},
                    "Which closed-off areas count as natural, by their materials' names."),
                choice("tallGrass", details, "Tall grass", "auto", {automatic(), {"on", "Shown"}, {"off", "Not shown"}},
                    "Automatic: shown in scenes without a background map space."),
                choice("roads", details, "Roads and paths", "auto",
                    {automatic(), {"on", "Stand out"}, {"off", "Like other ground"}},
                    "Automatic: they stand out where most of the ground is natural."),
                {"roadMaterials", details, "Extra materials that stand out",
                    "Names, or parts of names, of materials (MATI) whose floor stands out like fields, separated by "
                    "commas. Such as wetbeach for wet sand.",
                    Kind::Text, ""},

                choice("lowerLevels", lower, "Shown", "all",
                    {{"all", "All"}, {"next", "The next one"}, {"none", "None"}},
                    "Which of the levels below show where a level has nothing itself."),
                tone("lowerOutdoor", lower, "Outdoor floor", "ground", "Outdoor floor of the levels below."),
                tone("lowerIndoor", lower, "Rooms seen from above", "solid", "Rooms with a roof, seen from above it."),
                tone("lowerOpening", lower, "Rooms seen from inside", "solid",
                    "Rooms of the levels below that one can look down into, such as atriums."),
                otherTone("lowerHalls", lower, "Outdoor floor in halls",
                    "Outdoor floor of the levels below under a roof that is above this level, such as glass halls."),
                otherTone("lowerCovered", lower, "Outdoor floor under a lower roof",
                    "Outdoor floor of the levels below that a roof hides from this level."),
                otherTone("lowerRoofs", lower, "Outdoor floor on top of rooms",
                    "Roofs and terraces of the levels below. Unlike gardens and streets, they have rooms below them."),
                number("lowerFarFrom", lower, "Far below from (m)", "0", 0.0, 1000.0, 1.0,
                    "How far below this level outdoor floor is far below. 0: none is."),
                otherTone("lowerFar", lower, "Outdoor floor far below", "Outdoor floor that deep below this level."),
                number("lowerDrop", lower, "Walls at drops from (m)", "2.5", 0.0, 1000.0, 0.5,
                    "Where this level's floor ends at least this high above the floor of a level below, such as at the "
                    "edge of a roof, there is a wall between them. 0: nowhere."),
                tone("lowerStairs", lower, "Stairs", "stairs", "Stairs of the levels below."),
                tone("lowerSecond", lower, "Tall grass, roads and fields", "indoor",
                    "Tall grass, roads and fields of the levels below."),
                tone("lowerSolids", lower, "Walls and closed-off areas", "solid",
                    "Walls and closed-off areas of the levels below."),

                choice("upperLevels", upper, "Shown", "next",
                    {{"next", "The next one"}, {"all", "All"}, {"none", "None"}},
                    "Which of the levels above show where a level, and those below it, have nothing."),
                number("upperRise", upper, "Outdoor floor shown up to (m)", "4", 0.0, 1000.0, 1.0,
                    "Outdoor floor of the levels above is shown as such up to this height above the level's floor. "
                    "Higher up it looks like the rest."),
                tone("upperOutdoor", upper, "Outdoor floor", "ground",
                    "Outdoor floor of the levels above up to that height."),
                tone("upperOther", upper, "The rest", "solid", "What else is on the levels above."),
                otherTone("upperHigh", upper, "Outdoor floor higher up",
                    "Outdoor floor of the levels above that is higher up than that. The same: like the rest."),
                otherTone("upperRooms", upper, "Rooms", "Rooms of the levels above. The same: like the rest."),

                tone("landGround", land, "Ground", "ground", "Land around the level at about its height."),
                tone("landRaised", land, "Raised land and buildings", "solid", "Land well above the level."),
                choice("landNatural", land, "Rocks", "auto", tonesWith({automatic()}, {hidden()}),
                    "Rocks and cliffs (or natural ground, see Details) around the level. Automatic: like rock in "
                    "scenes "
                    "without a background map space, else like other land."),
                tone("landDeep", land, "Deep land", "hidden", "Land well below the level."),
                tone("landWater", land, "Water", "hidden", "Water around the level."),
                choice("landWithoutGeometry", land, "Without geometry", "auto", tonesWith({automatic()}),
                    "What is where the scene has no geometry. Automatic: like the edge of the geometry."),
                number("landRaisedHeight", land, "Raised from (m)", "2.5", 0.0, 1000.0, 0.5,
                    "How far above the nearest floor land is raised."),
                number("landDepth", land, "Deep from (m)", "3", 0.0, 1000.0, 0.5,
                    "How far below the nearest floor land is deep."),
                number("shoreWidth", land, "Shore width (m)", "0", 0.0, 100.0, 1.0,
                    "The width of a band around the land, such as a river bank. 0: none."),
                tone("shoreTone", land, "Shore", "dark", "That band."),
                choice("mountains", land, "Distant mountains", "off", {{"off", "Not shown"}, {"on", "Shown"}},
                    "Whether mountains in the distance are land."),
                number("landMargin", land, "Margin (m)", "150", 0.0, 2000.0, 10.0,
                    "How far the canvas reaches past the levels in scenes without a background map space."),
            };
        }

        std::optional<double> parseNumber(const std::string_view text) {
            const std::string copy(text);
            char* end = nullptr;
            const double number = std::strtod(copy.c_str(), &end);
            if (copy.empty() || *end != '\0' || !std::isfinite(number)) {
                return std::nullopt;
            }
            return number;
        }

        bool isSame(const Option& option, const std::string_view left, const std::string_view right) {
            if (option.kind == Kind::Color) {
                return lowerCase(std::string(left)) == lowerCase(std::string(right));
            }
            return option.kind == Kind::Number ? parseNumber(left) == parseNumber(right) : left == right;
        }

        std::string jsonString(const std::string_view text) {
            std::string result = "\"";
            for (const char c : text) {
                if (c == '"' || c == '\\') {
                    result += '\\';
                }
                // Materials' names have no control characters.
                if (static_cast<unsigned char>(c) >= 0x20) {
                    result += c;
                }
            }
            return result + '"';
        }
    } // namespace

    const std::vector<Option>& options() {
        static const std::vector<Option> all = makeOptions();
        return all;
    }

    const Option* findOption(const std::string_view key) {
        const auto found = std::ranges::find(options(), key, &Option::key);
        return found == options().end() ? nullptr : &*found;
    }

    const std::vector<std::string>& tones() {
        static const std::vector<std::string> names = [] {
            std::vector<std::string> result;
            for (const Tone& tone : toneList()) {
                result.push_back(tone.name);
            }
            return result;
        }();
        return names;
    }

    std::string colorKey(const std::string_view tone) {
        return std::string(tone) + "Color";
    }

    bool choosesTone(const Option& option) {
        return option.kind == Kind::Choice &&
            std::ranges::find(option.choices, "ground", &Choice::first) != option.choices.end();
    }

    bool isValidValue(const Option& option, const std::string_view value) {
        if (option.kind == Kind::Choice) {
            return std::ranges::find(option.choices, value, &Choice::first) != option.choices.end();
        }
        if (option.kind == Kind::Number) {
            const std::optional<double> number = parseNumber(value);
            return number && *number >= option.minimum && *number <= option.maximum;
        }
        if (option.kind == Kind::Color) {
            return isColor(value);
        }
        return true;
    }

    std::string value(const Style& style, const std::string_view key) {
        if (const auto found = style.find(std::string(key)); found != style.end()) {
            return found->second;
        }
        const Option* option = findOption(key);
        return option == nullptr ? std::string() : option->defaultValue;
    }

    double numberValue(const Style& style, const std::string_view key) {
        return parseNumber(value(style, key)).value_or(0.0);
    }

    std::string toneColor(const Style& style, const std::string_view tone) {
        return std::ranges::find(tones(), tone) == tones().end() ? std::string() : value(style, colorKey(tone));
    }

    std::map<std::string, std::string, std::less<>> palette(const Style& style) {
        std::map<std::string, std::string, std::less<>> result;
        for (const std::string& tone : tones()) {
            result[tone] = toneColor(style, tone);
        }
        return result;
    }

    bool setValue(Style& style, const std::string_view key, const std::string_view newValue) {
        const Option* option = findOption(key);
        if (option == nullptr || !isValidValue(*option, newValue)) {
            return false;
        }
        if (isSame(*option, newValue, option->defaultValue)) {
            style.erase(option->key);
        } else {
            style[option->key] = option->kind == Kind::Color ? lowerCase(std::string(newValue)) : std::string(newValue);
        }
        return true;
    }

    std::string toJson(const Style& style) {
        std::string json = "{";
        for (const Option& option : options()) {
            if (option.kind == Kind::Color) {
                continue;
            }
            if (const auto found = style.find(option.key); found != style.end()) {
                json += json.size() > 1 ? ", " : "";
                json += jsonString(option.key) + ": " +
                    (option.kind == Kind::Number ? found->second : jsonString(found->second));
            }
        }
        return json + "}";
    }

    std::vector<Preset> readPresets(const std::filesystem::path& path) {
        simdjson::dom::parser parser;
        simdjson::dom::element root;
        simdjson::padded_string text;
        if (simdjson::padded_string::load(path.string()).get(text) != simdjson::SUCCESS ||
            parser.parse(text).get(root) != simdjson::SUCCESS) {
            throw std::runtime_error("Could not read the official maps' styles: " + path.string());
        }
        simdjson::dom::array entries;
        if (root.get(entries) != simdjson::SUCCESS) {
            throw std::runtime_error("The official maps' styles are not a list: " + path.string());
        }
        std::vector<Preset> presets;
        for (const simdjson::dom::element entry : entries) {
            std::string_view name;
            std::string_view scene;
            simdjson::dom::object style;
            if (entry["name"].get(name) != simdjson::SUCCESS || entry["scene"].get(scene) != simdjson::SUCCESS ||
                entry["style"].get(style) != simdjson::SUCCESS) {
                throw std::runtime_error("A style of an official map lacks its name, scene or style: " + path.string());
            }
            Preset preset{std::string(name), std::string(scene), {}};
            for (const auto& [key, element] : style) {
                std::string_view textValue;
                setValue(preset.style, key,
                    element.get(textValue) == simdjson::SUCCESS ? std::string(textValue) : simdjson::minify(element));
            }
            presets.push_back(std::move(preset));
        }
        return presets;
    }

    const Preset* findPreset(const std::vector<Preset>& presets, const std::string_view scene) {
        const auto found = std::ranges::find_if(presets,
            [scene](const Preset& preset) { return !preset.scene.empty() && scene.starts_with(preset.scene); });
        return found == presets.end() ? nullptr : &*found;
    }
} // namespace GfxMapStyle
