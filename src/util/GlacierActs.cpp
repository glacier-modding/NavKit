#include "../../include/NavKit/util/GlacierActs.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <optional>

#include "../../include/NavKit/util/GlacierBrick.h"

namespace {
    using GlacierActs::Person;
    using GlacierActs::Routine;
    using GlacierActs::Stop;

    constexpr float FOR_EVER = -1.0f;
    /// How long someone does what the mission would have them do until something happens, when they do it in turns.
    constexpr float TURN_SECONDS = 30.0f;

    std::string lower(std::string text) {
        std::ranges::transform(
            text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    bool contains(const std::string& text, const char* part) {
        return text.find(part) != std::string::npos;
    }

    std::string act(const std::string& file, const std::string& name) {
        return "[assembly:/_pro/design/actor/acts/" + file + ".template?/act_" + name + ".entitytemplate]";
    }

    /// HITMAN 3's own act for one that Hitman: Absolution names @p name, for those with something in the hand.
    std::string actWithProp(const std::string& name, const bool isWoman) {
        const bool sits = contains(name, "sit_");
        if (contains(name, "smoke")) {
            return isWoman ? act("fr", sits ? "fr_sit_smoke" : "fr_stand_smoke")
                           : act("mr", sits ? "mr_sit_smoke" : "mr_stand_smoke");
        }
        if (contains(name, "phone_text")) {
            return isWoman && !sits ? act("fh", "fh_stand_phone_text")
                                    : act("mr", sits ? "mr_sit_phone_text" : "mr_stand_phone_text");
        }
        if (contains(name, "phone_talk")) {
            // Not mr_stand_phone_on_spot: scenes with it crash HITMAN 3 while they load.
            return isWoman ? act("fh", "fh_stand_phone_talk") : act("mr", "mr_stand_phone_armscrossed");
        }
        return {};
    }

    std::string standingAct(const Person& person) {
        return person.isGuard ? act("mr_guard", "mr_guard_stand_armsside")
            : person.isWoman  ? act("fr", "fr_stand_neutral")
                              : act("mr", "mr_stand_neutral");
    }

    float distance(const Json::Vec3& a, const Json::Vec3& b) {
        return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
    }

    /// Whether someone only does @p behavior when something out of the ordinary happens.
    bool isReaction(const Json::Behavior& behavior) {
        const auto isOne = [](const std::string& name) {
            const std::string text = lower(name);
            return std::ranges::any_of(std::array{"alarm", "flee", "hitman", "poison", "react", "panic", "investigate"},
                [&text](const char* word) { return contains(text, word); });
        };
        return isOne(behavior.name) || std::ranges::any_of(behavior.conditions, isOne);
    }

    /// The clip that @p person repeats for ever in one of @p sequences, such as stirring a wok.
    std::optional<std::string> repeatedClip(const std::string& person, const std::vector<Json::Sequence>& sequences) {
        for (const Json::Sequence& sequence : sequences) {
            if (sequence.loopCount != -1) {
                continue;
            }
            for (const Json::Sequence::Part& part : sequence.actors) {
                if (lower(part.actor) == person && !part.clips.empty()) {
                    return std::ranges::max_element(part.clips, {}, &Json::Sequence::Clip::duration)->animation;
                }
            }
        }
        return std::nullopt;
    }

    Stop stopAt(
        const Json::Behavior::Waypoint& waypoint, const Person& person, const std::vector<Json::Sequence>& sequences) {
        Stop stop{waypoint.name, waypoint.transform, waypoint.delay, waypoint.alignRotation, {}, {}, false};
        stop.templatePath = actWithProp(lower(waypoint.name), person.isWoman);
        if (!stop.templatePath.empty()) {
            return stop;
        }
        if (!waypoint.networks.empty()) {
            stop.source = waypoint.networks.front();
        } else if (const std::optional<std::string> clip = repeatedClip(lower(person.id), sequences);
            clip && waypoint.delay < 0.0f) {
            stop.source = *clip;
            stop.isClip = true;
        } else {
            stop.templatePath = standingAct(person);
        }
        return stop;
    }
} // namespace

namespace GlacierActs {
    std::vector<Routine> routinesOf(const std::vector<Person>& people, const std::vector<Json::Behavior>& behaviors,
        const std::vector<Json::Sequence>& sequences) {
        std::vector<Routine> routines;
        for (const Person& person : people) {
            std::vector<const Json::Behavior*> own;
            for (const Json::Behavior& behavior : behaviors) {
                if (lower(behavior.actor) == lower(person.id) && !behavior.waypoints.empty() && !isReaction(behavior)) {
                    own.push_back(&behavior);
                }
            }
            if (own.empty()) {
                continue;
            }
            std::ranges::stable_sort(own, {}, [](const Json::Behavior* behavior) { return behavior->name; });
            std::ranges::stable_partition(own, &Json::Behavior::isInitial);

            // Of what they always do, they do the one that is where they are.
            Routine routine{person.id, own.front()->name, {}};
            std::vector<const Json::Behavior*> always;
            std::ranges::copy_if(own, std::back_inserter(always),
                [](const Json::Behavior* behavior) { return behavior->conditions.empty(); });
            const bool takesTurns = always.empty() && own.size() > 1;
            if (!always.empty()) {
                const Json::Behavior* nearest = *std::ranges::min_element(always, {}, [&](const Json::Behavior* one) {
                    return distance(one->waypoints.front().transform.t, person.position);
                });
                routine.name = nearest->name;
                own = {nearest};
            }
            for (const Json::Behavior* behavior : own) {
                for (const Json::Behavior::Waypoint& waypoint : behavior->waypoints) {
                    Stop stop = stopAt(waypoint, person, sequences);
                    if (takesTurns) {
                        stop.seconds = stop.seconds <= 0.0f ? TURN_SECONDS : stop.seconds;
                    } else if (stop.seconds >= 0.0f) {
                        stop.seconds = std::max(stop.seconds, 1.0f);
                    }
                    // Two behaviors can have the same stop.
                    if (!routine.stops.empty() && routine.stops.back().source == stop.source &&
                        routine.stops.back().templatePath == stop.templatePath &&
                        distance(routine.stops.back().transform.t, stop.transform.t) < 0.1f) {
                        continue;
                    }
                    routine.stops.push_back(std::move(stop));
                    if (routine.stops.back().seconds < 0.0f) {
                        break;
                    }
                }
            }
            if (routine.stops.size() == 1) {
                routine.stops.front().seconds = FOR_EVER;
            }
            routines.push_back(std::move(routine));
        }
        return routines;
    }

    Paths pathsOf(const std::string& source) {
        const auto path = [&source](const std::string& file, const std::string& extension, const std::string& type) {
            return GlacierBrick::convertedPath(GlacierBrick::GAME_HMA, "acts", lower(source) + file, extension, type);
        };
        const std::string act = path("", "template?/act.entitytemplate", "pc_entitytype");
        return {act.substr(0, act.rfind('.')), path("", "aln", "pc_rtn"), path("_enter", "mjba", "pc_mjba"),
            path("_loop", "mjba", "pc_mjba"), path("_exit", "mjba", "pc_mjba")};
    }

    std::vector<std::pair<std::string, std::string>> networkReferences(const Paths& paths) {
        return {{paths.exit, "1F"}, {paths.enter, "1F"}, {paths.loop, "1F"}, {PEOPLES_RIG, "1F"}};
    }
} // namespace GlacierActs
