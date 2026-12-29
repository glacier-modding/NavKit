#include "../../include/NavKit/util/GlacierBrick.h"

#include "../../include/NavKit/util/GlacierLighting.h"
#include "../../include/NavKit/util/OutfitBricks.h"
#include "../../include/NavKit/util/ScatterData.h"
#include "../../include/QuickDigest/quickdigest5.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <numbers>
#include <ranges>
#include <set>
#include <sstream>
#include <utility>

#include <glm/gtc/quaternion.hpp>

namespace {
    constexpr const char* ROOT_ID = "fffffffffffffffe";

    // The folders of the empty scenario brick of the Custom Scenes templates, under its root, the scene's spatial
    // entity. Each is a ZEntity with no properties.
    struct Folder {
        const char* id;
        const char* parent;
        const char* name;
    };

    constexpr Folder FOLDERS[] = {
        {"abcd6b299c3d3e26", "fffffffffffffffe", "Scenario_Empty"},
        {"abcd249e5a2a9fca", "abcd6b299c3d3e26", "AI"},
        {"abcd205a46d3bb61", "abcd249e5a2a9fca", "AI Areas and vision blockers"},
        {"abcdf6bc0632156d", "abcd249e5a2a9fca", "AI Reasoning Grid"},
        {"abcd79e0852e4364", "abcd249e5a2a9fca", "Disguise Rules"},
        {"abcd5141c63616dc", "abcd249e5a2a9fca", "Evacuation"},
        {"abcdf4ae94f92b86", "abcd249e5a2a9fca", "GeoTags"},
        {"abcdaaad94a35e02", "abcd249e5a2a9fca", "Hunt Acts"},
        {"abcdf5867d97e9dc", "abcd249e5a2a9fca", "Lockdown and VIP setup"},
        {"abcde188fadc40de", "abcd249e5a2a9fca", "Morgues"},
        {"abcdeaf23812acfd", "abcd249e5a2a9fca", "Pathfinding"},
        {"abcda142f2bbcd41", "abcd249e5a2a9fca", "Private areas"},
        {"abcd26609fbf264f", "abcd249e5a2a9fca", "Professions"},
        {"abcdd4af1eda918f", "abcd249e5a2a9fca", "Sound Connectors"},
        {"abcd89d97e31389c", "abcd249e5a2a9fca", "Zone Setup"},
        {"abcd25420c514120", "abcd249e5a2a9fca", "Mirror Markup"},
        {"abcd1e1d830c091c", "abcd6b299c3d3e26", "CutScenes"},
        {"abcd85cba5ab5afa", "abcd6b299c3d3e26", "Envionment"},
        {"abcd0cb38b2b24fe", "abcd85cba5ab5afa", "Gates"},
        {"abcd7c6476d2f872", "abcd85cba5ab5afa", "Material_Overrides"},
        {"abcd0b045d13d43f", "abcd85cba5ab5afa", "000_Outside"},
        {"abcd2f7d17f552be", "abcd85cba5ab5afa", "XXX_Room_Folder_Structure"},
        {"abcd760ed023cb07", "abcd2f7d17f552be", "Gameplay"},
        {"abcdf149c65432b4", "abcd2f7d17f552be", "Lights"},
        {"abcd182c8eab679f", "abcdf149c65432b4", "DarkLights"},
        {"abcd655cfc023829", "abcd2f7d17f552be", "Geometry"},
        {"abcdd4bc4082f9c3", "abcd655cfc023829", "Props"},
        {"abcd092b29bb5c64", "abcd2f7d17f552be", "Partitioning"},
        {"abcd54e3cdf8e044", "abcd2f7d17f552be", "Effects"},
        {"abcd7b0a2f9f5e9c", "abcd2f7d17f552be", "BoxReflections"},
        {"abcde0766c7b4d3d", "abcd2f7d17f552be", "Decals"},
        {"abcd5e509cf0ca65", "abcd6b299c3d3e26", "Gameplay"},
        {"abcdfa9777639270", "abcd5e509cf0ca65", "Agency Pickups"},
        {"abcd65e98e3b976e", "abcd5e509cf0ca65", "Agility"},
        {"abcd4deb0bf8d6d9", "abcd65e98e3b976e", "Covers"},
        {"abcd129e45675c1f", "abcd65e98e3b976e", "Ledges"},
        {"abcd4080d61f89d0", "abcd65e98e3b976e", "Agility"},
        {"abcdfcc8ee443882", "abcd65e98e3b976e", "DrainPipe"},
        {"abcdbd6d9c83fa73", "abcd5e509cf0ca65", "Challenges"},
        {"abcd414fbd3584fc", "abcd5e509cf0ca65", "Collision"},
        {"abcd56b67c5c3bc1", "abcd5e509cf0ca65", "Exit locations"},
        {"abcdc5ec6784516a", "abcd5e509cf0ca65", "Global logic"},
        {"abcd2834d407e232", "abcd5e509cf0ca65", "Hero"},
        {"abcd9d6617b50d0d", "abcd5e509cf0ca65", "Hero Camera"},
        {"abcd686a3e439de0", "abcd5e509cf0ca65", "Hero Disguised"},
        {"abcd7948a2a6c134", "abcd5e509cf0ca65", "Items"},
        {"abcd57f89ec23a2d", "abcd7948a2a6c134", "Clothbundles"},
        {"abcd854a05640fc5", "abcd7948a2a6c134", "Keys and Keycards"},
        {"abcdac8a79b07d2f", "abcd7948a2a6c134", "Misc"},
        {"abcdf5d9116033c4", "abcd7948a2a6c134", "Poison"},
        {"abcd42248eaef195", "abcd7948a2a6c134", "Quest Items"},
        {"abcd39183d0ff63d", "abcd7948a2a6c134", "Tools and Melee"},
        {"abcd6dd82b9e30af", "abcd7948a2a6c134", "Weapons"},
        {"abcdf9073db65575", "abcd7948a2a6c134", "Poisonables"},
        {"abcde759213203da", "abcd7948a2a6c134", "Thrown distractions"},
        {"abcd184cf8691cb6", "abcd5e509cf0ca65", "Keywords"},
        {"abcd3bc7786621da", "abcd5e509cf0ca65", "LeavingMissionArea"},
        {"abcd02f53140fce7", "abcd5e509cf0ca65", "Level Volumes"},
        {"abcd0d34d63700b7", "abcd5e509cf0ca65", "Mirror Markup"},
        {"abcded851005d684", "abcd5e509cf0ca65", "PIPs"},
        {"abcd4b7b3e7bd675", "abcd5e509cf0ca65", "Setpieces"},
        {"abcd7f3d8a81df6a", "abcd5e509cf0ca65", "Starting locations"},
        {"abcd6dc171b23fef", "abcd5e509cf0ca65", "Stashpoints"},
        {"abcdb8a050d68c57", "abcd6b299c3d3e26", "Maps"},
        {"abcde92f2c09c134", "abcd6b299c3d3e26", "NPCs"},
        {"abcd0bb39b5d1024", "abcd6b299c3d3e26", "PerformanceProfiling"},
        {"abcd18ecb43f18d5", "abcd6b299c3d3e26", "Physics"},
        {"abcd14d85b184763", "abcd6b299c3d3e26", "Sounds"},
        {"abcd2b48ed6692f2", "abcd14d85b184763", "Ambience_Occlusion"},
        {"abcd2a1ad9623bad", "abcd14d85b184763", "Global_Sound_parameters"},
        {"abcda20615ed1d7c", "abcd14d85b184763", "Music"},
        {"abcd9e495f49a0c6", "abcd14d85b184763", "SFX"},
        {"abcd042dd592c367", "abcd6b299c3d3e26", "Lighting"},
        {"abcd2d47070e1543", "abcd042dd592c367", "GlobalMaterials"},
        {"abcdd383f8fadfab", "abcd042dd592c367", "Postfilters"},
    };

    // The template folders that the scene's entities go in.
    constexpr const char* AI_FOLDER = "abcd249e5a2a9fca";
    constexpr const char* AI_AREAS_FOLDER = "abcd205a46d3bb61";
    constexpr const char* REASONING_GRID_FOLDER = "abcdf6bc0632156d";
    constexpr const char* PATHFINDING_FOLDER = "abcdeaf23812acfd";
    constexpr const char* ENVIRONMENT_FOLDER = "abcd85cba5ab5afa";
    constexpr const char* GATES_FOLDER = "abcd0cb38b2b24fe";
    constexpr const char* OUTSIDE_FOLDER = "abcd0b045d13d43f";
    constexpr const char* LEVEL_VOLUMES_FOLDER = "abcd02f53140fce7";
    constexpr const char* NPCS_FOLDER = "abcde92f2c09c134";
    constexpr const char* EXITS_FOLDER = "abcd56b67c5c3bc1";
    constexpr const char* SETPIECES_FOLDER = "abcd4b7b3e7bd675";
    constexpr const char* MAPS_FOLDER = "abcdb8a050d68c57";
    constexpr const char* HERO_FOLDER = "abcd2834d407e232";
    constexpr const char* STARTING_LOCATIONS_FOLDER = "abcd7f3d8a81df6a";
    constexpr const char* PHYSICS_FOLDER = "abcd18ecb43f18d5";
    constexpr const char* LIGHTING_FOLDER = "abcd042dd592c367";
    constexpr const char* POSTFILTERS_FOLDER = "abcdd383f8fadfab";

    // The game's lamps have powers around 1 to 20, for an exposure that adapts to each room. The brick's is fixed, for
    // its sun of 500.
    constexpr float SCENE_LIGHT_SCALE = 30.0f;
    // First Light's lamps fade with the square of the distance, so one that lights from far away, such as a floodlight,
    // has a lot of power. HITMAN 3's are almost as bright far away as up close, so a lamp with a longer range than this
    // gets less power, by the square of its range.
    constexpr float FULL_POWER_RANGE = 10.0f; // metres

    float lampPower(const float power, const float range) {
        const float fade = std::min(1.0f, FULL_POWER_RANGE / range);
        return power * SCENE_LIGHT_SCALE * fade * fade;
    }

    // HITMAN 3 draws this many lights at once, and leaves out any others in view, the sky's among them. A scene that is
    // one room has all of its lights in view at its ends, so when it has more, each one fades out farther away the
    // more it lights.
    constexpr size_t MOST_LIGHTS = 500;

    float lightFadeDistance(const float reach) {
        return std::clamp(reach * 10.0f, 15.0f, 60.0f); // metres
    }

    constexpr float ROOM_GROUND_MARGIN = 64.0f; // metres

    // The bricks that every HITMAN 3 scene loads, as the Custom Scenes maps load them: the game modes, pause menu,
    // HUD and the rest of the game's essentials, its global data, and the menu resources of the HUD. Without them a
    // scene stays on a black screen that not even Escape leaves.
    constexpr const char* GLOBAL_DATA_BRICK = "[assembly:/_pro/scenes/bricks/globaldata.brick].pc_entitytype";
    constexpr const char* HM3_ESSENTIAL_BRICKS[] = {
        "[assembly:/_pro/scenes/bricks/gameessentialsbase.brick].pc_entitytype",
        GLOBAL_DATA_BRICK,
        "[assembly:/_pro/scenes/bricks/ui_hitman_s2.brick].pc_entitytype",
        "[assembly:/_pro/scenes/bricks/ui_hitman_s3.brick].pc_entitytype",
    };

    // What HITMAN 3's outfits are made of.
    constexpr const char* OUTFIT_TEMPLATE_MAN =
        "[assembly:/_pro/characters/templates/_sourcefiles/outfit.template?/outfit_base_m.entitytemplate]";
    constexpr const char* OUTFIT_TEMPLATE_WOMAN =
        "[assembly:/_pro/characters/templates/_sourcefiles/outfit.template?/outfit_base_f.entitytemplate]";
    constexpr const char* CHARSET_TEMPLATE =
        "[assembly:/_pro/characters/templates/_sourcefiles/outfit.template?/charset_base.entitytemplate]";
    constexpr const char* PROFESSION_KEYWORD =
        "[assembly:/_pro/design/gamecore/keywords/keywordgenericprofessionclasses"
        ".template?/keyword_prof_class_default.entitytemplate]";
    // What makes a guard of one who wears an outfit, as the game's own guards' outfits have it, with a weapon. HITMAN 3
    // crashes when a guard without it goes to arrest 47.
    constexpr const char* GUARD_PROFESSION_KEYWORD =
        "[assembly:/_pro/design/gamecore/keywords/keywordgenericprofessionclasses"
        ".template?/keyword_prof_class_guard_light.entitytemplate]";
    constexpr const char* GUARD_IDENTIFIER_KEYWORD =
        "[assembly:/_pro/design/actor/actoridentifierkeywords.template?/keyword_actoridentifier_guard.entitytemplate]";
    // The Hackl 9S, a pistol of the game's own guards.
    constexpr const char* GUARD_PISTOL = "1e11fbea-cd51-48bf-8316-a050772d6135";
    // Base_CivMale, Base_CivFem and Base_GuardMale in the global data brick, whose settings an outfit has unless it has
    // its own.
    constexpr const char* CIVILIAN_BASE_OUTFIT = "6736fcbbd3e73209";
    constexpr const char* WOMAN_CIVILIAN_BASE_OUTFIT = "f76365f15c816405";
    constexpr const char* GUARD_BASE_OUTFIT = "958ef354a73d986e";
    constexpr const char* FOLEY_KEYWORD = "[assembly:/_pro/design/gamecore/keywords/keywordsound.template?/"
                                          "keyword_foley_outfit_civ_cloth_light.entitytemplate]";

    std::string assemblyTemplate(const std::string& path, const char* extension) {
        return path + "." + extension;
    }

    // The geometry template without collision that a mesh showing a PRIM NavKit converted is made from. Its TEMP is
    // in base (chunk1), its TBLU in super (chunk0).
    constexpr const char* GEOMETRY_TEMPLATE =
        "[assembly:/templates/geometrytemplatenocoll.template?/geomentity01.entitytemplate]";

    // A geometry entity with static collision, whose PRIM and ALOC are its own: in super (chunk0).
    constexpr const char* COLLISION_GEOMETRY = "[assembly:/templates/aspectdummy.aspect](["
                                               "modules:/zgeomentity.class].entitytype,[modules:/"
                                               "zstaticphysicsaspect.class].entitytype,[modules:/"
                                               "zcollisionresourceshapeaspect.class].entitytype)";

    // A geometry entity that moves by itself, such as a door, with its own PRIM and ALOC: in super (chunk0).
    constexpr const char* MOVING_GEOMETRY = "[assembly:/templates/aspectdummy.aspect](["
                                            "modules:/zgeomentity.class].entitytype,[modules:/"
                                            "zdynamicphysicsaspect.class].entitytype,[modules:/"
                                            "zcollisionresourceshapeaspect.class].entitytype)";

    // The game's own containers, with all that 47 needs to use them.
    constexpr const char* CLOSET_TEMPLATE = "[assembly:/_pro/design/setpieces/setpieces_containers.template?/"
                                            "setpiece_container_body_closet_locker_a.entitytemplate]";
    constexpr const char* CRATE_TEMPLATE = "[assembly:/_pro/design/setpieces/setpieces_containers.template?/"
                                           "setpiece_container_body_storagecrate.entitytemplate]";
    constexpr const char* DUMPSTER_TEMPLATE = "[assembly:/_pro/design/setpieces/setpieces_containers.template?/"
                                              "setpiece_container_body_metaldumpster.entitytemplate]";

    // What makes a door of a door's leaves, with the sounds of a metal one.
    constexpr const char* SINGLE_DOOR_TEMPLATE =
        "[assembly:/_pro/design/gamecore/accesshelpers.template?/access_helper_singledoor.entitytemplate]("
        "sounddoorinteraction+[assembly:/templates/sound/sound_doortemplates.template?/"
        "sound_doorinteraction_template_metal_thick.entitytemplate].entitytype)";
    constexpr const char* NORTH_MARKER_TEMPLATE =
        "[assembly:/templates/ui/maptrackercontrols.template?/mapnorthindicatortracker.entitytemplate]";
    constexpr const char* DOUBLE_DOOR_TEMPLATE =
        "[assembly:/_pro/design/gamecore/accesshelpers.template?/access_helper_doubledoor.entitytemplate]("
        "sounddoorinteraction+[assembly:/templates/sound/sound_doortemplates.template?/"
        "sound_doorinteraction_template_metal_thick.entitytemplate].entitytype)";

    constexpr const char* AGENT47_TEMPLATE =
        "[assembly:/_pro/characters/templates/hero/agent47/agent47.template?/agent47_default.entitytemplate]";
    constexpr const char* HERO_SPAWN_TEMPLATE = "[assembly:/_pro/design/levelflow.template?/herospawn.entitytemplate]";
    constexpr const char* EXIT_TEMPLATE = "[assembly:/_pro/design/levelflow.template?/exit_pushbutton.entitytemplate]";
    constexpr const char* MENU_MAP_TEMPLATE = "[assembly:/templates/ui/mapmarkup.template?/menumap.entitytemplate]";
    constexpr const char* NPC_TEMPLATE = "[assembly:/templates/gameplay/ai2/actors.template?/npcactor.entitytemplate]";
    constexpr const char* DRAMA_SITUATION_TEMPLATE =
        "[assembly:/_pro/design/actor/spsystem.template?/dramasituation.entitytemplate]";
    constexpr const char* DRAMA_ROLE_TEMPLATE = "[assembly:/_pro/design/actor/spsystem.template?/role.entitytemplate]";
    constexpr const char* DRAMA_SCREENPLAY_TEMPLATE =
        "[assembly:/_pro/design/actor/spsystem.template?/screenplay.entitytemplate]";
    constexpr const char* ACT_BEHAVIOR_TEMPLATE =
        "[assembly:/_pro/design/actor/spsystem.template?/actbehavior.entitytemplate]";
    constexpr const char* ACT_NETWORK_TEMPLATE =
        "[assembly:/templates/markup/actorambience.template?/childnetworkact.entitytemplate]";
    constexpr const char* PHYSICS_WORLD_TEMPLATE =
        "[assembly:/_pro/effects/templates/logic/fx_logic_physicsworld.template?/fx_logic_physicsworld.entitytemplate]";
    constexpr const char* SKY_TEMPLATE =
        "[assembly:/_pro/environment/templates/backdrop/sky/sky_clear.template?/sky_clear_b.entitytemplate]";
    constexpr const char* SUNSET_SKY_TEMPLATE =
        "[assembly:/_pro/environment/templates/backdrop/sky/sky_sunset.template?/sky_sunset_b.entitytemplate]";
    constexpr const char* NIGHT_SKY_TEMPLATE =
        "[assembly:/_pro/environment/templates/backdrop/sky/sky_night.template?/sky_night_a.entitytemplate]";
    constexpr const char* POSTFILTER_CONTROLLER_TEMPLATE = "[assembly:/_pro/effects/templates/postfilters/"
                                                           "fx_pf_postfiltercontroller.template?/"
                                                           "fx_pf_postfiltercontroller.entitytemplate]";

    // A factory or blueprint of the brick: its IOI path for HITMAN 3, which QuickEntity hashes, and its hash for
    // First Light.
    std::string resourceName(const std::string& ioiPath, const std::string& game) {
        return game == GlacierBrick::GAME_KNT ? GlacierBrick::pathHash(ioiPath, game) : ioiPath;
    }

    std::string moduleFactory(const std::string& className, const std::string& game) {
        return resourceName("[modules:/" + className + ".class].pc_entitytype", game);
    }

    std::string moduleBlueprint(const std::string& className, const std::string& game) {
        return resourceName("[modules:/" + className + ".class].pc_entityblueprint", game);
    }

    constexpr const char* CROWD_TEMPLATE = "[assembly:/_pro/design/gamecore/crowd.template?/crowd.entitytemplate]";
    // The people of Hitman: Absolution's crowds. Its own characters are not converted, so these are the people in
    // everyday clothes of HITMAN's Miami, which are the closest to those of its mostly American missions.
    constexpr const char* CROWD_CHARACTERS =
        "[assembly:/_pro/characters/templates/flamingo/char_flamingo_crowd.template?/char_flamingo_crowd_casual_";
    // Not its f_1 and f_6_c, whose blueprints have no ZCrowdActorEntity, so HITMAN leaves them out of a crowd.
    constexpr const char* CROWD_MEN[] = {
        "m_1_a", "m_3_a", "m_4_a", "m_5_a", "m_7", "m_8_b", "m_9_a", "m_10_a", "m_11_a", "m_12_a"};
    constexpr const char* CROWD_WOMEN[] = {
        "f_2_a", "f_2_b", "f_3_a", "f_4_a", "f_5_a", "f_6_a", "f_7_a", "f_8_a", "f_9_a", "f_12_a"};
    constexpr size_t CROWD_CHARACTER_COUNT = 16;
    constexpr const char* CROWD_GROUP_TEMPLATE =
        "[assembly:/_pro/design/gamecore/crowd.template?/crowdgroup.entitytemplate]";
    constexpr const char* CROWD_RIG = "[assembly:/geometry/characters/_export_rigs/crowdrig~~.xml].pc_rtr";

    /// How a crowd's men or women move.
    struct CrowdAnimations {
        const char* name;
        const char* base;
        const char* activities;
    };
    constexpr CrowdAnimations MEN_ANIMATIONS{"Men",
        "[assembly:/templates/crowd/crowdanimlibraries.template?/animlib_mr_base.entitytemplate]",
        "[assembly:/templates/crowd/crowdanimlibraries_activities.template?/"
        "animationlibrary_mr_activities.entitytemplate]"};
    constexpr CrowdAnimations WOMEN_ANIMATIONS{"Women",
        "[assembly:/templates/crowd/crowdanimlibraries.template?/animlib_fr_base.entitytemplate]",
        "[assembly:/templates/crowd/crowdanimlibraries_activities.template?/"
        "animationlibrary_fr_activities.entitytemplate]"};

    /// How many of CROWD_CHARACTER_COUNT characters are men, for as many of them as there are in @p crowd.
    size_t menInCrowd(const Json::Crowd& crowd) {
        const size_t count = crowd.actorTemplates.size();
        const size_t men =
            static_cast<size_t>(std::ranges::count_if(crowd.actorTemplates, &Json::CrowdActorTemplate::isMale));
        if (count == 0) {
            return CROWD_CHARACTER_COUNT / 2;
        }
        // There are ten of each, so a crowd of only men or women has fewer characters.
        if (men == 0 || men == count) {
            return men == 0 ? 0 : std::size(CROWD_MEN);
        }
        return std::clamp((men * CROWD_CHARACTER_COUNT + count / 2) / count,
            CROWD_CHARACTER_COUNT - std::size(CROWD_WOMEN), std::size(CROWD_MEN));
    }

    constexpr const char* DAMAGE_MULTIPLIERS =
        R"({"m_fHeadDamageMultiplier":3,"m_fFaceDamageMultiplier":3,"m_fArmDamageMultiplier":1,)"
        R"("m_fLArmDamageScalar":0,"m_fRArmDamageScalar":0,"m_fHandDamageMultiplier":0.5,"m_fLHandDamageScalar":0,)"
        R"("m_fRHandDamageScalar":0,"m_fLegDamageMultiplier":0.6,"m_fLLegDamageScalar":0,"m_fRLegDamageScalar":0,)"
        R"("m_fTorsoDamageMultiplier":1,"m_bApplyLeftRightScalars":false})";

    // The ZVoxelSpaceEntity's own factory and blueprint, whose IOI paths are not known.
    constexpr const char* VOXEL_SPACE_FACTORY = "0052E5B3D8FA929F";
    constexpr const char* VOXEL_SPACE_BLUEPRINT = "000E996BD14C7043";

    std::string lower(std::string value) {
        std::ranges::transform(
            value, value.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }

    bool isEntityId(const std::string& id) {
        return id.size() == 16 && std::ranges::all_of(id, [](const unsigned char c) { return std::isxdigit(c); });
    }

    // The entity ID in brackets at the end of a name such as "Room 1 (00a1b2c3d4e5f607)", as the scene names the
    // entities that others refer to.
    std::string idInName(const std::string& name) {
        const size_t close = name.rfind(')');
        const size_t open = name.rfind('(');
        if (close == std::string::npos || open == std::string::npos || open > close) {
            return {};
        }
        std::string id = lower(name.substr(open + 1, close - open - 1));
        return isEntityId(id) ? id : std::string();
    }

    std::string number(const float value) {
        if (!std::isfinite(value)) {
            return "0";
        }
        // To a hundredth of a millimetre or a hundred-thousandth of a degree, which leaves out the rounding noise of
        // the transforms.
        const double rounded = std::round(static_cast<double>(value) * 1e5) / 1e5;
        std::ostringstream out;
        out << std::setprecision(12) << (rounded == 0.0 ? 0.0 : rounded);
        return out.str();
    }

    std::string vector3(const float x, const float y, const float z) {
        return R"({"x":)" + number(x) + R"(,"y":)" + number(y) + R"(,"z":)" + number(z) + "}";
    }

    std::string vector3(const Json::Vec3& vector) {
        return vector3(vector.x, vector.y, vector.z);
    }

    std::string vector3(const glm::vec3& vector) {
        return vector3(vector.x, vector.y, vector.z);
    }

    std::string quoted(const std::string& value) {
        std::ostringstream out;
        out << '"' << Json::escaped(value) << '"';
        return out.str();
    }

    struct Property {
        std::string name;
        std::string type;
        std::string value;
        bool postInit = false;
    };

    struct BrickEntity {
        std::string id;
        std::string parent;
        std::string name;
        std::string factory;
        std::string blueprint;
        std::vector<Property> properties;
        // Further members of the entity, such as "subsets", written as they are.
        std::string extra;
    };

    struct Placement {
        glm::mat3 rotation{1.0f};
        glm::vec3 position{0.0f};
    };

    Property transformProperty(const Placement& placement, const std::string& name = "m_mTransform") {
        const std::array<float, 3> rotation = GlacierBrick::qnRotation(placement.rotation);
        return {name, "SMatrix43",
            R"({"rotation":)" + vector3(rotation[0], rotation[1], rotation[2]) + R"(,"position":)" +
                vector3(placement.position) + "}"};
    }

    Property referenceProperty(const std::string& name, const std::string& id, const bool postInit = false) {
        return {name, "SEntityTemplateReference", quoted(id), postInit};
    }

    Property referencesProperty(
        const std::string& name, const std::vector<std::string>& ids, const bool postInit = true) {
        std::string value = "[";
        for (size_t index = 0; index < ids.size(); ++index) {
            value += (index == 0 ? "" : ",") + quoted(ids[index]);
        }
        return {name, "TArray<SEntityTemplateReference>", value + "]", postInit};
    }

    Property resourceProperty(const std::string& name, const std::string& resource) {
        return {name, "ZRuntimeResourceID", R"({"id":)" + quoted(resource) + R"(,"type":"normal"})"};
    }

    // Such as a repository ID.
    Property guidProperty(const std::string& name, const std::string& uuid) {
        return {name, "ZGuid", quoted(uuid)};
    }

    Property textProperty(const std::string& name, const std::string& text, const std::string& type = "ZString") {
        return {name, type, quoted(text)};
    }

    Property floatProperty(const std::string& name, const float value) {
        return {name, "float32", number(value)};
    }

    Property boolProperty(const std::string& name, const bool value) {
        return {name, "bool", value ? "true" : "false"};
    }

    Property vectorProperty(const std::string& name, const glm::vec3& value) {
        return {name, "SVector3", vector3(value)};
    }

    Property vectorProperty(const std::string& name, const Json::Vec3& value) {
        return {name, "SVector3", vector3(value)};
    }

    Placement placementOf(const Json::Vec3& position, const Json::Rotation& rotation) {
        return {GlacierBrick::rotationMatrix(rotation), {position.x, position.y, position.z}};
    }

    Placement placementOf(const Json::Transform& transform) {
        return {glm::mat3(glm::vec3(transform.x.x, transform.x.y, transform.x.z),
                    glm::vec3(transform.y.x, transform.y.y, transform.y.z),
                    glm::vec3(transform.z.x, transform.z.y, transform.z.z)),
            {transform.t.x, transform.t.y, transform.t.z}};
    }

    // @p child in the space of @p parent, whose rotation has no scale.
    Placement relativeTo(const Placement& parent, const Placement& child) {
        const glm::mat3 inverse = glm::transpose(parent.rotation);
        return {inverse * child.rotation, inverse * (child.position - parent.position)};
    }

    // A room of the scene as a box, to find what is in it.
    struct RoomBox {
        std::string id; // the brick's ID of the room
        Placement placement;
        glm::vec3 low{0.0f};
        glm::vec3 high{0.0f};
        std::vector<RoomBox> includes; // what adds to the box
        std::vector<RoomBox> excludes; // what cuts from the box and its includes

        [[nodiscard]] bool contains(const glm::vec3& point) const {
            const glm::vec3 local = glm::transpose(placement.rotation) * (point - placement.position);
            const bool inBox = local.x >= low.x && local.y >= low.y && local.z >= low.z && local.x <= high.x &&
                local.y <= high.y && local.z <= high.z;
            const auto containsPoint = [&point](const RoomBox& box) { return box.contains(point); };
            return (inBox || std::ranges::any_of(includes, containsPoint)) &&
                std::ranges::none_of(excludes, containsPoint);
        }

        [[nodiscard]] float volume() const {
            const glm::vec3 size = high - low;
            return size.x * size.y * size.z;
        }

        // Whether the axis-aligned box around it touches the one from @p otherLow to @p otherHigh.
        [[nodiscard]] bool touches(const glm::vec3& otherLow, const glm::vec3& otherHigh) const {
            const auto [worldLow, worldHigh] = worldBox(placement, low, high);
            return worldLow.x <= otherHigh.x && worldLow.y <= otherHigh.y && worldLow.z <= otherHigh.z &&
                worldHigh.x >= otherLow.x && worldHigh.y >= otherLow.y && worldHigh.z >= otherLow.z;
        }

        static std::pair<glm::vec3, glm::vec3> worldBox(
            const Placement& placement, const glm::vec3& low, const glm::vec3& high) {
            glm::vec3 worldLow(std::numeric_limits<float>::max());
            glm::vec3 worldHigh(std::numeric_limits<float>::lowest());
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 point = placement.position +
                    placement.rotation *
                        glm::vec3((corner & 1) != 0 ? low.x : high.x, (corner & 2) != 0 ? low.y : high.y,
                            (corner & 4) != 0 ? low.z : high.z);
                worldLow = glm::min(worldLow, point);
                worldHigh = glm::max(worldHigh, point);
            }
            return {worldLow, worldHigh};
        }
    };

    // The smallest of @p boxes that has @p point in it, or null.
    const RoomBox* roomAt(const std::vector<RoomBox>& boxes, const glm::vec3& point) {
        const RoomBox* smallest = nullptr;
        for (const RoomBox& box : boxes) {
            if (box.contains(point) && (smallest == nullptr || box.volume() < smallest->volume())) {
                smallest = &box;
            }
        }
        return smallest;
    }

    std::string hexColor(const Json::Vec3& color) {
        std::ostringstream text;
        text << '#' << std::hex << std::setfill('0');
        for (const float channel : {color.x, color.y, color.z}) {
            text << std::setw(2) << std::lround(std::clamp(channel, 0.0f, 1.0f) * 255.0f);
        }
        return text.str();
    }

    // Hands out the brick's entity IDs: an entity keeps its ID from the scene when no other has taken it, as the
    // scene's IDs repeat across its bricks, and gets one made from what it is otherwise.
    class Ids {
    public:
        Ids() {
            used.insert(ROOT_ID);
            for (const Folder& folder : FOLDERS) {
                used.insert(folder.id);
            }
        }

        std::string take(const std::string& preferred, const std::string& salt) {
            if (std::string id = lower(preferred); isEntityId(id) && used.insert(id).second) {
                return id;
            }
            for (int attempt = 0;; ++attempt) {
                const std::vector<uint8_t> digest =
                    QuickDigest5::digestString("navkit-brick:" + salt + ":" + std::to_string(attempt));
                std::ostringstream id;
                id << "fe" << std::hex << std::setfill('0');
                for (size_t index = 0; index < 7; ++index) {
                    id << std::setw(2) << static_cast<int>(digest[index]);
                }
                if (used.insert(id.str()).second) {
                    return id.str();
                }
            }
        }

    private:
        std::set<std::string> used;
    };

    void writeEntity(std::ostream& out, const BrickEntity& entity) {
        out << quoted(entity.id) << R"(:{"parent":)" << (entity.parent.empty() ? "null" : quoted(entity.parent))
            << R"(,"name":)" << quoted(entity.name) << R"(,"factory":)" << quoted(entity.factory) << R"(,"blueprint":)"
            << quoted(entity.blueprint);
        if (!entity.properties.empty()) {
            out << R"(,"properties":{)";
            for (size_t index = 0; index < entity.properties.size(); ++index) {
                const Property& property = entity.properties[index];
                out << (index == 0 ? "" : ",") << quoted(property.name) << R"(:{"type":)" << quoted(property.type)
                    << R"(,"value":)" << property.value;
                if (property.postInit) {
                    out << R"(,"postInit":true)";
                }
                out << "}";
            }
            out << "}";
        }
        out << entity.extra << "}";
    }

    // Sets in @p properties, of a post filter of HITMAN 3's, what Hitman: Absolution's @p postfilter has too. Both
    // engines name it the same, but Absolution's strengths are for its own light.
    void addOwnEffects(std::vector<Property>& properties, const Json::RenderSettings& postfilter) {
        enum class Kind { Flag, Number, Vector2, Vector3, Color, Glare };
        constexpr std::array<std::pair<const char*, Kind>, 30> effects{{{"m_bFogEnabled", Kind::Flag},
            {"m_bFogGlobal", Kind::Flag}, {"m_fFogDensity", Kind::Number}, {"m_vFogNearDistances", Kind::Vector2},
            {"m_FogColor", Kind::Color}, {"m_fFogTurbulenceOpacity", Kind::Number},
            {"m_vFogTurbulenceNearScale", Kind::Vector3}, {"m_vFogTurbulenceVelocity", Kind::Vector3},
            {"m_fFogTurbulenceChaos", Kind::Number}, {"m_bHDRGlareEnabled", Kind::Flag},
            {"m_eHDRGlareType", Kind::Glare}, {"m_fHDRStarScale", Kind::Number}, {"m_bHDRLensFlareEnabled", Kind::Flag},
            {"m_fHDRLensFlareAttenuation", Kind::Number}, {"m_HDRLensFlareColorA", Kind::Color},
            {"m_fHDRLensFlareThresholdA", Kind::Number}, {"m_HDRLensFlareColorB", Kind::Color},
            {"m_fHDRLensFlareThresholdB", Kind::Number}, {"m_HDRLensFlareColorC", Kind::Color},
            {"m_fHDRLensFlareThresholdC", Kind::Number}, {"m_HDRLensFlareColorD", Kind::Color},
            {"m_fHDRLensFlareThresholdD", Kind::Number}, {"m_bNoiseEnabled", Kind::Flag},
            {"m_fNoiseIntensity", Kind::Number}, {"m_fNoiseScale", Kind::Number}, {"m_bSSAOEnabled", Kind::Flag},
            {"m_bVignetteEnabled", Kind::Flag}, {"m_fVignetteStrength", Kind::Number}, {"m_VignetteColor", Kind::Color},
            {"m_fVignetteGradientLightSize", Kind::Number}}};
        constexpr std::array<const char*, 11> glareTypes{"eCamera", "eNatural", "eCheapLens", "eFilterCrossScreen",
            "eFilterCrossScreenSpectral", "eFilterSnowCross", "eFilterSnowCrossSpectral", "eFilterSunnyCross",
            "eFilterSunnyCrossSpectral", "eCinecamVerticalSlits", "eCinecamHorizontalSlits"};
        for (const auto& [name, kind] : effects) {
            const std::optional<std::vector<float>> found = postfilter.property(name);
            const size_t count = kind == Kind::Vector2 ? 2 : kind == Kind::Vector3 || kind == Kind::Color ? 3 : 1;
            if (!found || found->size() < count) {
                continue;
            }
            const std::vector<float>& values = *found;
            std::optional<Property> property;
            if (kind == Kind::Flag) {
                property = boolProperty(name, values[0] != 0.0f);
            } else if (kind == Kind::Number) {
                property = floatProperty(name, values[0]);
            } else if (kind == Kind::Vector2) {
                property =
                    Property{name, "SVector2", R"({"x":)" + number(values[0]) + R"(,"y":)" + number(values[1]) + "}"};
            } else if (kind == Kind::Vector3) {
                property = Property{name, "SVector3", vector3(values[0], values[1], values[2])};
            } else if (kind == Kind::Color) {
                property = Property{name, "SColorRGB", quoted(hexColor({values[0], values[1], values[2]}))};
            } else if (const auto type = static_cast<size_t>(values[0]); values[0] >= 0 && type < glareTypes.size()) {
                property = Property{name, "ZRenderPostfilterParametersEntity.EHDRGlareType", quoted(glareTypes[type])};
            }
            if (property) {
                std::erase_if(properties, [&](const Property& one) { return one.name == property->name; });
                properties.push_back(std::move(*property));
            }
        }
        // The glow of the upper part of the screen, which is stronger in HITMAN 3 and in light rather than as shown.
        const std::optional<std::vector<float>> glow = postfilter.property("m_vVignetteGradientLightColor");
        const std::optional<std::vector<float>> strength = postfilter.property("m_fVignetteGradientLightStrength");
        if (glow && glow->size() >= 3 && strength && !strength->empty()) {
            const std::vector<float>& shown = *glow;
            properties.push_back({"m_vVignetteGradientLightColor", "SColorRGB",
                quoted(hexColor({shown[0] * shown[0], shown[1] * shown[1], shown[2] * shown[2]}))});
            properties.push_back(floatProperty("m_fVignetteGradientLightStrength", strength->front() * 0.6f));
        }
    }

    // The .entity.json of @p entities, the first of which is the root, as a brick or template of HITMAN 3's.
    std::string entityJson(const std::string& factory, const std::string& blueprint,
        const std::vector<BrickEntity>& entities, const std::vector<std::string>& externalScenes,
        const std::string& subType) {
        std::ostringstream json;
        json << R"({"factory":")" << GlacierBrick::pathHash(factory, GlacierBrick::GAME_HM3) << R"(","blueprint":")"
             << GlacierBrick::pathHash(blueprint, GlacierBrick::GAME_HM3) << R"(","rootEntity":)"
             << quoted(entities.front().id) << R"(,"subEntities":{)";
        for (size_t index = 0; index < entities.size(); ++index) {
            json << (index == 0 ? "" : ",");
            writeEntity(json, entities[index]);
        }
        json << R"(},"propertyOverrides":[],"overrideDeletes":[],"pinConnectionOverrides":[],)"
             << R"("pinConnectionOverrideDeletes":[],"externalScenes":[)";
        for (size_t index = 0; index < externalScenes.size(); ++index) {
            json << (index == 0 ? "" : ",") << quoted(externalScenes[index]);
        }
        json << R"(],"subType":)" << quoted(subType) << R"(,"quickEntityVersion":3.2,)"
             << R"("extraFactoryReferences":[],"extraBlueprintReferences":[],"comments":[]})";
        return json.str();
    }

    std::string displayName(const std::string& name, const std::string& fallback) {
        return name.empty() ? fallback : name;
    }

    bool isIncludeBox(const Json::PfBox& box) {
        return !box.id.empty() && box.id != Json::PfBoxes::NO_INCLUDE_BOX_FOUND;
    }
} // namespace

namespace GlacierBrick {
    glm::mat3 rotationMatrix(const Json::Rotation& rotation) {
        glm::quat quaternion(rotation.w, rotation.x, rotation.y, rotation.z);
        if (glm::length(quaternion) < 1e-6f) {
            return glm::mat3(1.0f);
        }
        return glm::mat3_cast(glm::normalize(quaternion));
    }

    std::array<float, 3> qnRotation(const glm::mat3& rotation) {
        constexpr double toDegrees = 180.0 / std::numbers::pi;
        const glm::dvec3 xAxis = rotation[0];
        const glm::dvec3 yAxis = rotation[1];
        const glm::dvec3 zAxis = rotation[2];
        const bool gimbalLock = std::abs(xAxis.z) >= 0.9999999;
        const double x = gimbalLock ? std::atan2(zAxis.y, yAxis.y) : std::atan2(-yAxis.z, zAxis.z);
        const double y = std::asin(std::clamp(xAxis.z, -1.0, 1.0));
        const double z = gimbalLock ? 0.0 : std::atan2(-xAxis.y, xAxis.x);
        // To a ten-thousandth of a degree, which leaves out the rounding noise of single precision rotations.
        const auto clean = [](const double radians) {
            const double degrees = std::round(radians * toDegrees * 1e4) / 1e4;
            return static_cast<float>(degrees == 0.0 ? 0.0 : degrees);
        };
        return {clean(x), clean(y), clean(z)};
    }

    std::string fileName(const std::string& name) {
        std::string file;
        for (const unsigned char c : name) {
            if (std::isalnum(c)) {
                file += static_cast<char>(std::tolower(c));
            } else if ((c == '_' || c == '-' || c == ' ' || c == '.') && !file.empty() && file.back() != '_') {
                file += '_';
            }
        }
        while (!file.empty() && file.back() == '_') {
            file.pop_back();
        }
        return file.empty() ? "navkit" : file;
    }

    std::string resourcePath(const std::string& brickName, const std::string& file, const std::string& extension) {
        return "[assembly:/_pro/scenes/navkit/" + fileName(brickName) + "/" + fileName(file) + "." + extension +
            "].pc_" + extension;
    }

    std::string templatePath(const std::string& brickName) {
        return "[assembly:/_pro/scenes/navkit/" + fileName(brickName) + "/" + fileName(brickName) +
            ".brick].pc_entitytype";
    }

    std::string blueprintPath(const std::string& brickName) {
        return "[assembly:/_pro/scenes/navkit/" + fileName(brickName) + "/" + fileName(brickName) +
            ".brick].pc_entityblueprint";
    }

    std::string sceneLoadPath(const std::string& brickName) {
        return "assembly:/_pro/scenes/navkit/" + fileName(brickName) + "/scene_" + fileName(brickName) + ".entity";
    }

    std::string scenePath(const std::string& brickName) {
        return "[" + sceneLoadPath(brickName) + "].pc_entitytemplate";
    }

    std::string sceneBlueprintPath(const std::string& brickName) {
        return "[" + sceneLoadPath(brickName) + "].pc_entityblueprint";
    }

    std::string pathHash(const std::string& ioiPath, const std::string& game) {
        if (game != GAME_KNT) {
            return ScatterData::pathHash(ioiPath);
        }
        std::string path = lower(ioiPath);
        if (const size_t extension = path.rfind("].pc_"); extension != std::string::npos) {
            path.erase(extension + 2, 3);
        }
        return "01" + ScatterData::pathHash(path).substr(2);
    }

    std::string metaJson(
        const std::string& ioiPath, const std::string& resourceType, const size_t size, const std::string& game) {
        std::ostringstream json;
        json << R"({"hash_value":")" << pathHash(ioiPath, game) << R"(","hash_path":")" << ioiPath
             << R"(","hash_offset":0,"hash_size":)" << 0x80000000u + static_cast<uint32_t>(size)
             << R"(,"hash_resource_type":")" << resourceType
             << R"(","hash_reference_table_size":0,"hash_reference_table_dummy":0,"hash_size_final":)" << size
             << R"(,"hash_size_in_memory":)" << size << R"(,"hash_size_in_video_memory":0,"hash_reference_data":[]})";
        return json.str();
    }

    std::string primMetaJson(const std::string& ioiPath, const size_t size, const std::vector<std::string>& materials) {
        std::vector<std::pair<std::string, std::string>> references;
        for (const std::string& material : materials) {
            references.emplace_back(material, "5F");
        }
        return referencingMetaJson(ioiPath, "PRIM", size, 0xFFFFFFFF, references);
    }

    std::string referencingMetaJson(const std::string& ioiPath, const std::string& resourceType, const size_t size,
        const uint32_t videoMemory, const std::vector<std::pair<std::string, std::string>>& references) {
        // The reference table is the count, then a flag byte and a hash for each reference.
        const size_t referenceTableSize = references.empty() ? 0 : 4 + 9 * references.size();
        // How the packages store the file: a size has it compressed, and the highest bit scrambled. HITMAN 3 streams
        // the images of a TEXD straight from the package, so they are neither, and a TEXT, whose images are compressed
        // already, is only scrambled.
        const uint32_t storedSize = resourceType == "TEXD" ? 0
            : resourceType == "TEXT"                       ? 0x80000000u
                                                           : 0x80000000u + static_cast<uint32_t>(size);
        std::ostringstream json;
        json << R"({"hash_value":")" << pathHash(ioiPath, GAME_HM3) << R"(","hash_path":")" << ioiPath
             << R"(","hash_offset":0,"hash_size":)" << storedSize << R"(,"hash_resource_type":")" << resourceType
             << R"(","hash_reference_table_size":)" << referenceTableSize
             << R"(,"hash_reference_table_dummy":0,"hash_size_final":)" << size
             << R"(,"hash_size_in_memory":4294967295,"hash_size_in_video_memory":)" << videoMemory
             << R"(,"hash_reference_data":[)";
        for (size_t index = 0; index < references.size(); ++index) {
            json << (index == 0 ? "" : ",") << R"({"hash":)" << quoted(references[index].first) << R"(,"flag":)"
                 << quoted(references[index].second) << "}";
        }
        json << "]}";
        return json.str();
    }

    std::string convertedPath(const std::string& sourceGame, const std::string& folder, const std::string& file,
        const std::string& extension, const std::string& platformExtension) {
        return "[assembly:/_pro/scenes/navkit/" + lower(sourceGame) + "/" + folder + "/" + lower(file) + "." +
            extension + "]." + platformExtension;
    }

    std::string convertedPrimPath(const std::string& sourceGame, const std::string& primHash) {
        return convertedPath(sourceGame, "prims", primHash, "prim", "pc_prim");
    }

    std::string smfManifestJson(
        const std::string& id, const std::string& name, const std::string& description, const std::string& extraData) {
        return R"({"id":)" + quoted(id) + R"(,"name":)" + quoted(name) + R"(,"description":)" + quoted(description) +
            R"(,"authors":["NavKit"],"version":"1.0.0","frameworkVersion":"3.0.0-rc.30","url":null,)" +
            R"("conditions":{"supportedGames":["h3"]},"data":{"contentFolders":["content"])" + extraData + "}}";
    }

    std::string uuid(const std::string& seed) {
        std::string hex = lower(pathHash(seed + "/a", GAME_HM3).substr(2) + pathHash(seed + "/b", GAME_HM3).substr(2) +
            pathHash(seed + "/c", GAME_HM3).substr(12));
        // Simple Mod Framework's repository and contract schemas only take UUIDs of version 4.
        hex[12] = '4';
        hex[16] = 'a';
        return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" + hex.substr(16, 4) + "-" +
            hex.substr(20, 12);
    }

    std::optional<Json::PfSeedPoint> heroStart(const Scene& scene) {
        if (scene.heroStart) {
            return scene.heroStart;
        }
        return scene.pfSeedPoints.empty() ? std::nullopt : std::optional(scene.pfSeedPoints.front());
    }

    bool isHelperMesh(const std::string& name) {
        const std::string lowerName = lower(name);
        // The shape of an effect, such as fx_box_1m, has a plain material until the game gives it the effect's.
        return lowerName.starts_with("fx_") || isSensorMesh(name) ||
            std::ranges::any_of(std::array{"occluder_", "_gi_only", "invis_col"},
                [&](const char* part) { return lowerName.find(part) != std::string::npos; });
    }

    bool isSensorMesh(const std::string& name) {
        const std::string lowerName = lower(name);
        // One of Absolution's ShotActivateHack boxes notices the shots at a lantern in it.
        return lowerName.starts_with("shotactivatehack") || lowerName.find("impact_detector") != std::string::npos;
    }

    std::vector<Npc> npcsOf(const std::vector<Json::Actor>& actors) {
        std::vector<Npc> npcs;
        for (size_t index = 0; index < actors.size(); ++index) {
            const Json::Actor& actor = actors[index];
            if (actor.actorName == "Agent 47" || actor.outfit.empty()) {
                continue;
            }
            // The entities of a template that the scene has several of share their IDs.
            const std::string seed = "navkit/npc/" + lower(actor.id) + "/" + actor.actorName + "/" +
                vector3(actor.transform.t.x, actor.transform.t.y, actor.transform.t.z);
            npcs.push_back({actor.id, actor.name, actor.actorName, uuid(seed), lower(actor.outfit), actor.charset,
                actor.variation, actor.transform});
        }
        return npcs;
    }

    std::string repositoryEntries(const std::vector<Npc>& npcs, const std::map<std::string, std::string>& images) {
        std::string json;
        for (const Npc& npc : npcs) {
            const auto found = images.find(npc.repositoryId);
            const std::string image = quoted(found == images.end() ? "" : found->second);
            const std::string name = quoted(displayName(npc.actorName, displayName(npc.name, "NPC")));
            json += (json.empty() ? "" : ",") + quoted(npc.repositoryId) + R"(:{"CharacterSetIndex":)" +
                std::to_string(npc.charset) + R"(,"Description":)" + name +
                R"(,"Description_LOC":"actor_description","Image":)" + image + R"(,"Name":)" + name + R"(,"Outfit":)" +
                quoted(npc.outfit) + R"(,"OutfitVariationIndex":)" + std::to_string(npc.variation) + R"(,"Tile":)" +
                image + "}";
        }
        return json;
    }

    std::string outfitPath(const std::string& sourceGame, const std::string& primHash) {
        return convertedPath(sourceGame, "outfits", primHash, "template?/outfit.entitytemplate", "pc_entitytemplate");
    }

    std::string outfitJson(const std::string& path, const std::string& primPath, const bool isWoman) {
        Ids ids;
        const std::string root = ids.take({}, "outfit:" + path);
        const std::string body = ids.take({}, "outfitbody:" + path);
        const std::string base = isWoman ? OUTFIT_TEMPLATE_WOMAN : OUTFIT_TEMPLATE_MAN;
        const std::vector<BrickEntity> entities{
            {root, "", "Outfit", assemblyTemplate(base, "pc_entitytype"), assemblyTemplate(base, "pc_entityblueprint"),
                {resourceProperty(
                     "m_pBonesAndCollisionResource", isWoman ? OutfitBricks::WOMANS_BONES : OutfitBricks::MANS_BONES),
                    referencesProperty("m_aBodyParts", {body})}},
            {body, root, "Body", moduleFactory("zbodypartentity", GAME_HM3),
                moduleBlueprint("zbodypartentity", GAME_HM3), {resourceProperty("m_pMeshResource", primPath)}}};
        const std::string stem = path.substr(0, path.rfind('.'));
        return entityJson(path, stem + ".pc_entityblueprint", entities, {}, "template");
    }

    std::string actJson(const GlacierActs::Paths& paths) {
        Ids ids;
        const std::string root = ids.take({}, "act:" + paths.templatePath);
        const std::string behavior = ids.take({}, "actbehavior:" + paths.templatePath);
        const std::string network = ids.take({}, "actnetwork:" + paths.templatePath);
        const Property nothing = referencesProperty("m_aApproachPath", {}, false);
        std::vector<BrickEntity> entities{
            {root, "", "Act", moduleFactory("zentity", GAME_HM3), moduleBlueprint("zentity", GAME_HM3),
                {transformProperty({}),
                    {"m_AlignRotation", "ZActBehaviorEntity.ERotationAlignment", quoted("RA_LOOSE")}}},
            {behavior, root, "ActBehavior", assemblyTemplate(ACT_BEHAVIOR_TEMPLATE, "pc_entitytype"),
                assemblyTemplate(ACT_BEHAVIOR_TEMPLATE, "pc_entityblueprint"),
                {transformProperty({}), referenceProperty("m_rAct", network), boolProperty("m_bAlignPosition", false),
                    {"m_AlignRotation", "ZActBehaviorEntity.ERotationAlignment", quoted("RA_LOOSE")},
                    floatProperty("m_fActTimeout", 5.0f),
                    {"m_MovementType", "ZActBehaviorEntity.EMovementType", quoted("MT_WALK")}, nothing,
                    {"m_eState", "ZActBehaviorEntity.EState", quoted("IDLE")},
                    boolProperty("m_bIgnoreEndCollision", true),
                    {"m_eidParent", "SEntityTemplateReference", "null", true}}},
            {network, root, "ChildNetwork", assemblyTemplate(ACT_NETWORK_TEMPLATE, "pc_entitytype"),
                assemblyTemplate(ACT_NETWORK_TEMPLATE, "pc_entityblueprint"),
                {{"m_RuntimeNetworkResourceID", "ZRuntimeResourceID",
                     R"({"id":)" + quoted(paths.network) + R"(,"type":"weak"})"},
                    boolProperty("m_bEnableAmbientLookat", false),
                    {"m_ePerceptionSensitivity", "EActorPerceptionSensitivity", quoted("APS_AMBIENT")}}}};
        const auto pass = [&root](const char* event) {
            return quoted(event) + ":{" + quoted(event) + ":[" + quoted(root) + "]}";
        };
        entities[1].extra =
            R"(,"outputForwardings":{)" + pass("OnStart") + "," + pass("OnActTimeout") + "," + pass("OnReached") + "}";
        std::string aliases;
        const auto alias = [&aliases](const char* property, const std::string& entity) {
            aliases += (aliases.empty() ? "" : ",") + quoted(property) + R"(:[{"originalProperty":)" +
                quoted(property) + R"(,"originalEntity":)" + quoted(entity) + "}]";
        };
        for (const char* property : {"m_AlignRotation", "m_MovementType", "m_aApproachPath", "m_bAlignPosition",
                 "m_bIgnoreEndCollision", "m_eState", "m_eidParent", "m_fActTimeout", "m_mTransform", "m_pActor"}) {
            alias(property, behavior);
        }
        alias("m_ePerceptionSensitivity", network);
        std::string interfaces;
        for (const char* name :
            {"IWaypoint", "ZSpatialEntity", "IBoolCondition", "ZActBehaviorEntity", "ZBehaviorEntityBase"}) {
            interfaces += (interfaces.empty() ? "" : ",") + quoted(name) + ":" + quoted(behavior);
        }
        entities[0].extra = R"(,"inputForwardings":{"Start":{"Start":[)" + quoted(behavior) +
            R"(]}},"propertyAliases":{)" + aliases + R"(},"exposedInterfaces":{)" + interfaces + "}";
        return entityJson(assemblyTemplate(paths.templatePath, "pc_entitytype"),
            assemblyTemplate(paths.templatePath, "pc_entityblueprint"), entities, {}, "template");
    }

    std::string outfitBrickPath(const std::string& brickName) {
        return "[assembly:/_pro/scenes/navkit/" + fileName(brickName) + "/outfits_" + fileName(brickName) +
            ".brick].pc_entitytype";
    }

    std::string outfitBrickJson(const std::string& brickName, const std::vector<Outfit>& outfits) {
        Ids ids;
        std::vector<BrickEntity> entities{{ROOT_ID, "", "Scene", moduleFactory("zspatialentity", GAME_HM3),
            moduleBlueprint("zspatialentity", GAME_HM3)}};
        for (const Outfit& outfit : outfits) {
            const auto module = [&](const std::string& what, const std::string& parent, const std::string& name,
                                    const std::string& type, std::vector<Property> properties) {
                const std::string id = ids.take({}, what + ":" + outfit.repositoryId);
                entities.push_back({id, parent, name, moduleFactory(type, GAME_HM3), moduleBlueprint(type, GAME_HM3),
                    std::move(properties)});
                return id;
            };
            const char* baseOutfit = outfit.isGuard ? GUARD_BASE_OUTFIT
                : outfit.isWoman                    ? WOMAN_CIVILIAN_BASE_OUTFIT
                                                    : CIVILIAN_BASE_OUTFIT;
            const std::string kit = module("kit", ROOT_ID, outfit.name, "zglobaloutfitkit", {});
            const size_t kitIndex = entities.size() - 1;
            const std::string charset = ids.take({}, "charset:" + outfit.repositoryId);
            entities.push_back({charset, kit, "Charset", assemblyTemplate(CHARSET_TEMPLATE, "pc_entitytype"),
                assemblyTemplate(CHARSET_TEMPLATE, "pc_entityblueprint")});
            const size_t charsetIndex = entities.size() - 1;
            // The game takes them by their place. Only the first is for an NPC: the others are 47 in the outfit, in
            // the bodies he has had, and what is left of an NPC without it.
            std::vector<std::string> characters;
            for (const char* character : {"Actor", "Nude", "HeroA", "HeroB", "HeroC"}) {
                const std::string type = module(character, charset, character, "zcharsetcharactertype", {});
                const size_t typeIndex = entities.size() - 1;
                std::vector<Property> clothes;
                if (characters.empty()) {
                    clothes.push_back({"m_Outfit", "ZRuntimeResourceID",
                        R"({"id":)" + quoted(outfit.templatePath) + R"(,"type":"weak"})"});
                }
                const std::string variation =
                    module(std::string("variation") + character, type, "0", "zoutfitvariation", std::move(clothes));
                entities[typeIndex].properties = {referencesProperty("m_aVariations", {variation})};
                characters.push_back(type);
            }
            entities[charsetIndex].properties = {referencesProperty("m_aCharacters", characters)};

            const char* actorClass = outfit.isWoman ? "ACCP_CivilianFemale"
                : outfit.isGuard                    ? "ACCP_GuardMale"
                                                    : "ACCP_CivilianeMale";
            const char* voices = outfit.isWoman ? R"(["eAVV_CIVFEM01","eAVV_CIVFEM02","eAVV_CIVFEM03","eAVV_CIVFEM04"])"
                : outfit.isGuard                ? R"(["eAVV_BDYGRD01","eAVV_BDYGRD02","eAVV_BDYGRD03","eAVV_BDYGRD04"])"
                                 : R"(["eAVV_CIVMALE01","eAVV_CIVMALE02","eAVV_CIVMALE03","eAVV_CIVMALE04"])";
            entities[kitIndex].properties = {guidProperty("m_sId", outfit.repositoryId),
                textProperty("m_sCommonName", outfit.name), textProperty("m_sTitle", outfit.name),
                referencesProperty("m_aCharSets", {charset}, false),
                textProperty("m_eActorType", outfit.isGuard ? "eAT_Guard" : "eAT_Civilian", "EActorType"),
                textProperty("m_eActorCCClass", actorClass, "EActorCCPreset"),
                {"m_rDefaultVoiceVariations", "TArray<EActorVoiceVariation>", voices},
                {"m_pParentOutfit", "SEntityTemplateReference",
                    R"({"ref":)" + quoted(baseOutfit) + R"(,"externalScene":)" + quoted(GLOBAL_DATA_BRICK) + "}"},
                // The mesh has a head and hands, so 47 can't wear it.
                boolProperty("m_bHeroDisguiseAvailable", false), boolProperty("m_bIsFemale", outfit.isWoman),
                // Those of the game's own outfits. Without them nothing hurts who wears it, as they are all 0.
                {"m_DamageMultipliers", "SBodyPartDamageMultipliers", DAMAGE_MULTIPLIERS}};
            if (outfit.isGuard) {
                const std::string pistol = module("pistol", kit, "Pistol", "zitemrepositorykeyentity",
                    {guidProperty("m_RepositoryId", GUARD_PISTOL)});
                std::vector<Property>& properties = entities[kitIndex].properties;
                properties.push_back(textProperty("m_eOutfitType", "eOT_Guard", "EOutfitType"));
                properties.push_back(textProperty("m_eOutfitAICategory", "OAC_Security", "EOutfitAICategory"));
                properties.push_back(boolProperty("m_bWeaponsAllowed", true));
                properties.push_back(referencesProperty("m_AvailableWeaponKeys", {pistol}));
                for (const auto& [keyword, keywordName] :
                    {std::pair{GUARD_PROFESSION_KEYWORD, "Keyword_Prof_Class_Guard_Light"},
                        std::pair{GUARD_IDENTIFIER_KEYWORD, "Keyword_ActorIdentifier_Guard"}}) {
                    entities.push_back({ids.take({}, std::string(keywordName) + ":" + outfit.repositoryId), kit,
                        keywordName, assemblyTemplate(keyword, "pc_entitytype"),
                        assemblyTemplate(keyword, "pc_entityblueprint"), {referencesProperty("m_aHolders", {kit})}});
                }
            }
            entities.push_back({ids.take({}, "profession:" + outfit.repositoryId), kit, "Keyword_Prof_Class_Default",
                assemblyTemplate(PROFESSION_KEYWORD, "pc_entitytype"),
                assemblyTemplate(PROFESSION_KEYWORD, "pc_entityblueprint"), {referencesProperty("m_aHolders", {kit})}});
            entities.push_back({ids.take({}, "foley:" + outfit.repositoryId), kit, "Keyword_Foley",
                assemblyTemplate(FOLEY_KEYWORD, "pc_entitytype"), assemblyTemplate(FOLEY_KEYWORD, "pc_entityblueprint"),
                {referenceProperty("m_rHolder", kit)}});
        }
        const std::string path = outfitBrickPath(brickName);
        return entityJson(
            path, path.substr(0, path.rfind('.')) + ".pc_entityblueprint", entities, {GLOBAL_DATA_BRICK}, "brick");
    }

    std::string outfitEntries(const std::vector<Outfit>& outfits) {
        std::string json;
        for (const Outfit& outfit : outfits) {
            const std::string name = quoted(outfit.name);
            json += (json.empty() ? "" : ",") + quoted(outfit.repositoryId) + R"(:{"CommonName":)" + name +
                R"(,"Name":)" + name + R"(,"Description":)" + name +
                R"(,"HeroDisguiseAvailable":false,"Image":"","ImageTransparent":"","Category":"",)" +
                R"("IsHitmanSuit":false,"TokenID":""})";
        }
        return json;
    }

    std::string planningTransform(const Json::PfSeedPoint& point) {
        return planningTransform(exitTransform(point));
    }

    std::string planningTransform(const Json::Transform& transform) {
        std::string text;
        for (const Json::Vec3* axis : {&transform.x, &transform.y, &transform.z}) {
            text += number(axis->x) + ", " + number(axis->y) + ", " + number(axis->z) + ", ";
        }
        return text + number(transform.t.x) + ", " + number(transform.t.y) + ", " + number(transform.t.z);
    }

    Json::Transform exitTransform(const Json::Exit& exit) {
        const Json::Transform& from = exit.transform;
        return {from.y, {-from.x.x, -from.x.y, -from.x.z}, from.z, from.t};
    }

    Json::Transform exitTransform(const Json::PfSeedPoint& start) {
        const glm::mat3 rotation = rotationMatrix(start.rotation);
        const auto axis = [&rotation](const int index) {
            return Json::Vec3{rotation[index].x, rotation[index].y, rotation[index].z};
        };
        return {axis(0), axis(1), axis(2), start.pos};
    }

    Json::Crowd crowdWithEveryoneInGroups(Json::Crowd crowd) {
        int others = crowd.crowdSize.value_or(0);
        for (const Json::CrowdGroupBox& group : crowd.groupBoxes) {
            others -= group.groupSize;
        }
        if (others <= 0) {
            return crowd;
        }
        Json::CrowdGroupBox everywhere;
        everywhere.name = crowd.name + " Everywhere";
        const Placement placement = placementOf(crowd.transform);
        const glm::quat rotation = glm::quat_cast(placement.rotation);
        everywhere.position = {placement.position.x, placement.position.y, placement.position.z};
        everywhere.rotation = {rotation.x, rotation.y, rotation.z, rotation.w};
        everywhere.scale.type = "SVector3";
        everywhere.scale.data = crowd.globalSize;
        everywhere.groupSize = others;
        crowd.groupBoxes.insert(crowd.groupBoxes.begin(), std::move(everywhere));
        return crowd;
    }

    bool isContainer(const Json::Usable& usable) {
        return usable.type != Json::Usable::Type::Door;
    }

    bool isWorkingDoor(const Json::Usable& usable) {
        return usable.type == Json::Usable::Type::Door && usable.initialState == 0 && !usable.leaves.empty() &&
            usable.leaves.size() <= 2;
    }

    std::optional<size_t> leafMesh(const std::vector<Json::Mesh>& meshes, const Json::Usable& door, const int leaf) {
        const Json::Vec3& hinge = door.leaves.at(static_cast<size_t>(leaf) - 1);
        std::optional<size_t> found;
        float nearest = 0.05f;
        for (size_t index = 0; index < meshes.size(); ++index) {
            const Json::Mesh& mesh = meshes[index];
            if (mesh.usable != door.treeIndex || mesh.leaf != leaf) {
                continue;
            }
            const Json::Vec3& at = mesh.entity.position;
            const float distance = std::hypot(at.x - hinge.x, at.y - hinge.y, at.z - hinge.z);
            if (distance < nearest) {
                nearest = distance;
                found = index;
            }
        }
        return found;
    }

    std::string metadataJson(const std::string& ioiPath, const std::string& resourceType,
        const std::vector<std::pair<std::string, std::string>>& references) {
        std::string list;
        for (const auto& [resource, flag] : references) {
            // A reference is an install one in the global language unless it says otherwise.
            const std::string type = flag == "5F" ? "normal" : flag == "9F" ? "weak" : "";
            if (type.empty() && flag != "1F") {
                throw std::invalid_argument("no Simple Mod Framework v3 reference type for flag " + flag);
            }
            list += (list.empty() ? "" : ",") +
                (type.empty() ? quoted(resource) : R"({"id":)" + quoted(resource) + R"(,"type":")" + type + R"("})");
        }
        return R"({"id":")" + ioiPath + R"(","type":")" + resourceType + R"(","references":[)" + list + "]}";
    }

    Result build(const Scene& scene, const Resources& resources, const std::string& name) {
        Result result;
        Ids ids;
        std::vector<BrickEntity> entities;
        entities.reserve(std::size(FOLDERS) + scene.meshes.size() + 64);
        entities.push_back({ROOT_ID, "", "Scene", moduleFactory("zspatialentity", scene.game),
            moduleBlueprint("zspatialentity", scene.game)});
        for (const Folder& folder : FOLDERS) {
            entities.push_back({folder.id, folder.parent, folder.name, moduleFactory("zentity", scene.game),
                moduleBlueprint("zentity", scene.game)});
        }
        const auto folder = [&](const std::string& parent, const std::string& folderName) {
            const std::string id = ids.take({}, parent + "/" + folderName);
            entities.push_back(
                {id, parent, folderName, moduleFactory("zentity", scene.game), moduleBlueprint("zentity", scene.game)});
            return id;
        };

        // Rooms, each with a folder for its geometry. The geometry is a spatial child of its room, which is how the
        // game puts it in the room.
        struct BrickRoom {
            std::string id;
            std::string geometryFolder;
            Placement placement;
        };
        // By the scene's ID of the room. The rooms of a template that the scene has several of share their IDs.
        std::multimap<std::string, BrickRoom> rooms;
        // The room with @p id that is closest to @p position, or null.
        const auto roomById = [&rooms](const std::string& id, const glm::vec3& position) -> const BrickRoom* {
            const BrickRoom* closest = nullptr;
            const auto [first, last] = rooms.equal_range(lower(id));
            for (auto room = first; room != last; ++room) {
                if (closest == nullptr ||
                    glm::distance(room->second.placement.position, position) <
                        glm::distance(closest->placement.position, position)) {
                    closest = &room->second;
                }
            }
            return closest;
        };
        const auto isOutside = [](const Json::Room& room) {
            return room.isOutside.value_or(lower(room.name).find("outside") != std::string::npos);
        };
        std::vector<RoomBox> indoorRooms;
        for (size_t index = 0; index < scene.rooms.size(); ++index) {
            const Json::Room& room = scene.rooms[index];
            BrickEntity entity{ids.take(room.id, "room:" + std::to_string(index)), ENVIRONMENT_FOLDER,
                displayName(room.name, "Room " + std::to_string(index + 1)), moduleFactory("zroomentity", scene.game),
                moduleBlueprint("zroomentity", scene.game)};
            const Placement placement = placementOf(room.position, room.rotation);
            entity.properties = {vectorProperty("m_vRoomMin", room.roomExtentMin.data),
                vectorProperty("m_vRoomMax", room.roomExtentMax.data), transformProperty(placement),
                boolProperty("m_bIsPrivate", false), boolProperty("m_bOutside", isOutside(room)),
                referenceProperty("m_eidParent", ROOT_ID, true)};
            if (scene.game == GAME_HM3) {
                // Without it, the sun doesn't reach into the room.
                entity.properties.push_back(boolProperty("m_bCSMRoom", true));
            }
            entity.extra = R"(,"subsets":{"Rooms":[")" + std::string(ROOT_ID) + R"("]})";
            const std::string roomId = entity.id;
            if (!isOutside(room)) {
                const Json::Vec3& roomLow = room.roomExtentMin.data;
                const Json::Vec3& roomHigh = room.roomExtentMax.data;
                indoorRooms.push_back(
                    {roomId, placement, {roomLow.x, roomLow.y, roomLow.z}, {roomHigh.x, roomHigh.y, roomHigh.z}});
            }
            entities.push_back(std::move(entity));
            rooms.emplace(lower(room.id), BrickRoom{roomId, folder(roomId, "Geometry"), placement});
        }
        // Few rooms are just a box: the rest of a room is the volumes that add to it or cut from it. Without them, the
        // room disappears where the camera is in it but not in its box.
        for (size_t index = 0; index < scene.roomVolumes.size(); ++index) {
            const Json::RoomVolume& volume = scene.roomVolumes[index];
            const Placement world = placementOf(volume.position, volume.rotation);
            const BrickRoom* found = roomById(volume.room, world.position);
            if (found == nullptr) {
                continue;
            }
            const BrickRoom& room = *found;
            const char* module = volume.isInclude ? "zroomincludeentity" : "zroomexcludeentity";
            BrickEntity entity{ids.take(volume.id, "roomvolume:" + std::to_string(index)), room.id,
                displayName(volume.name, volume.isInclude ? "RoomInclude" : "RoomExclude"),
                moduleFactory(module, scene.game), moduleBlueprint(module, scene.game)};
            entity.properties = {transformProperty(relativeTo(room.placement, world)),
                vectorProperty("m_vGlobalSize", volume.size), referenceProperty("m_eidParent", room.id, true)};
            entities.push_back(std::move(entity));
            if (const auto box = std::ranges::find(indoorRooms, room.id, &RoomBox::id); box != indoorRooms.end()) {
                const glm::vec3 halfSize = glm::vec3(volume.size.x, volume.size.y, volume.size.z) * 0.5f;
                (volume.isInclude ? box->includes : box->excludes).push_back({room.id, world, -halfSize, halfSize});
            }
        }

        // The extent of the scene, for the outside room and the physics world: where its meshes, rooms and
        // pathfinding are, and 100 m around them.
        const bool isKnt = scene.game == GAME_KNT;
        glm::vec3 low(std::numeric_limits<float>::max());
        glm::vec3 high(std::numeric_limits<float>::lowest());
        const auto extend = [&low, &high](const glm::vec3& point) {
            if (std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z)) {
                low = glm::min(low, point);
                high = glm::max(high, point);
            }
        };
        for (const Json::Mesh& mesh : scene.meshes) {
            extend({mesh.entity.position.x, mesh.entity.position.y, mesh.entity.position.z});
        }
        for (const Json::Room& room : scene.rooms) {
            extend({room.position.x, room.position.y, room.position.z});
        }
        for (const Json::PfSeedPoint& seedPoint : scene.pfSeedPoints) {
            extend({seedPoint.pos.x, seedPoint.pos.y, seedPoint.pos.z});
        }
        for (const GroundTile& tile : resources.ground) {
            const Placement placement = placementOf(tile.transform);
            for (int corner = 0; corner < 8; ++corner) {
                extend(placement.position +
                    placement.rotation *
                        glm::vec3((corner & 1) != 0 ? tile.low.x : tile.high.x,
                            (corner & 2) != 0 ? tile.low.y : tile.high.y,
                            (corner & 4) != 0 ? tile.low.z : tile.high.z));
            }
        }
        if (low.x > high.x) {
            low = high = glm::vec3(0.0f);
        }
        low -= glm::vec3(100.0f);
        high += glm::vec3(100.0f);

        // The room of the meshes in none of the scene's rooms. A HITMAN 3 scene draws geometry by room, so a brick
        // without an outside room of its own gets one that holds the whole scene, as the Custom Scenes maps have.
        // A scene can have another, smaller outside room for a cutscene.
        std::optional<BrickRoom> outsideRoom;
        float outsideVolume = -1.0f;
        for (const Json::Room& room : scene.rooms) {
            const Json::Vec3& roomLow = room.roomExtentMin.data;
            const Json::Vec3& roomHigh = room.roomExtentMax.data;
            const float volume = (roomHigh.x - roomLow.x) * (roomHigh.y - roomLow.y) * (roomHigh.z - roomLow.z);
            if (isOutside(room) && volume > outsideVolume) {
                outsideRoom = *roomById(room.id, {room.position.x, room.position.y, room.position.z});
                outsideVolume = volume;
            }
        }
        if (!outsideRoom && !isKnt) {
            BrickEntity entity{ids.take({}, "outsideroom"), OUTSIDE_FOLDER, "Outside",
                moduleFactory("zroomentity", scene.game), moduleBlueprint("zroomentity", scene.game)};
            entity.properties = {vectorProperty("m_vRoomMin", low), vectorProperty("m_vRoomMax", high),
                transformProperty({}), boolProperty("m_bIsPrivate", false), boolProperty("m_bOutside", true),
                boolProperty("m_bCSMRoom", true), referenceProperty("m_eidParent", ROOT_ID, true)};
            entity.extra = R"(,"subsets":{"Rooms":[")" + std::string(ROOT_ID) + R"("]})";
            outsideRoom = BrickRoom{entity.id, OUTSIDE_FOLDER, {}};
            entities.push_back(std::move(entity));
        }

        // Meshes, as the entities of the templates that the scene's are made from, or, for PRIMs NavKit converted, as
        // geometry entities that show them.
        const bool convertedMeshes = !resources.prims.empty();
        size_t meshesWithoutTemplate = 0;
        size_t meshesWithoutPrim = 0;
        std::set<std::string> meshesSeen;
        // The leaves of the doors: the entity that turns, with what else is on the leaf below it.
        struct Leaf {
            std::string id;
            Placement placement;
            std::optional<size_t> mesh;
        };
        std::map<std::pair<int64_t, int>, Leaf> leaves; // by the treeIndex of the door and the number of the leaf
        const std::string usablesParent = outsideRoom ? outsideRoom->id : std::string(ROOT_ID);
        const auto inOutside = [&outsideRoom](const Placement& world) {
            return outsideRoom ? relativeTo(outsideRoom->placement, world) : world;
        };
        for (const Json::Usable& door : scene.usables) {
            if (isKnt || !convertedMeshes || !isWorkingDoor(door)) {
                continue;
            }
            for (int number = 1; number <= static_cast<int>(door.leaves.size()); ++number) {
                Leaf leaf;
                leaf.mesh = leafMesh(scene.meshes, door, number);
                if (leaf.mesh &&
                    (!resources.movingAlocs.contains(scene.meshes[*leaf.mesh].primHash) ||
                        !resources.prims.contains(scene.meshes[*leaf.mesh].primHash))) {
                    leaf.mesh.reset();
                }
                const std::string seed = "leaf:" + door.id + ":" + std::to_string(number);
                if (leaf.mesh) {
                    const Json::Entity& entity = scene.meshes[*leaf.mesh].entity;
                    leaf.id = ids.take(entity.id, seed);
                    leaf.placement = placementOf(entity.position, entity.rotation);
                } else {
                    leaf.id = ids.take({}, seed);
                    leaf.placement = placementOf(door.transform);
                    const Json::Vec3& hinge = door.leaves[number - 1];
                    leaf.placement.position = {hinge.x, hinge.y, hinge.z};
                    BrickEntity frame{leaf.id, SETPIECES_FOLDER, "Door leaf",
                        moduleFactory("zspatialentity", scene.game), moduleBlueprint("zspatialentity", scene.game)};
                    frame.properties = {
                        transformProperty(inOutside(leaf.placement)), referenceProperty("m_eidParent", usablesParent)};
                    entities.push_back(std::move(frame));
                }
                leaves.emplace(std::pair{door.treeIndex, number}, std::move(leaf));
            }
        }
        for (size_t index = 0; index < scene.meshes.size(); ++index) {
            const Json::Mesh& mesh = scene.meshes[index];
            const auto foundLeaf = mesh.leaf > 0 ? leaves.find({mesh.usable, mesh.leaf}) : leaves.end();
            const Leaf* leaf = foundLeaf != leaves.end() ? &foundLeaf->second : nullptr;
            const bool isLeaf = leaf != nullptr && leaf->mesh == index;
            if (isSensorMesh(mesh.entity.name)) {
                continue;
            }
            std::string factory = mesh.factory;
            std::string blueprint = mesh.blueprint;
            const std::string* convertedPrim = nullptr;
            const std::string* convertedAloc = nullptr;
            const bool isRigged = resources.riggedPrims.contains(mesh.primHash);
            if (convertedMeshes) {
                const auto found = resources.prims.find(mesh.primHash);
                if (found == resources.prims.end()) {
                    ++meshesWithoutPrim;
                    continue;
                }
                convertedPrim = &found->second;
                if (isLeaf) {
                    convertedAloc = &resources.movingAlocs.at(mesh.primHash);
                } else if (const auto aloc = resources.alocs.find(mesh.alocHash);
                    aloc != resources.alocs.end() && !isRigged && leaf == nullptr) {
                    convertedAloc = &aloc->second;
                }
                const char* geometry = isLeaf ? MOVING_GEOMETRY
                    : convertedAloc           ? COLLISION_GEOMETRY
                                              : GEOMETRY_TEMPLATE;
                factory = assemblyTemplate(geometry, "pc_entitytype");
                blueprint = assemblyTemplate(geometry, "pc_entityblueprint");
                if (isRigged) {
                    factory = moduleFactory("zlinkedentity", scene.game);
                    blueprint = moduleBlueprint("zlinkedentity", scene.game);
                }
            } else if (mesh.factory.empty() || mesh.blueprint.empty()) {
                ++meshesWithoutTemplate;
                continue;
            }
            const Placement world = placementOf(mesh.entity.position, mesh.entity.rotation);
            // The same entity can be sent twice: as a mesh and as a backdrop.
            const std::string key = lower(mesh.entity.id) + "|" + (convertedPrim ? *convertedPrim : factory) + "|" +
                vector3(world.position);
            if (!meshesSeen.insert(key).second) {
                continue;
            }
            const BrickRoom* ownRoom = roomById(idInName(mesh.roomName), world.position);
            // What belongs to no room, such as a door between two, goes in the one it is in: the outside room isn't
            // drawn from inside.
            if (ownRoom == nullptr) {
                if (const RoomBox* box = roomAt(indoorRooms, world.position)) {
                    const auto found = std::ranges::find(rooms | std::views::values, box->id, &BrickRoom::id);
                    ownRoom = &*found;
                }
            }
            const BrickRoom* room = ownRoom != nullptr ? ownRoom : outsideRoom ? &*outsideRoom : nullptr;
            const bool inRoom = room != nullptr;
            BrickEntity entity{isLeaf ? leaf->id : ids.take(mesh.entity.id, "mesh:" + std::to_string(index)),
                ownRoom != nullptr ? room->geometryFolder : OUTSIDE_FOLDER,
                displayName(mesh.entity.name, "Mesh " + std::to_string(index + 1)), factory, blueprint};
            entity.properties.push_back(
                transformProperty(leaf != nullptr && !isLeaf ? relativeTo(leaf->placement, world)
                        : inRoom                             ? relativeTo(room->placement, world)
                                                             : world));
            if (convertedPrim) {
                entity.properties.push_back(resourceProperty("m_ResourceID", *convertedPrim));
            }
            if (convertedAloc) {
                entity.properties.push_back(resourceProperty("m_CollisionResourceID", *convertedAloc));
                if (isLeaf) {
                    entity.properties.push_back(boolProperty("m_bKinematic", true));
                    entity.properties.push_back(
                        textProperty("m_eRoomBehaviour", "ROOM_STATIC", "ZSpatialEntity.ERoomBehaviour"));
                } else {
                    entity.properties.push_back(boolProperty("m_bRemovePhysics", false));
                }
            }
            if (!mesh.isVisible ||
                (convertedPrim && (resources.hiddenPrims.contains(mesh.primHash) || isHelperMesh(mesh.entity.name)))) {
                entity.properties.push_back(boolProperty("m_bVisible", false));
            }
            const Json::Vec3& scale = mesh.entity.scale.data;
            if (!mesh.entity.scale.type.empty() &&
                (std::abs(scale.x - 1.0f) > 1e-5f || std::abs(scale.y - 1.0f) > 1e-5f ||
                    std::abs(scale.z - 1.0f) > 1e-5f)) {
                entity.properties.push_back(vectorProperty("m_PrimitiveScale", scale));
            }
            entity.properties.push_back(referenceProperty("m_eidParent",
                leaf != nullptr && !isLeaf ? leaf->id
                    : inRoom               ? room->id
                                           : std::string(ROOT_ID)));
            entities.push_back(std::move(entity));
            ++result.meshCount;
        }

        // What 47 can use: the game's own containers, in place of the scene's, and doors.
        for (const Json::Usable& usable : scene.usables) {
            if (isKnt) {
                break;
            }
            Placement placement = placementOf(usable.transform);
            const auto across = [&placement](const Json::Vec3& point) {
                return glm::transpose(placement.rotation) * (glm::vec3(point.x, point.y, point.z) - placement.position);
            };
            if (isContainer(usable)) {
                // HITMAN 3's containers open on their -y side.
                if (usable.lid && across(*usable.lid).y > 0.0f) {
                    placement.rotation[0] = -placement.rotation[0];
                    placement.rotation[1] = -placement.rotation[1];
                }
                const char* containerTemplate = usable.type == Json::Usable::Type::Closet ? CLOSET_TEMPLATE
                    : lower(usable.name).find("crate") != std::string::npos               ? CRATE_TEMPLATE
                                                                                          : DUMPSTER_TEMPLATE;
                BrickEntity container{ids.take(usable.id, "container:" + usable.id), SETPIECES_FOLDER,
                    displayName(usable.name, "Container"), assemblyTemplate(containerTemplate, "pc_entitytype"),
                    assemblyTemplate(containerTemplate, "pc_entityblueprint")};
                container.properties = {transformProperty(inOutside(placement)),
                    guidProperty("m_sId", uuid("navkit/hma/container/" + usable.id)),
                    referenceProperty("m_eidParent", usablesParent)};
                entities.push_back(std::move(container));
                ++result.containerCount;
                continue;
            }
            if (!leaves.contains({usable.treeIndex, 1})) {
                continue;
            }
            // Hitman: Absolution has a door's middle, and HITMAN 3 the floor below it.
            const glm::vec3 hinge = across(usable.leaves.front());
            placement.position += placement.rotation[2] * (hinge.z - 0.04f);
            const bool isDouble = usable.leaves.size() == 2;
            // The first of two leaves is the one on the +x side.
            std::vector<std::string> frames{leaves.at({usable.treeIndex, 1}).id};
            if (isDouble) {
                frames.insert(hinge.x > 0.0f ? frames.end() : frames.begin(), leaves.at({usable.treeIndex, 2}).id);
            }
            const char* doorTemplate = isDouble ? DOUBLE_DOOR_TEMPLATE : SINGLE_DOOR_TEMPLATE;
            BrickEntity door{ids.take(usable.id, "door:" + usable.id), SETPIECES_FOLDER,
                displayName(usable.name, "Door"), assemblyTemplate(doorTemplate, "pc_entitytype"),
                assemblyTemplate(doorTemplate, "pc_entityblueprint")};
            constexpr const char* directions[] = {"OD_AWAY", "OD_TOWARS", "OD_IN", "OD_OUT"};
            door.properties = {transformProperty(inOutside(placement)), boolProperty("m_bValueOpenFromInside", true),
                boolProperty("m_bValueOpenFromOutside", false), boolProperty("m_bValueUnlockIfOpened", true),
                textProperty("m_InitialState", "IS_CLOSED", "IHM5Door.EInitialState"),
                textProperty("m_OpenDir", directions[std::clamp(usable.openDirection, 0, 3)], "IHM5Door.EOpenDir"),
                boolProperty("RequireActivation", false), boolProperty("Reinforced", false),
                boolProperty("m_bIsLocked", false), boolProperty("m_bAutoClose", true),
                boolProperty("m_bManualClose", true), boolProperty("m_bEnabled", true),
                referenceProperty("m_rDoorFrame1", frames.front(), true),
                referencesProperty("m_aUIHighlightGeom", frames),
                referenceProperty("m_eidParent", usablesParent, true)};
            if (isDouble) {
                door.properties.push_back(referenceProperty("m_rDoorFrame2", frames.back(), true));
            } else {
                door.properties.push_back(floatProperty("m_fRotAngle", usable.angle));
                door.properties.push_back(floatProperty("m_fThicknessDestination", 2.0f));
                door.properties.push_back(floatProperty("m_fThicknessSource", 2.0f));
                door.properties.push_back({"m_vLocalSize", "SVector2",
                    R"({"x":)" + number(2.0f * std::abs(hinge.x) + 0.137f) + R"(,"y":)" +
                        number(std::clamp(-2.0f * hinge.z, 2.0f, 3.0f)) + "}"});
                door.properties.push_back(boolProperty("NormalDoorRotationOrientation", false));
            }
            door.extra = R"(,"subsets":{"AudioEmitters":[")" + std::string(ROOT_ID) + R"("]})";
            entities.push_back(std::move(door));
            ++result.doorCount;
        }

        // The minimap and the menu's map: a map for each floor, of the floor's volume and the background's.
        if (scene.map && !isKnt) {
            const auto add = [&](const std::string& seed, const std::string& displayedName, const std::string& factory,
                                 const std::string& blueprint, std::vector<Property> properties,
                                 const bool isSpatial = true) {
                BrickEntity entity{ids.take({}, "map:" + seed), MAPS_FOLDER, displayedName, factory, blueprint};
                if (isSpatial) {
                    properties.push_back(referenceProperty("m_eidParent", ROOT_ID, true));
                }
                entity.properties = std::move(properties);
                entities.push_back(std::move(entity));
                return entities.back().id;
            };
            const auto addModule = [&](const std::string& className, const std::string& displayedName,
                                       std::vector<Property> properties, const bool isSpatial = true) {
                return add(displayedName, displayedName, moduleFactory(className, scene.game),
                    moduleBlueprint(className, scene.game), std::move(properties), isSpatial);
            };
            const auto addVolume = [&](const std::string& displayedName, const GlacierMap::Box& box) {
                Placement centre;
                centre.position = (box.low + box.high) * 0.5f;
                return addModule("zboxvolumeentity", displayedName,
                    {transformProperty(centre), vectorProperty("m_vGlobalSize", box.high - box.low)});
            };
            const auto addSpace = [&](const std::string& layer, const GlacierMap::Box& box) {
                const std::string volume = addVolume("VolumeBox_" + layer, box);
                return addModule("zuimapspaceconfig", "MapSpaceConfig_" + layer,
                    {referencesProperty("m_aInclusions", {volume}), referencesProperty("m_aForceIncludes", {})});
            };
            const auto addLayer = [&](const std::string& layer, const std::string& space) {
                return addModule(
                    "zuimaplayerconfig", "MapLayerConfig_" + layer, {referencesProperty("m_aSpaces", {space}, false)});
            };
            // The lists of a map are set at once: it is made active as it starts, and would stay empty if they came
            // later. The satellite map is what the floors' maps lie on. The game shows an empty minimap without it.
            const std::string ground = addSpace("Background", scene.map->background);
            addLayer("Background", ground);
            const std::string satellite = addModule("zuimap", "Map_SAT",
                {referencesProperty("m_aSpaceProviders", {ground}, false), textProperty("m_sExportMapName", "SAT")});
            std::vector<std::string> maps;
            for (const GlacierMap::Floor& floor : scene.map->floors) {
                const std::string layer = addLayer(floor.layer, addSpace(floor.layer, floor.box));
                const std::string factory = GlacierMap::controlFactory(floor);
                const std::string control = add("control:" + floor.layer, floor.className,
                    assemblyTemplate(factory, "pc_entitytype"), assemblyTemplate(factory, "pc_entityblueprint"),
                    {resourceProperty("m_pMovieResource", scene.map->gfxf),
                        textProperty("m_sClassName", floor.className)},
                    false);
                maps.push_back(addModule("zuimap", "Map_" + floor.layer,
                    {referencesProperty("m_aSpaceProviders", {satellite, layer}, false),
                        textProperty("m_sExportMapName", floor.layer), referenceProperty("m_pSvgMap", control)}));
            }
            GlacierMap::Box cursor = scene.map->background;
            cursor.high.z = cursor.low.z + 2.0f;
            const std::string bounds = addVolume("VolumeBox_CursorSpace", cursor);
            addModule("zuimapconfig", "MapConfig",
                {referencesProperty("m_aProviders", maps, false),
                    referenceProperty("m_pNavigationalBoundsOverride", bounds),
                    referenceProperty("m_pSatelliteMap", satellite), boolProperty("m_bSetAsActive", true)},
                false);
            Placement north;
            north.position = (scene.map->background.low + scene.map->background.high) * 0.5f;
            add("north", "MapNorthIndicatorTracker", assemblyTemplate(NORTH_MARKER_TEMPLATE, "pc_entitytype"),
                assemblyTemplate(NORTH_MARKER_TEMPLATE, "pc_entityblueprint"), {transformProperty(north)});
        }

        // The ground, outside.
        if (!resources.ground.empty()) {
            const std::string groundFolder = folder(OUTSIDE_FOLDER, "Terrain");
            for (size_t index = 0; index < resources.ground.size(); ++index) {
                const GroundTile& tile = resources.ground[index];
                const bool hasCollision = !tile.aloc.empty();
                BrickEntity entity{ids.take({}, "ground:" + std::to_string(index)), groundFolder, tile.name,
                    assemblyTemplate(hasCollision ? COLLISION_GEOMETRY : GEOMETRY_TEMPLATE, "pc_entitytype"),
                    assemblyTemplate(hasCollision ? COLLISION_GEOMETRY : GEOMETRY_TEMPLATE, "pc_entityblueprint")};
                const Placement world = placementOf(tile.transform);
                entity.properties = {transformProperty(outsideRoom ? relativeTo(outsideRoom->placement, world) : world),
                    resourceProperty("m_ResourceID", tile.prim)};
                if (hasCollision) {
                    entity.properties.push_back(resourceProperty("m_CollisionResourceID", tile.aloc));
                    entity.properties.push_back(boolProperty("m_bRemovePhysics", false));
                }
                entity.properties.push_back(referenceProperty("m_eidParent", outsideRoom ? outsideRoom->id : ROOT_ID));
                entities.push_back(std::move(entity));

                // A room is drawn without what is outside it, so a room on the ground needs the ground too, as far as
                // one can see from it: its box can be smaller than what it holds, such as a tent.
                const auto [tileLow, tileHigh] = RoomBox::worldBox(world, tile.low, tile.high);
                for (const RoomBox& room : indoorRooms) {
                    if (!room.touches(tileLow - ROOM_GROUND_MARGIN, tileHigh + ROOM_GROUND_MARGIN)) {
                        continue;
                    }
                    BrickEntity floor{ids.take({}, "ground:" + std::to_string(index) + ":" + room.id), groundFolder,
                        tile.name, assemblyTemplate(GEOMETRY_TEMPLATE, "pc_entitytype"),
                        assemblyTemplate(GEOMETRY_TEMPLATE, "pc_entityblueprint")};
                    floor.properties = {transformProperty(relativeTo(room.placement, world)),
                        resourceProperty("m_ResourceID", tile.prim), referenceProperty("m_eidParent", room.id)};
                    entities.push_back(std::move(floor));
                }
            }
        }
        if (meshesWithoutPrim > 0) {
            result.warnings.push_back(std::to_string(meshesWithoutPrim) + " of the scene's " +
                std::to_string(scene.meshes.size()) +
                " meshes have a PRIM that NavKit didn't convert, so they are not in the brick.");
        }
        if (meshesWithoutTemplate > 0) {
            result.warnings.push_back(std::to_string(meshesWithoutTemplate) + " of the scene's " +
                std::to_string(scene.meshes.size()) +
                " meshes have no template, so they are not in the brick. NavKitSDKMod v1.4.0 or later sends the "
                "templates of the meshes it can find them for; in 007 First Light, it can't find them for some, such "
                "as the meshes of parked vehicles.");
        }

        // Gates. The game sees from one room into another only through a gate that has both. For a scene that doesn't
        // record them, they are the rooms found on either side of the gate: the left one on its +y side, as in the
        // game's own levels.
        size_t gatesWithoutRooms = 0;
        const auto roomBeside = [&](const Json::Gate& gate, const float side) -> std::string {
            const Placement placement = placementOf(gate.position, gate.rotation);
            for (const float distance : {0.3f, 0.6f, 1.0f, 1.5f}) {
                const glm::vec3 point(
                    gate.bboxCenter.x, gate.bboxCenter.y + side * (gate.bboxHalfSize.y + distance), gate.bboxCenter.z);
                if (const RoomBox* room = roomAt(indoorRooms, placement.position + placement.rotation * point)) {
                    return room->id;
                }
            }
            return outsideRoom ? outsideRoom->id : std::string();
        };
        // How many of some points on one side of a gate are in the indoor room @p roomId.
        const auto roomOnSide = [&indoorRooms](const Json::Gate& gate, const std::string& roomId, const float side) {
            const auto room = std::ranges::find(indoorRooms, roomId, &RoomBox::id);
            if (room == indoorRooms.end()) {
                return 0;
            }
            const Placement placement = placementOf(gate.position, gate.rotation);
            const float depth = gate.bboxHalfSize.y;
            int count = 0;
            for (const float distance : {depth * 0.5f, depth + 0.3f, depth + 0.8f, depth + 1.5f, depth + 3.0f}) {
                const glm::vec3 point(gate.bboxCenter.x, gate.bboxCenter.y + side * distance, gate.bboxCenter.z);
                count += room->contains(placement.position + placement.rotation * point) ? 1 : 0;
            }
            return count;
        };
        for (size_t index = 0; index < scene.gates.size(); ++index) {
            const Json::Gate& gate = scene.gates[index];
            BrickEntity entity{ids.take(gate.id, "gate:" + std::to_string(index)), GATES_FOLDER,
                displayName(gate.name, "Gate " + std::to_string(index + 1)), moduleFactory("zgateentity", scene.game),
                moduleBlueprint("zgateentity", scene.game)};
            entity.properties = {transformProperty(placementOf(gate.position, gate.rotation)),
                vectorProperty(
                    "m_vPortalSize", glm::vec3(gate.bboxHalfSize.x, gate.bboxHalfSize.y, gate.bboxHalfSize.z) * 2.0f),
                referenceProperty("m_eidParent", ROOT_ID, true)};
            const auto roomOf = [&](const Json::Gate::Side& side, const float direction) -> std::string {
                if (const BrickRoom* room = roomById(side.room, {gate.position.x, gate.position.y, gate.position.z})) {
                    return room->id;
                }
                return isKnt ? std::string() : roomBeside(gate, direction);
            };
            Json::Gate::Side leftSide = gate.left;
            Json::Gate::Side rightSide = gate.right;
            std::string left = roomOf(leftSide, 1.0f);
            std::string right = roomOf(rightSide, -1.0f);
            // HITMAN 3 doesn't see through a gate whose left room is on its -y side. First Light has many.
            if (scene.turnGates &&
                roomOnSide(gate, left, -1.0f) + roomOnSide(gate, right, 1.0f) >
                    roomOnSide(gate, left, 1.0f) + roomOnSide(gate, right, -1.0f)) {
                std::swap(left, right);
                std::swap(leftSide, rightSide);
            }
            if (!left.empty() && !right.empty() && left != right) {
                entity.properties.push_back(referenceProperty("m_RoomLeft", left, true));
                entity.properties.push_back(referenceProperty("m_RoomRight", right, true));
            } else {
                ++gatesWithoutRooms;
            }
            const auto addFade = [&entity](const std::string& name, const Json::Gate::Side& side) {
                entity.properties.push_back({"m_v" + name + "FadeAngles", "SVector2",
                    R"({"x":)" + number(side.fadeAngleMin) + R"(,"y":)" + number(side.fadeAngleMax) + "}"});
                entity.properties.push_back(floatProperty("m_f" + name + "FadeLength", side.fadeLength));
                entity.properties.push_back(floatProperty("m_f" + name + "FadeStart", side.fadeStart));
            };
            addFade("Left", leftSide);
            addFade("Right", rightSide);
            if (gate.disableCulling) {
                entity.properties.push_back(boolProperty("m_bDisableCulling", true));
            }
            entity.extra = R"(,"subsets":{"Gates":[")" + std::string(ROOT_ID) + R"("]})";
            entities.push_back(std::move(entity));
        }
        if (gatesWithoutRooms > 0) {
            result.warnings.push_back("NavKit couldn't tell the rooms on either side of " +
                std::to_string(gatesWithoutRooms) + " of the scene's " + std::to_string(scene.gates.size()) +
                " gates: set their m_RoomLeft and m_RoomRight in the brick.");
        }

        // Volumes. An AI area's volumes go under it.
        std::map<std::string, std::string> volumeIds; // by the scene's ID
        std::map<std::string, std::string> volumeParents; // the AI area of a volume, by its scene ID
        std::map<std::string, std::string> areaIds; // AI areas and their worlds, by the scene's ID
        for (size_t index = 0; index < scene.aiAreaWorlds.size(); ++index) {
            const Json::AiAreaWorld& world = scene.aiAreaWorlds[index];
            const std::string id = ids.take(world.id, "aiareaworld:" + std::to_string(index));
            areaIds[lower(world.id)] = id;
            entities.push_back({id, AI_AREAS_FOLDER, displayName(world.name, "AI Area World"),
                moduleFactory("zaiareaworldentity", scene.game), moduleBlueprint("zaiareaworldentity", scene.game)});
        }
        std::vector<std::string> aiAreaIds;
        for (size_t index = 0; index < scene.aiAreas.size(); ++index) {
            const Json::AiArea& area = scene.aiAreas[index];
            const std::string id = ids.take(area.id, "aiarea:" + std::to_string(index));
            areaIds[lower(area.id)] = id;
            aiAreaIds.push_back(id);
            for (const std::string& volumeName : area.areaVolumeNames) {
                if (const std::string volumeId = idInName(volumeName); !volumeId.empty()) {
                    volumeParents.emplace(volumeId, id);
                }
            }
        }
        const auto volumeParent = [&](const std::string& sceneId) {
            const auto parent = volumeParents.find(lower(sceneId));
            return parent != volumeParents.end() ? parent->second : std::string(LEVEL_VOLUMES_FOLDER);
        };
        for (size_t index = 0; index < scene.volumeBoxes.size(); ++index) {
            const Json::Entity& box = scene.volumeBoxes[index];
            const std::string id = ids.take(box.id, "volumebox:" + std::to_string(index));
            volumeIds[lower(box.id)] = id;
            BrickEntity entity{id, volumeParent(box.id), displayName(box.name, "Volume Box"),
                moduleFactory("zboxvolumeentity", scene.game), moduleBlueprint("zboxvolumeentity", scene.game)};
            entity.properties = {transformProperty(placementOf(box.position, box.rotation)),
                vectorProperty("m_vGlobalSize", box.scale.data), referenceProperty("m_eidParent", ROOT_ID, true)};
            entities.push_back(std::move(entity));
        }
        for (size_t index = 0; index < scene.volumeSpheres.size(); ++index) {
            const Json::VolumeSphere& sphere = scene.volumeSpheres[index];
            const std::string id = ids.take(sphere.id, "volumesphere:" + std::to_string(index));
            volumeIds[lower(sphere.id)] = id;
            BrickEntity entity{id, volumeParent(sphere.id), displayName(sphere.name, "Volume Sphere"),
                moduleFactory("zspherevolumeentity", scene.game), moduleBlueprint("zspherevolumeentity", scene.game)};
            entity.properties = {transformProperty(placementOf(sphere.position, sphere.rotation)),
                floatProperty("m_fRadius", sphere.radius.data), referenceProperty("m_eidParent", ROOT_ID, true)};
            entities.push_back(std::move(entity));
        }

        // AI areas, under the area or world they are part of.
        for (size_t index = 0; index < scene.aiAreas.size(); ++index) {
            const Json::AiArea& area = scene.aiAreas[index];
            const auto parent = areaIds.find(lower(area.parent.data.id));
            const bool hasParent = area.parent.hasData && parent != areaIds.end() && parent->second != aiAreaIds[index];
            BrickEntity entity{aiAreaIds[index], hasParent ? parent->second : std::string(AI_AREAS_FOLDER),
                displayName(area.name, "AI Area"), moduleFactory("zaiareaentity", scene.game),
                moduleBlueprint("zaiareaentity", scene.game)};
            std::vector<std::string> volumes;
            for (const std::string& volumeName : area.areaVolumeNames) {
                if (const auto volume = volumeIds.find(idInName(volumeName)); volume != volumeIds.end()) {
                    volumes.push_back(volume->second);
                }
            }
            if (!volumes.empty()) {
                Property property = referencesProperty("m_aAreaVolumes", volumes);
                property.postInit = false;
                entity.properties.push_back(std::move(property));
            }
            if (hasParent) {
                entity.properties.push_back(referenceProperty("m_rParentArea", parent->second, true));
            }
            entities.push_back(std::move(entity));
        }

        // Pathfinding: the boxes and seed points that the navmesh was built with, and the navmesh.
        std::vector<Json::PfBox> pfBoxes;
        if (scene.includeBox && isIncludeBox(*scene.includeBox)) {
            pfBoxes.push_back(*scene.includeBox);
        }
        pfBoxes.insert(pfBoxes.end(), scene.exclusionBoxes.begin(), scene.exclusionBoxes.end());
        for (size_t index = 0; index < pfBoxes.size(); ++index) {
            const Json::PfBox& box = pfBoxes[index];
            BrickEntity entity{ids.take(box.id, "pfbox:" + std::to_string(index)), PATHFINDING_FOLDER,
                displayName(box.name, "PF Box"), moduleFactory("zpfboxentity", scene.game),
                moduleBlueprint("zpfboxentity", scene.game)};
            entity.properties = {transformProperty(placementOf(box.pos, box.rotation)),
                {"m_eType", "EPathFinderBoxType", quoted(box.type.data)}, vectorProperty("m_vGlobalSize", box.scale),
                referenceProperty("m_eidParent", ROOT_ID)};
            entities.push_back(std::move(entity));
        }
        for (size_t index = 0; index < scene.pfSeedPoints.size(); ++index) {
            const Json::PfSeedPoint& seedPoint = scene.pfSeedPoints[index];
            BrickEntity entity{ids.take(seedPoint.id, "pfseedpoint:" + std::to_string(index)), PATHFINDING_FOLDER,
                displayName(seedPoint.name, "PF Seed Point"), moduleFactory("zpfseedpoint", scene.game),
                moduleBlueprint("zpfseedpoint", scene.game)};
            entity.properties = {transformProperty(placementOf(seedPoint.pos, seedPoint.rotation)),
                referenceProperty("m_eidParent", ROOT_ID, true)};
            entities.push_back(std::move(entity));
        }
        if (!resources.navp.empty()) {
            BrickEntity entity{ids.take({}, "pathfinderconfiguration"), PATHFINDING_FOLDER, "PathfinderConfiguration",
                moduleFactory("zpathfinderconfiguration", scene.game),
                moduleBlueprint("zpathfinderconfiguration", scene.game)};
            entity.properties = {resourceProperty("m_NavpowerResourceID", resources.navp)};
            entities.push_back(std::move(entity));
        }
        if (!resources.airg.empty() && isKnt) {
            result.warnings.push_back("007 First Light has no AI reasoning grids, so the AIRG is not in the brick.");
        } else if (!resources.airg.empty()) {
            BrickEntity entity{ids.take({}, "reasoninggrid"), REASONING_GRID_FOLDER, "AI Reasoning Grid",
                moduleFactory("zreasoninggridconfigentity", scene.game),
                moduleBlueprint("zreasoninggridconfigentity", scene.game)};
            entity.properties = {resourceProperty("m_pGrid", resources.airg)};
            entities.push_back(std::move(entity));
        } else if (!isKnt && !scene.npcs.empty()) {
            result.warnings.push_back("The brick has NPCs but no AI reasoning grid, which NPCs need to react to 47: "
                                      "build an AIRG before exporting.");
        }

        // Crowds, with their crowd maps. The actors and flows of a HITMAN 3 scene's are for the brick's author to add;
        // a Hitman: Absolution scene says who is in its crowds.
        const auto useOfGame = [&result](const std::string& resource) {
            if (std::ranges::find(result.gameResources, resource) == result.gameResources.end()) {
                result.gameResources.push_back(resource);
            }
        };
        const auto addFromTemplate = [&](const std::string& key, const std::string& name, const std::string& path,
                                         std::vector<Property> properties) {
            BrickEntity entity{ids.take({}, key), NPCS_FOLDER, name, path + ".pc_entitytype",
                path + ".pc_entityblueprint", std::move(properties)};
            useOfGame(entity.factory);
            useOfGame(entity.blueprint);
            entities.push_back(std::move(entity));
            return entities.back().id;
        };
        // The entity with the animations of a crowd's men or women. HITMAN crashes when two crowds share one.
        const auto addAnimations = [&](const std::string& crowdKey, const std::string& crowdName,
                                       const CrowdAnimations& animations) {
            const std::string key = crowdKey + ":animations:" + animations.name;
            const std::string who = crowdName + " " + animations.name;
            const std::string base = addFromTemplate(key + ":base", who + " Animations", animations.base, {});
            const std::string activities =
                addFromTemplate(key + ":activities", who + " Activities", animations.activities, {});
            BrickEntity entity{ids.take({}, key), NPCS_FOLDER, who,
                moduleFactory("zanimationlibrarycomposite", scene.game),
                moduleBlueprint("zanimationlibrarycomposite", scene.game)};
            entity.properties = {
                {"m_libraries", "TArray<SEntityTemplateReference>",
                    "[" + quoted(base) + R"(,{"ref":)" + quoted(activities) + R"(,"exposedEntity":"m_aAnimations"}])"},
                resourceProperty("m_rigResourceID", CROWD_RIG)};
            useOfGame(CROWD_RIG);
            entities.push_back(std::move(entity));
            return entities.back().id;
        };
        const auto populate = [&](const Json::Crowd& crowd, BrickEntity& entity) {
            const std::string key = "crowd:" + entity.id;
            useOfGame(entity.factory);
            useOfGame(entity.blueprint);
            std::vector<std::string> actors;
            const size_t men = menInCrowd(crowd);
            const size_t women = std::min(CROWD_CHARACTER_COUNT - men, std::size(CROWD_WOMEN));
            const auto addActors = [&](const char* const* characters, const size_t count, const CrowdAnimations& how) {
                if (count == 0) {
                    return;
                }
                const std::string animations = addAnimations(key, entity.name, how);
                for (size_t index = 0; index < count; ++index) {
                    const std::string character = characters[index];
                    actors.push_back(addFromTemplate(key + ":" + character, entity.name + " " + character,
                        CROWD_CHARACTERS + character + ".entitytemplate]",
                        {referenceProperty("m_animationLibrary", animations)}));
                }
            };
            addActors(CROWD_MEN, men, MEN_ANIMATIONS);
            addActors(CROWD_WOMEN, women, WOMEN_ANIMATIONS);
            entity.properties.push_back(referencesProperty("m_aActorTemplates", actors, false));

            std::vector<std::string> groups;
            for (size_t index = 0; index < crowd.groupBoxes.size(); ++index) {
                const Json::CrowdGroupBox& group = crowd.groupBoxes[index];
                const std::string path = CROWD_GROUP_TEMPLATE;
                BrickEntity box{ids.take(group.id, key + ":group:" + std::to_string(index)), NPCS_FOLDER,
                    displayName(group.name, "Crowd Group"), path + ".pc_entitytype", path + ".pc_entityblueprint"};
                box.properties = {transformProperty(placementOf(group.position, group.rotation)),
                    vectorProperty("m_vGlobalSize", group.scale.data),
                    {"m_nGroupSize", "uint32", std::to_string(std::max(group.groupSize, 0))},
                    floatProperty("m_nIdleRatio", crowd.idleRate), referenceProperty("m_eidParent", ROOT_ID, true)};
                useOfGame(box.factory);
                useOfGame(box.blueprint);
                groups.push_back(box.id);
                entities.push_back(std::move(box));
            }
            entity.properties.push_back(referencesProperty("m_aCrowdGroupBoxes", groups, false));

            std::vector<std::string> teleports;
            for (size_t index = 0; index < crowd.teleports.size(); ++index) {
                const Json::CrowdTeleport& teleport = crowd.teleports[index];
                const std::string teleportKey = key + ":teleport:" + std::to_string(index);
                BrickEntity exit{ids.take(teleport.id, teleportKey), NPCS_FOLDER,
                    displayName(teleport.name, "Crowd Teleport"), moduleFactory("zcrowdteleportentity", scene.game),
                    moduleBlueprint("zcrowdteleportentity", scene.game)};
                for (const auto& [property, zone] :
                    {std::pair{"m_rExitZone", &teleport.exitZone}, {"m_rEnterZone", &teleport.enterZone}}) {
                    if (!*zone) {
                        continue;
                    }
                    const Json::Entity& place = **zone;
                    BrickEntity box{ids.take(place.id, teleportKey + ":" + property), exit.id,
                        displayName(place.name, "Crowd Teleport Zone"), moduleFactory("zboxvolumeentity", scene.game),
                        moduleBlueprint("zboxvolumeentity", scene.game)};
                    box.properties = {transformProperty(placementOf(place.position, place.rotation)),
                        vectorProperty("m_vGlobalSize", place.scale.data),
                        referenceProperty("m_eidParent", ROOT_ID, true)};
                    exit.properties.push_back(referenceProperty(property, box.id));
                    entities.push_back(std::move(box));
                }
                exit.properties.push_back({"m_eExitActionAmbient", "TeleportActionType",
                    quoted(Json::teleportActionName(teleport.exitActionAmbient))});
                exit.properties.push_back({"m_eExitActionScared", "TeleportActionType",
                    quoted(Json::teleportActionName(teleport.exitActionScared))});
                teleports.push_back(exit.id);
                entities.push_back(std::move(exit));
            }
            if (!teleports.empty()) {
                entity.properties.push_back(referencesProperty("m_aCrowdTeleports", teleports));
            }
            // The room that its people are drawn in.
            if (outsideRoom) {
                BrickEntity proxy{ids.take({}, key + ":room"), NPCS_FOLDER, entity.name + " Room",
                    moduleFactory("zroomproxyentity", scene.game), moduleBlueprint("zroomproxyentity", scene.game)};
                proxy.properties = {referencesProperty("m_Clients", {entity.id}),
                    referenceProperty("m_TargetRoom", outsideRoom->id), referenceProperty("m_eidParent", ROOT_ID)};
                entities.push_back(std::move(proxy));
            }
        };
        bool crowdsWithoutActors = false;
        if (isKnt && !scene.crowds.empty()) {
            result.warnings.push_back(
                "NavKit doesn't know 007 First Light's crowd template, so the crowds are not in the brick.");
        }
        for (size_t index = 0; index < (isKnt ? 0 : scene.crowds.size()); ++index) {
            const Json::Crowd& crowd = scene.crowds[index];
            BrickEntity entity{ids.take(crowd.id, "crowd:" + std::to_string(index)), NPCS_FOLDER,
                displayName(crowd.name, "Crowd"), std::string(CROWD_TEMPLATE) + ".pc_entitytype",
                std::string(CROWD_TEMPLATE) + ".pc_entityblueprint"};
            entity.properties = {transformProperty(placementOf(crowd.transform)),
                vectorProperty("m_vGlobalSize", crowd.globalSize), floatProperty("m_nGridCellSize", crowd.cellSize)};
            if (index < resources.crowdMaps.size() && !resources.crowdMaps[index].empty()) {
                entity.properties.push_back(resourceProperty("m_pCrowdMapResource", resources.crowdMaps[index]));
            }
            entity.properties.push_back(referenceProperty("m_eidParent", ROOT_ID));
            if (crowd.crowdSize) {
                populate(crowd, entity);
            } else {
                crowdsWithoutActors = true;
            }
            entities.push_back(std::move(entity));
        }
        if (crowdsWithoutActors) {
            result.warnings.push_back(
                "The crowds have no actors: add actor templates to m_aActorTemplates of each crowd in the brick.");
        }

        // Voxel spaces, with their VOXLs.
        if (isKnt && !scene.voxelSpaces.empty()) {
            result.warnings.push_back("007 First Light has no voxel spaces, so they are not in the brick.");
        }
        for (size_t index = 0; index < (isKnt ? 0 : scene.voxelSpaces.size()); ++index) {
            const Json::VoxelSpace& voxelSpace = scene.voxelSpaces[index];
            BrickEntity entity{ids.take(voxelSpace.id, "voxelspace:" + std::to_string(index)), AI_FOLDER,
                displayName(voxelSpace.name, "Voxel Space"), VOXEL_SPACE_FACTORY, VOXEL_SPACE_BLUEPRINT};
            entity.properties = {transformProperty(placementOf(voxelSpace.transform)),
                vectorProperty("m_vGlobalSize", voxelSpace.globalSize)};
            if (index < resources.voxelData.size() && !resources.voxelData[index].empty()) {
                entity.properties.push_back(resourceProperty("m_pVoxelDataResource", resources.voxelData[index]));
            }
            entity.properties.push_back(referenceProperty("m_eidParent", ROOT_ID));
            entities.push_back(std::move(entity));
        }

        // Scatters, each with its materials and their meshes.
        const std::string scattersFolder =
            scene.scatters.empty() ? std::string() : folder(ENVIRONMENT_FOLDER, "Scatters");
        for (size_t index = 0; index < scene.scatters.size(); ++index) {
            const Json::Scatter& scatter = scene.scatters[index];
            const std::string salt = "scatter:" + std::to_string(index);
            const std::string containerId = ids.take(scatter.id, salt);
            const std::string scatterName = displayName(scatter.name, "Scatter");
            std::vector<std::string> materialIds;
            for (size_t materialIndex = 0; materialIndex < scatter.materials.size(); ++materialIndex) {
                const Json::ScatterMaterial& material = scatter.materials[materialIndex];
                const std::string materialSalt = salt + ":material:" + std::to_string(materialIndex);
                const std::string materialId = ids.take({}, materialSalt);
                materialIds.push_back(materialId);
                std::vector<std::string> primitiveIds;
                for (size_t primitiveIndex = 0; primitiveIndex < material.primitives.size(); ++primitiveIndex) {
                    const Json::ScatterPrimitive& primitive = material.primitives[primitiveIndex];
                    const std::string primitiveId =
                        ids.take({}, materialSalt + ":primitive:" + std::to_string(primitiveIndex));
                    primitiveIds.push_back(primitiveId);
                    BrickEntity entity{primitiveId, containerId,
                        scatterName + " Primitive " + std::to_string(primitiveIndex + 1),
                        moduleFactory("zscattermaterialprimitiveentity", scene.game),
                        moduleBlueprint("zscattermaterialprimitiveentity", scene.game)};
                    entity.properties = {resourceProperty("Primitive", primitive.prim),
                        floatProperty("m_fMinSize", primitive.minSize), floatProperty("m_fMaxSize", primitive.maxSize),
                        floatProperty("m_fWeight", primitive.weight),
                        vectorProperty("m_vBaseRotation", primitive.baseRotation),
                        vectorProperty("m_vRandomRotation", primitive.randomRotation)};
                    entities.push_back(std::move(entity));
                }
                BrickEntity entity{materialId, containerId,
                    scatterName + " Material " + std::to_string(materialIndex + 1),
                    moduleFactory("zscattermaterialentity", scene.game),
                    moduleBlueprint("zscattermaterialentity", scene.game)};
                entity.properties = {boolProperty("m_bCastShadows", true), boolProperty("m_bBend", material.bend),
                    floatProperty("m_fBendContraint", material.bendConstraint),
                    floatProperty("m_fDensity", material.density),
                    floatProperty("m_fCutoffDistance", material.cutoffDistance),
                    floatProperty("m_fScaleBeginDistance", material.scaleBeginDistance),
                    floatProperty("m_fSurfaceAdherence", material.surfaceAdherence),
                    referencesProperty("m_MaterialPrimitives", primitiveIds)};
                entities.push_back(std::move(entity));
            }
            BrickEntity entity{containerId, scattersFolder, scatterName,
                moduleFactory("zscattercontainerentity", scene.game),
                moduleBlueprint("zscattercontainerentity", scene.game)};
            entity.properties = {transformProperty(placementOf(scatter.transform)),
                vectorProperty("m_vSize", scatter.halfSize), {"m_nRandomSeed", "uint32", std::to_string(scatter.seed)}};
            if (index < resources.scatterData.size() && !resources.scatterData[index].empty()) {
                entity.properties.push_back(resourceProperty("m_ScatterData", resources.scatterData[index]));
            }
            entity.properties.push_back(referencesProperty("Materials", materialIds));
            entity.properties.push_back(referenceProperty("m_eidParent", ROOT_ID, true));
            entities.push_back(std::move(entity));
        }

        // NPCs, dressed by the outfit bricks that the brick loads.
        for (size_t index = 0; index < (isKnt ? 0 : scene.npcs.size()); ++index) {
            const Npc& npc = scene.npcs[index];
            BrickEntity entity{ids.take(npc.id, "npc:" + std::to_string(index)), NPCS_FOLDER,
                displayName(npc.name, displayName(npc.actorName, "NPC " + std::to_string(index + 1))),
                assemblyTemplate(NPC_TEMPLATE, "pc_entitytype"), assemblyTemplate(NPC_TEMPLATE, "pc_entityblueprint")};
            entity.properties = {transformProperty(placementOf(npc.transform)),
                guidProperty("RepositoryId", npc.repositoryId), {"m_sActorName", "ZString", quoted(npc.actorName)},
                guidProperty("m_OutfitRepositoryID", npc.outfit),
                {"m_nOutfitVariation", "int32", std::to_string(npc.variation)},
                {"m_nOutfitCharset", "int32", std::to_string(npc.charset)},
                {"m_eRequiredVoiceVariation", "EActorVoiceVariation", quoted("eAVV_Undefined")},
                referencesProperty("m_InventoryItemKeys", {}, false), referencesProperty("m_aEnforcedOutfits", {}),
                referenceProperty("m_eidParent", ROOT_ID, true)};
            entity.extra = R"(,"subsets":{"AudioEmitters":[")" + std::string(ROOT_ID) + R"("],"Replicable":[")" +
                std::string(ROOT_ID) + R"("]})";
            const std::string npcId = entity.id;
            entities.push_back(std::move(entity));
            ++result.npcCount;

            // What they do is a drama: a situation with a role that they have, and a screenplay that starts the first
            // act. Each act starts the next one when its time is over.
            const auto routine = std::ranges::find_if(scene.routines, [&npc](const GlacierActs::Routine& one) {
                return !npc.id.empty() && lower(one.person) == lower(npc.id);
            });
            if (routine == scene.routines.end()) {
                continue;
            }
            std::vector<std::pair<const GlacierActs::Stop*, std::string>> stops;
            for (const GlacierActs::Stop& stop : routine->stops) {
                std::string path = stop.templatePath;
                if (const auto made = resources.acts.find(stop.source); path.empty() && made != resources.acts.end()) {
                    path = made->second;
                }
                if (!path.empty()) {
                    stops.emplace_back(&stop, path);
                }
            }
            if (stops.empty()) {
                continue;
            }
            const auto take = [&](const std::string& what) { return ids.take({}, what + ":" + npcId); };
            const std::string situationId = take("situation");
            const std::string roleId = take("role");
            const std::string screenplayId = take("screenplay");
            std::vector<std::string> actIds;
            for (size_t act = 0; act < stops.size(); ++act) {
                actIds.push_back(take("act" + std::to_string(act)));
            }
            const auto dramaEntity = [&](const std::string& id, const std::string& parent,
                                         const std::string& entityName, const char* path,
                                         std::vector<Property> properties, std::string extra) {
                entities.push_back({id, parent, entityName, assemblyTemplate(path, "pc_entitytype"),
                    assemblyTemplate(path, "pc_entityblueprint"), std::move(properties), std::move(extra)});
            };
            dramaEntity(situationId, NPCS_FOLDER, displayName(npc.actorName, npc.name) + " " + routine->name,
                DRAMA_SITUATION_TEMPLATE,
                {referenceProperty("m_rDrama", screenplayId), referencesProperty("m_aActors", {npcId}, false)},
                R"(,"propertyAliases":{"m_aActors":[{"originalProperty":"m_aActors","originalEntity":)" +
                    quoted(roleId) + "}]}");
            dramaEntity(roleId, situationId, "Role", DRAMA_ROLE_TEMPLATE,
                {referencesProperty("m_aActors", {npcId}, false)}, {});
            dramaEntity(screenplayId, situationId, "Screenplay", DRAMA_SCREENPLAY_TEMPLATE,
                {referencesProperty("Roles", {roleId})},
                R"(,"events":{"OnStart":{"Start":[)" + quoted(std::as_const(actIds).front()) + "]}}");
            for (size_t act = 0; act < stops.size(); ++act) {
                const auto& [stop, path] = stops[act];
                const bool isLast = stops.size() == 1 || stop->seconds < 0.0f;
                dramaEntity(actIds[act], situationId, displayName(stop->name, "Act"), path.c_str(),
                    {transformProperty(placementOf(stop->transform)),
                        floatProperty("m_fActTimeout", isLast ? -1.0f : stop->seconds),
                        boolProperty("m_bAlignPosition", true),
                        {"m_AlignRotation", "ZActBehaviorEntity.ERotationAlignment",
                            quoted(stop->alignRotation ? "RA_EXACT" : "RA_NONE")},
                        referenceProperty("m_pActor", roleId, true), referenceProperty("m_eidParent", ROOT_ID, true)},
                    isLast ? std::string()
                           : R"(,"events":{"OnActTimeout":{"Start":[)" +
                            quoted(std::as_const(actIds)[(act + 1) % actIds.size()]) + "]}}");
            }
            ++result.routineCount;
        }
        if (isKnt && !scene.npcs.empty()) {
            result.warnings.push_back(
                "NavKit doesn't know 007 First Light's NPC template, so its NPCs are not in the brick.");
        }

        // What a HITMAN 3 scene needs to be played, as the Custom Scenes maps have it: 47 and where he starts, the
        // physics world, and light, sky and postfilters to see by. First Light's are not known to NavKit.
        std::vector<std::string> externalScenes;
        if (isKnt) {
            result.warnings.push_back("NavKit doesn't know 007 First Light's hero, physics or lighting templates, so "
                                      "the brick has none and can't be played as a scene on its own.");
        } else {
            externalScenes.assign(std::begin(HM3_ESSENTIAL_BRICKS), std::end(HM3_ESSENTIAL_BRICKS));
            if (!scene.npcs.empty()) {
                externalScenes.insert(
                    externalScenes.end(), resources.outfitBricks.begin(), resources.outfitBricks.end());
            }
            Placement start;
            if (const std::optional<Json::PfSeedPoint> sceneStart = heroStart(scene)) {
                start = placementOf(sceneStart->pos, sceneStart->rotation);
            } else if (!pfBoxes.empty() && isIncludeBox(pfBoxes.front())) {
                start.position = {pfBoxes.front().pos.x, pfBoxes.front().pos.y, pfBoxes.front().pos.z};
                result.warnings.push_back("The scene has no PF seed point, so 47 starts in the middle of its include "
                                          "box: move the hero spawn in the brick to where he can stand.");
            } else {
                start.position = (low + high) * 0.5f;
                result.warnings.push_back("The scene has no PF seed point, so 47 starts in the middle of the scene: "
                                          "move the hero spawn in the brick to where he can stand.");
            }
            BrickEntity hero{ids.take({}, "agent47"), HERO_FOLDER, "Agent47_Default",
                assemblyTemplate(AGENT47_TEMPLATE, "pc_entitytype"),
                assemblyTemplate(AGENT47_TEMPLATE, "pc_entityblueprint")};
            hero.properties = {transformProperty(start), referenceProperty("m_eidParent", ROOT_ID, true)};
            entities.push_back(std::move(hero));
            BrickEntity spawn{ids.take({}, "herospawn"), STARTING_LOCATIONS_FOLDER, "Default",
                assemblyTemplate(HERO_SPAWN_TEMPLATE, "pc_entitytype"),
                assemblyTemplate(HERO_SPAWN_TEMPLATE, "pc_entityblueprint")};
            spawn.properties = {transformProperty(start), boolProperty("m_bDefaultHeroSpawn", true)};
            if (scene.mission) {
                spawn.properties.push_back(guidProperty("m_sId", scene.mission->entranceId));
                spawn.properties.push_back(referenceProperty("m_eidParent", ROOT_ID, true));
            }
            entities.push_back(std::move(spawn));
            if (scene.mission) {
                for (size_t index = 0; index < scene.mission->exits.size(); ++index) {
                    const Exit& way = scene.mission->exits[index];
                    BrickEntity exit{ids.take({}, "exit" + (index == 0 ? "" : ":" + std::to_string(index))),
                        EXITS_FOLDER, displayName(way.name, "Exit"), assemblyTemplate(EXIT_TEMPLATE, "pc_entitytype"),
                        assemblyTemplate(EXIT_TEMPLATE, "pc_entityblueprint")};
                    // The game opens it once the objectives are met.
                    exit.properties = {transformProperty(placementOf(way.transform)), guidProperty("m_sId", way.id),
                        boolProperty("Show3dExitSpatial", true),
                        // There may be something in the way of standing right in front of it.
                        boolProperty("m_bCanBeOperatedFromAnyAngle", true),
                        transformProperty({glm::mat3(1.0f), {0.0f, 0.0f, 1.62f}}, "m_mTransformexiticon"),
                        referenceProperty("m_eidParent", ROOT_ID, true)};
                    entities.push_back(std::move(exit));
                }
                BrickEntity map{ids.take({}, "menumap"), MAPS_FOLDER, "MenuMap",
                    assemblyTemplate(MENU_MAP_TEMPLATE, "pc_entitytype"),
                    assemblyTemplate(MENU_MAP_TEMPLATE, "pc_entityblueprint")};
                map.properties = {resourceProperty("m_pMetaDataResource", scene.mission->planningContract)};
                entities.push_back(std::move(map));
            }

            const std::string worldBoundsId = ids.take({}, "worldbounds");
            BrickEntity worldBounds{worldBoundsId, PHYSICS_FOLDER, "VolumeBox_WorldBounds",
                moduleFactory("zboxvolumeentity", scene.game), moduleBlueprint("zboxvolumeentity", scene.game)};
            Placement boundsPlacement;
            boundsPlacement.position = (low + high) * 0.5f;
            worldBounds.properties = {transformProperty(boundsPlacement), vectorProperty("m_vGlobalSize", high - low),
                referenceProperty("m_eidParent", ROOT_ID, true)};
            entities.push_back(std::move(worldBounds));
            BrickEntity physicsWorld{ids.take({}, "physicsworld"), PHYSICS_FOLDER, "FX_Logic_PhysicsWorld",
                assemblyTemplate(PHYSICS_WORLD_TEMPLATE, "pc_entitytype"),
                assemblyTemplate(PHYSICS_WORLD_TEMPLATE, "pc_entityblueprint")};
            physicsWorld.properties = {referenceProperty("m_WorldBounds", worldBoundsId)};
            entities.push_back(std::move(physicsWorld));

            // The light of the Custom Scenes blank slate: a clear sky, with the sun high in the south-west. Hitman:
            // Absolution's scenes have the colors of their own, but HITMAN 3's strengths.
            const bool hasOwnLight = scene.postfilter || scene.globalLight;
            const Json::Light* ownSun = hasOwnLight ? GlacierLighting::sunOf(scene.lights) : nullptr;
            const float sunHeight = ownSun ? ownSun->transform.z.z : 1.0f; // the sine of its angle above the horizon
            const auto ownColor = [&scene](const char* property, const char* otherwise) {
                const auto values = scene.globalLight ? scene.globalLight->property(property) : std::nullopt;
                if (!values || values->size() < 3) {
                    return std::string(otherwise);
                }
                // Their light has more color than they have as they are shown.
                const float brightest = std::max({(*values)[0], (*values)[1], (*values)[2], 0.001f});
                const auto channel = [&](const size_t index) {
                    return (*values)[index] / brightest * (*values)[index] / brightest;
                };
                return hexColor({channel(0), channel(1), channel(2)});
            };
            // Where people are, for whether the sun gets there.
            std::vector<Json::Vec3> places{{start.position.x, start.position.y, start.position.z + 1.0f}};
            for (const Npc& npc : scene.npcs) {
                const Json::Vec3& at = npc.transform.t;
                places.push_back({at.x, at.y, at.z + 1.0f});
            }
            const bool isSunny = !hasOwnLight || (ownSun && GlacierLighting::sunReaches(scene.lights, *ownSun, places));
            // What the sky lights, from the front and from the back. These look like the same places do in Hitman:
            // Absolution, which has cold shadows and bright lamps.
            // Without a sun, it is night or indoors: the sky's light, which HITMAN 3 has no shadows of, would shine
            // through the roofs, and Hitman: Absolution's exposure adapts to the lamps.
            const bool isDark = hasOwnLight && ownSun == nullptr;
            const float skyScale = !hasOwnLight ? 1.0f : isDark ? 0.05f : sunHeight < 0.3f ? 1.2f : 1.0f;
            const float backScale = !hasOwnLight || isDark ? skyScale : skyScale * 0.25f;
            const float exposureLuminance = scene.exposureLuminance * (isDark ? 1.0f / 3.0f : 1.0f);
            const bool lightsFade = hasOwnLight && scene.lights.size() > MOST_LIGHTS;
            const auto addFade = [lightsFade](BrickEntity& light, const float reach) {
                if (lightsFade) {
                    const float distance = lightFadeDistance(reach);
                    light.properties.push_back(boolProperty("m_bEnableLightFade", true));
                    light.properties.push_back(floatProperty("m_fLightFadeDistance", distance));
                    light.properties.push_back(floatProperty("m_fLightFadeLength", distance * 0.25f));
                }
            };
            const float lampScale = hasOwnLight ? 8.0f : 1.0f;
            const std::string lightRoom = outsideRoom ? outsideRoom->id : std::string(ROOT_ID);
            BrickEntity atmosphere{ids.take({}, "atmosphere"), LIGHTING_FOLDER, "RenderAtmosphericScattering",
                moduleFactory("zrenderatmosphericscatteringentity", scene.game),
                moduleBlueprint("zrenderatmosphericscatteringentity", scene.game)};
            atmosphere.properties = {floatProperty("m_fHeightAboveSeaLevel", 200.0f),
                floatProperty("m_fSunIntensityScale", 100000.0f), floatProperty("m_fSunRadiusScale", 1.0f),
                floatProperty("m_fRayleighHeightScale", 3000.0f), {"m_RayleighColor", "SColorRGB", quoted("#4a95ff")},
                floatProperty("m_fInscatterIntensity", 1.0f), floatProperty("m_fMieAnisotropy", 0.69f),
                floatProperty("m_fMieHeightScale", 500.0f), referenceProperty("m_eidParent", lightRoom)};
            entities.push_back(std::move(atmosphere));
            BrickEntity globalLight{ids.take({}, "globallight"), LIGHTING_FOLDER, "GlobalLight",
                moduleFactory("zgloballightentity", scene.game), moduleBlueprint("zgloballightentity", scene.game)};
            globalLight.properties = {transformProperty({}),
                floatProperty("m_fGlobalLightFrontIntensity", 200.0f * skyScale),
                floatProperty("m_fGlobalLightBackIntensity", 100.0f * backScale),
                {"m_GlobalLightFrontColor", "SColorRGB", quoted(ownColor("m_AmbientColor", "#99dbff"))},
                {"m_GlobalLightBackColor", "SColorRGB", quoted(ownColor("m_BackColor", "#e6f5fc"))},
                floatProperty("m_fGlobalLightPhong", 3.0f), referenceProperty("m_eidParent", lightRoom)};
            entities.push_back(std::move(globalLight));
            BrickEntity sun{ids.take({}, "sun"), LIGHTING_FOLDER, "Light_Sun",
                moduleFactory("zlightentity", scene.game), moduleBlueprint("zlightentity", scene.game)};
            Property sunTransform{"m_mTransform", "SMatrix43",
                R"({"rotation":{"x":55.27362,"y":6.20367,"z":-128.45647},"position":)" +
                    vector3((low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f, high.z) + "}"};
            if (ownSun) {
                Placement place = placementOf(ownSun->transform);
                place.position = {(low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f, high.z};
                sunTransform = transformProperty(place);
            }
            const float sunPower = isSunny ? scene.sunPower : 0.0f;
            sun.properties = {sunTransform, {"m_eLightType", "ILightEntity.ELightType", quoted("LT_DIRECTIONAL")},
                vectorProperty("m_vBoxSize", glm::max(high - low, glm::vec3(1000.0f))),
                boolProperty("m_bCastCSMShadows", true), boolProperty("m_bCastShadows", true),
                floatProperty("m_fDiffusePower", sunPower), boolProperty("m_bVisible", sunPower > 0.0f),
                {"m_diffuseColor", "SColorRGB", quoted(ownSun ? hexColor(ownSun->color) : "#ffffff")},
                referenceProperty("m_eidParent", lightRoom)};
            entities.push_back(std::move(sun));
            if (scene.fillLight) {
                // Directional lights without shadows.
                const auto addFill = [&](const std::string& roomId, const std::string& seed, const std::string& name,
                                         const std::string& rotation, const float power, const std::string& color) {
                    BrickEntity fill{ids.take({}, lower(name) + ":" + seed), LIGHTING_FOLDER, name,
                        moduleFactory("zlightentity", scene.game), moduleBlueprint("zlightentity", scene.game)};
                    fill.properties = {
                        {"m_mTransform", "SMatrix43",
                            R"({"rotation":)" + rotation + R"(,"position":)" + vector3(0.0f, 0.0f, 0.0f) + "}"},
                        {"m_eLightType", "ILightEntity.ELightType", quoted("LT_DIRECTIONAL")},
                        vectorProperty("m_vBoxSize", glm::max(high - low, glm::vec3(1000.0f)) * 2.0f),
                        boolProperty("m_bCastCSMShadows", false), boolProperty("m_bCastShadows", false),
                        floatProperty("m_fDiffusePower", power), boolProperty("m_bVisible", true),
                        {"m_diffuseColor", "SColorRGB", quoted(color)}, referenceProperty("m_eidParent", roomId)};
                    entities.push_back(std::move(fill));
                };
                // What the sky lights of the outside, where the sun's shadows would be black otherwise.
                const std::string skyColor = ownColor("m_AmbientColor", "#cfe4ff");
                addFill(lightRoom, "outside", "Light_SkyFill", R"({"x":55.27362,"y":0,"z":51.54353})", 80.0f * skyScale,
                    skyColor);
                addFill(lightRoom, "outside", "Light_SkyBackFill", R"({"x":80,"y":0,"z":-128.45647})",
                    40.0f * backScale, ownColor("m_BackColor", "#cfe4ff"));
                for (const auto& [sceneRoomId, room] : rooms) {
                    if (room.id == lightRoom) {
                        continue;
                    }
                    BrickEntity fillAmbient{ids.take({}, "fillambient:" + sceneRoomId), LIGHTING_FOLDER,
                        "GlobalLight_Fill", moduleFactory("zgloballightentity", scene.game),
                        moduleBlueprint("zgloballightentity", scene.game)};
                    fillAmbient.properties = {transformProperty({}),
                        floatProperty("m_fGlobalLightFrontIntensity", 200.0f),
                        floatProperty("m_fGlobalLightBackIntensity", 100.0f),
                        {"m_GlobalLightFrontColor", "SColorRGB", quoted("#fff4e6")},
                        {"m_GlobalLightBackColor", "SColorRGB", quoted("#e6f0ff")},
                        floatProperty("m_fGlobalLightPhong", 3.0f), referenceProperty("m_eidParent", room.id)};
                    entities.push_back(std::move(fillAmbient));
                    // From high in the south-west like the sun, but through the room's walls and ceiling.
                    // The second one is from the other side, for what the first leaves black.
                    addFill(room.id, sceneRoomId, "Light_Fill", R"({"x":55.27362,"y":6.20367,"z":-128.45647})", 150.0f,
                        "#fff4e6");
                    addFill(
                        room.id, sceneRoomId, "Light_BackFill", R"({"x":100,"y":0,"z":51.54353})", 50.0f, "#e6f0ff");
                }
            }
            // What comes in from the sky at a place, such as by a window or an alley.
            for (size_t index = 0; hasOwnLight && index < scene.lights.size(); ++index) {
                const Json::Light& light = scene.lights[index];
                if (!GlacierLighting::isLocalLight(light, isSunny ? ownSun : nullptr)) {
                    continue;
                }
                const float unit = ownSun ? scene.sunPower / ownSun->power : scene.sunPower / 6.0f;
                BrickEntity local{ids.take(light.id, "skylight:" + std::to_string(index)), LIGHTING_FOLDER,
                    displayName(light.name, "Light_Sky"), moduleFactory("zlightentity", scene.game),
                    moduleBlueprint("zlightentity", scene.game)};
                local.properties = {transformProperty(placementOf(light.transform)),
                    {"m_eLightType", "ILightEntity.ELightType", quoted("LT_DIRECTIONAL")},
                    vectorProperty("m_vBoxSize", glm::vec3(light.boxSize.x, light.boxSize.y, light.boxSize.z)),
                    boolProperty("m_bCastCSMShadows", false), boolProperty("m_bCastShadows", false),
                    floatProperty("m_fDiffusePower", std::min(light.power * unit, scene.sunPower)),
                    boolProperty("m_bVisible", true), {"m_diffuseColor", "SColorRGB", quoted(hexColor(light.color))},
                    referenceProperty("m_eidParent", lightRoom)};
                addFade(local, std::max({light.boxSize.x, light.boxSize.y, light.boxSize.z}));
                entities.push_back(std::move(local));
            }
            for (size_t index = 0; index < scene.lights.size(); ++index) {
                const Json::Light& light = scene.lights[index];
                const bool isSpot = light.lightType == "LT_SPOT" || light.lightType == "LT_SQUARESPOT";
                if (!light.visible || light.special || light.power <= 0.0f || light.range <= 0.0f ||
                    (!isSpot && light.lightType != "LT_OMNI" && light.lightType != "LT_CAPSULE")) {
                    continue;
                }
                const Placement world = placementOf(light.transform);
                const auto addLight = [&](const std::string& seed, const Placement& parent, const std::string& roomId) {
                    BrickEntity entity{ids.take(light.id, seed + std::to_string(index)), LIGHTING_FOLDER,
                        displayName(light.name, "Light " + std::to_string(index + 1)),
                        moduleFactory("zlightentity", scene.game), moduleBlueprint("zlightentity", scene.game)};
                    entity.properties = {transformProperty(relativeTo(parent, world)),
                        {"m_eLightType", "ILightEntity.ELightType", quoted(light.lightType)},
                        {"m_diffuseColor", "SColorRGB", quoted(hexColor(light.color))},
                        floatProperty("m_fDiffusePower", lampPower(light.power, light.range) * lampScale),
                        {"m_vNearAttenuation", "SVector2", R"({"x":0.01,"y":0.02})"},
                        {"m_vFarAttenuation", "SVector2",
                            R"({"x":)" + number(std::min(0.03f, light.range)) + R"(,"y":)" + number(light.range) + "}"},
                        // HITMAN 3 has too little room for the shadows of hundreds of lamps.
                        boolProperty("m_bCastShadows", false), boolProperty("m_bVisible", true),
                        referenceProperty("m_eidParent", roomId)};
                    if (isSpot) {
                        constexpr float halfRadiansPerDegree = 3.14159265f / 360.0f;
                        entity.properties.push_back({"m_vAngularAttenuation", "SVector2",
                            R"({"x":)" + number(light.coneInnerAngle * halfRadiansPerDegree) + R"(,"y":)" +
                                number(light.coneAngle * halfRadiansPerDegree) + "}"});
                        entity.properties.push_back(floatProperty("m_fAspectXByY", light.aspect));
                    } else if (light.lightType == "LT_CAPSULE") {
                        entity.properties.push_back(floatProperty("m_fCapsuleHeight", light.capsuleHeight));
                    }
                    addFade(entity, light.range);
                    entities.push_back(std::move(entity));
                };
                if (const RoomBox* room = roomAt(indoorRooms, world.position)) {
                    addLight("light:", room->placement, room->id);
                    continue;
                }
                addLight("light:", outsideRoom ? outsideRoom->placement : Placement{}, lightRoom);
                // A light only lights its own room, so a spotlight that shines into a room is in that one too.
                for (float distance = 0.25f; isSpot && distance < light.range; distance += 0.25f) {
                    if (const RoomBox* room =
                            roomAt(indoorRooms, world.position - glm::normalize(world.rotation[2]) * distance)) {
                        addLight("roomlight:", room->placement, room->id);
                        break;
                    }
                }
            }
            const char* skyTemplate = SKY_TEMPLATE;
            if (hasOwnLight) {
                skyTemplate = ownSun == nullptr ? NIGHT_SKY_TEMPLATE
                    : sunHeight < 0.3f          ? SUNSET_SKY_TEMPLATE
                                                : SKY_TEMPLATE;
            }
            BrickEntity sky{ids.take({}, "sky"), LIGHTING_FOLDER, "Sky", assemblyTemplate(skyTemplate, "pc_entitytype"),
                assemblyTemplate(skyTemplate, "pc_entityblueprint")};
            sky.properties = {
                transformProperty({}), boolProperty("m_bVisible", true), referenceProperty("m_eidParent", lightRoom)};
            entities.push_back(std::move(sky));
            BrickEntity postfilter{ids.take({}, "postfilter"), POSTFILTERS_FOLDER,
                "PostfilterParameters_Neutral_Default", moduleFactory("zrenderpostfilterparametersentity", scene.game),
                moduleBlueprint("zrenderpostfilterparametersentity", scene.game)};
            postfilter.properties = {boolProperty("m_bHDREnabled", true),
                boolProperty("m_bColorCorrectionEnabled", true), boolProperty("m_bHDRGlareEnabled", true),
                floatProperty("m_fHDRBrightPassThreshold", 1.0f), floatProperty("m_fHDRBloomScale", 0.2f),
                boolProperty("m_bSSAOEnabled", true),
                {"m_vHDRAdaptationLuminanceMinMax", "SVector2",
                    R"({"x":)" + number(exposureLuminance) + R"(,"y":)" + number(exposureLuminance) + "}"},
                {"m_vHDRAdaptationMiddleGrayMinMax", "SVector2",
                    hasOwnLight ? R"({"x":0.7,"y":0.7})" : R"({"x":0.5,"y":0.5})"},
                {"m_nParameterId", "int32", "0"}, resourceProperty("BillboardTexture", "002ECE146DEB1151"),
                resourceProperty("ColorCorrectionTextureHDR",
                    resources.colorTable.empty() ? GlacierLighting::DEFAULT_TABLE : resources.colorTable)};
            if (scene.postfilter) {
                addOwnEffects(postfilter.properties, *scene.postfilter);
            }
            for (size_t index = 0; index < scene.fogBoxes.size(); ++index) {
                const Json::FogBox& box = scene.fogBoxes[index];
                BrickEntity fog{ids.take(box.id, "fogbox:" + std::to_string(index)), LIGHTING_FOLDER,
                    displayName(box.name, "FogBox"), moduleFactory("zfogboxentity", scene.game),
                    moduleBlueprint("zfogboxentity", scene.game)};
                fog.properties = {transformProperty(placementOf(box.transform)),
                    vectorProperty("m_vGlobalSize", box.size),
                    vectorProperty("m_vFadeDistancePositive", box.fadePositive),
                    vectorProperty("m_vFadeDistanceNegative", box.fadeNegative),
                    boolProperty("m_bIsNegativeFogBox", box.isNegative), referenceProperty("m_eidParent", lightRoom)};
                entities.push_back(std::move(fog));
            }
            entities.push_back(std::move(postfilter));
            BrickEntity postfilterController{ids.take({}, "postfiltercontroller"), POSTFILTERS_FOLDER,
                "FX_PF_PostfilterController", assemblyTemplate(POSTFILTER_CONTROLLER_TEMPLATE, "pc_entitytype"),
                assemblyTemplate(POSTFILTER_CONTROLLER_TEMPLATE, "pc_entityblueprint")};
            postfilterController.properties = {boolProperty("m_bColorCorrectionHDR", !resources.colorTable.empty())};
            entities.push_back(std::move(postfilterController));
        }

        std::ostringstream json;
        json << R"({"factory":")" << pathHash(templatePath(name), scene.game) << R"(","blueprint":")"
             << pathHash(blueprintPath(name), scene.game) << R"(","rootEntity":")" << ROOT_ID << R"(","subEntities":{)";
        for (size_t index = 0; index < entities.size(); ++index) {
            json << (index == 0 ? "" : ",");
            writeEntity(json, entities[index]);
        }
        json << R"(},"propertyOverrides":[],"overrideDeletes":[],"pinConnectionOverrides":[],)"
             << R"("pinConnectionOverrideDeletes":[],"externalScenes":[)";
        for (size_t index = 0; index < externalScenes.size(); ++index) {
            json << (index == 0 ? "" : ",") << quoted(externalScenes[index]);
        }
        json << R"(],"subType":"brick","quickEntityVersion":3.2,)"
             << R"("extraFactoryReferences":[],"extraBlueprintReferences":[],"comments":[]})";
        result.json = json.str();
        result.entityCount = entities.size();

        // The scene that loads the brick, as the Custom Scenes and navptestworld scenes load their scenarios.
        if (!isKnt) {
            std::ostringstream sceneJson;
            sceneJson << R"({"factory":")" << pathHash(scenePath(name), scene.game) << R"(","blueprint":")"
                      << pathHash(sceneBlueprintPath(name), scene.game) << R"(","rootEntity":")" << ROOT_ID
                      << R"(","subEntities":{)";
            writeEntity(sceneJson,
                {ROOT_ID, "", "Scene", moduleFactory("zspatialentity", scene.game),
                    moduleBlueprint("zspatialentity", scene.game)});
            sceneJson << R"(},"propertyOverrides":[],"overrideDeletes":[],"pinConnectionOverrides":[],)"
                      << R"("pinConnectionOverrideDeletes":[],"externalScenes":[)" << quoted(templatePath(name))
                      << R"(],"subType":"scene","quickEntityVersion":3.2,)"
                      << R"("extraFactoryReferences":[],"extraBlueprintReferences":[],"comments":[]})";
            result.sceneJson = sceneJson.str();
        }
        return result;
    }
} // namespace GlacierBrick
