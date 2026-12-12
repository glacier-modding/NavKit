#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The choices that the artists of the official maps made differently from map to map, such as which tone the levels
// below have or whether roads stand out. GfxMap.py draws the map with them; its GFX_STYLE has the same options. The
// colours of the tones are NavKit's own: GfxMap.py draws in tones, and NavKit colours them (see GfxMapSvg).
namespace GfxMapStyle {
    enum class Kind { Choice, Number, Text, Color };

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

    // The tones that maps are drawn in, as GfxMap.py's GFX_TONES names them, in the order of the settings dialog.
    const std::vector<std::string>& tones();

    // The key of the option with a tone's colour ("groundColor" for "ground").
    std::string colorKey(std::string_view tone);

    // Whether the option chooses a tone, so that its value may have a colour.
    bool choosesTone(const Option& option);

    // Values by option key. Options that are left out have their defaults.
    using Style = std::map<std::string, std::string>;

    // Whether the option accepts the value.
    bool isValidValue(const Option& option, std::string_view value);

    // The style's value of an option, or the option's default.
    std::string value(const Style& style, std::string_view key);

    double numberValue(const Style& style, std::string_view key);

    // The colour (#rrggbb) of a tone in the style, or an empty string for what is no tone ("auto", "hidden").
    std::string toneColor(const Style& style, std::string_view tone);

    // The colour of every tone in the style, by tone.
    std::map<std::string, std::string, std::less<>> palette(const Style& style);

    // Sets an option, or removes it from the style when the value is its default. Unknown options and values the
    // option does not accept are left out; returns whether the value was accepted.
    bool setValue(Style& style, std::string_view key, std::string_view newValue);

    // The style file GfxMap.py reads: a JSON object of the options that differ from their defaults, without the
    // colours, which GfxMap.py does not use.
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
