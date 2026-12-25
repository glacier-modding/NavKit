#pragma once

#include <string>
#include <utility>
#include <vector>

#include "../model/Json.h"

/// What the people of Hitman: Absolution's scenes do, for HITMAN 3: routines of acts, each of which is an animation
/// that someone does at a place. HITMAN 3 has them as dramas.
namespace GlacierActs {
    /// Someone of the scene.
    struct Person {
        std::string id;
        Json::Vec3 position{};
        bool isGuard = false;
        bool isWoman = false;
    };

    /// An act at a place.
    struct Stop {
        std::string name;
        Json::Transform transform{};
        /// How long they stay there, or -1 for ever.
        float seconds = -1.0f;
        bool alignRotation = true;
        /// The act: the IOI path of a template of HITMAN 3's, without its extension, when that has what the act is
        /// about, such as a cigarette or a phone. Otherwise empty, and it is made of source.
        std::string templatePath;
        /// The runtime resource ID of Hitman: Absolution's network of the act (MRTN), or of its only clip (MJBA).
        std::string source;
        bool isClip = false;
    };

    /// What someone does, one stop after the other and over again.
    struct Routine {
        std::string person;
        std::string name;
        std::vector<Stop> stops;
    };

    /// The routine of each of @p people that has any. Whoever does different things as the mission goes on, such as a
    /// target, does them in turns, but for reactions to something, such as an alarm.
    [[nodiscard]] std::vector<Routine> routinesOf(const std::vector<Person>& people,
        const std::vector<Json::Behavior>& behaviors, const std::vector<Json::Sequence>& sequences);

    /// What NavKit makes of an act of Hitman: Absolution's, as IOI paths: its template without its extension, its
    /// network, and the clips it starts with, repeats and ends with.
    struct Paths {
        std::string templatePath;
        std::string network;
        std::string enter;
        std::string loop;
        std::string exit;
    };
    [[nodiscard]] Paths pathsOf(const std::string& source);

    /// HITMAN 3's network that NavKit makes the acts' with, which starts, repeats and ends a clip, and the bone rig of
    /// people.
    inline constexpr const char* NETWORK = "0032FDE1F1A10170";
    inline constexpr const char* PEOPLES_RIG = "00E71E841B0C2B05";

    /// The references of an act's network, a copy of NETWORK, with their flags.
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> networkReferences(const Paths& paths);
} // namespace GlacierActs
