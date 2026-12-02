#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The choices that the artists of the official maps made differently from map to map, such as which tone the levels
// below have or whether roads stand out. GfxMap.py draws the map with them; its GFX_STYLE has the same options.
namespace GfxMapStyle {
    enum class Kind { Choice, Number, Text };

    // A value and how the settings dialog shows it.
    using Choice = std::pair<std::string, std::string>;

    struct Option {
        std::string key;
        std::string group;
        std::string label;
        std::string help;
        Kind kind;
        std::string defaultValue;
        std::vector<Choice> choices = {}; // of Kind::Choice
        double minimum = 0.0; // of Kind::Number
        double maximum = 0.0;
        double step = 1.0;
    };

    // All options, in the order of the settings dialog, group by group.
    const std::vector<Option>& options();

    // The option with the key, or nullptr.
    const Option* findOption(std::string_view key);

    // Values by option key. Options that are left out have their defaults.
    using Style = std::map<std::string, std::string>;

    // Whether the option accepts the value.
    bool isValidValue(const Option& option, std::string_view value);

    // The style's value of an option, or the option's default.
    std::string value(const Style& style, std::string_view key);

    double numberValue(const Style& style, std::string_view key);

    // Sets an option, or removes it from the style when the value is its default. Unknown options and values the
    // option does not accept are left out; returns whether the value was accepted.
    bool setValue(Style& style, std::string_view key, std::string_view newValue);

    // The style file GfxMap.py reads: a JSON object of the options that differ from their defaults.
    std::string toJson(const Style& style);

    // The style of an official map.
    struct Preset {
        std::string name;
        std::string scene; // the mission's scene, or what it starts with
        Style style;
    };

    // Reads gfx_map_styles.json. Throws std::runtime_error when it is not valid; options and values that are unknown
    // are left out.
    std::vector<Preset> readPresets(const std::filesystem::path& path);

    // The preset of a scene, or nullptr.
    const Preset* findPreset(const std::vector<Preset>& presets, std::string_view scene);
} // namespace GfxMapStyle
