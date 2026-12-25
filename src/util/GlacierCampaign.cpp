#include "../../include/NavKit/util/GlacierCampaign.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>

namespace {
    using GlacierCampaign::Campaign;

    // A campaign's picture that wasn't rendered.
    constexpr const char* GAME_PICTURE = "images/livetile/dlc/tile_hitman3.jpg";
    constexpr const char* STORY_CONFIG =
        "[assembly:/_pro/online/default/cloudstorage/resources/storyconfig.json].pc_json";
    // The brick of the menu's maps, and the entity in it that holds them.
    constexpr const char* MENU_MAPS = "[assembly:/_pro/scenes/bricks/menumapsetup_s2.brick]";
    constexpr const char* MENU_MAPS_PARENT = "fef80c8ec3caf936";
    constexpr const char* MENU_MAP_TEMPLATE =
        "[assembly:/templates/ui/mapexportentities.template?/menumap.entitytemplate]";
    constexpr const char* CREATED = "2026-01-01T00:00:00.000Z";
    constexpr const char* CREATOR = "fadb923c-e6bb-4283-a537-eb4d1150262e";

    std::string quoted(const std::string& value) {
        std::ostringstream json;
        json << '"' << Json::escaped(value) << '"';
        return json.str();
    }

    std::string fileKey(const Campaign& campaign) {
        return GlacierBrick::fileName(campaign.sourceGame + "_" + campaign.name);
    }

    // The campaign's part of the names that all of the game's locations and texts share.
    std::string key(const Campaign& campaign) {
        std::string key = "navkit_" + fileKey(campaign);
        std::ranges::transform(
            key, key.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return key;
    }

    std::string idOf(const Campaign& campaign, const std::string& what) {
        return GlacierBrick::uuid(campaign.modId + "/" + what);
    }

    // The mod's contract keeps the ID it had before mods had campaigns.
    std::string contractId(const Campaign& campaign) {
        return idOf(campaign, "contract");
    }

    std::string planningHash(const Campaign& campaign) {
        return GlacierBrick::pathHash(
            "[" + campaign.sceneLoadPath + ".worldmapmetadata.json].pc_json", GlacierBrick::GAME_HM3);
    }

    std::string picture(const Campaign& campaign, const std::string& name) {
        if (!campaign.pictures.contains(name)) {
            return GAME_PICTURE;
        }
        return GlacierCampaign::pictureFolder(campaign).substr(std::string("blobs/").size()) + "/" + name + ".jpg";
    }

    std::string sceneTemplate(const Campaign& campaign) {
        return "[" + campaign.sceneLoadPath + "].entitytemplate";
    }

    std::string contract(const Campaign& campaign) {
        std::string objectives;
        for (size_t index = 0; index < campaign.targets.size(); ++index) {
            const GlacierBrick::Npc& target = campaign.targets[index];
            const std::string text = quoted("Eliminate " + target.actorName);
            objectives += (index == 0 ? "" : ",") + std::string(R"({"Id":)") +
                quoted(idOf(campaign, "objective/" + target.repositoryId)) +
                R"(,"Category":"primary","ObjectiveType":"setpiece","DisplayAsKillObjective":true,)" +
                R"("ForceShowOnLoadingScreen":true,"IsHidden":false,"BriefingName":"$($repository )" +
                target.repositoryId + R"().Name","Image":)" +
                quoted(picture(campaign, GlacierCampaign::targetPicture(index))) + R"(,"HUDTemplate":{"display":)" +
                text + R"(},"BriefingText":)" + text +
                R"(,"SuccessEvent":{"EventName":"Kill","EventValues":{"RepositoryId":)" + quoted(target.repositoryId) +
                "}}}";
        }
        const std::string mapKey = key(campaign);
        return R"({"Data":{"EnableSaving":true,"Objectives":[)" + objectives +
            R"(],"GameDifficulties":[{"Difficulty":"easy","Bricks":[]},{"Difficulty":"normal","Bricks":[]},)" +
            R"({"Difficulty":"hard","Bricks":[]}],"Bricks":[],"DevOnlyBricks":[],"Entrances":[)" +
            quoted(GlacierCampaign::mission(campaign).entranceId) +
            R"(],"GameChangers":[],"GameChangerReferences":[]},"Metadata":{"Id":)" + quoted(contractId(campaign)) +
            R"(,"IsPublished":true,"Title":)" + quoted("UI_" + mapKey + "_TITLE") + R"(,"Description":)" +
            quoted("UI_" + mapKey + "_DESC") + R"(,"CodeName_Hint":)" + quoted(campaign.name) + R"(,"ScenePath":)" +
            quoted(campaign.sceneLoadPath) + R"(,"TileImage":)" +
            quoted(picture(campaign, GlacierCampaign::TILE_PICTURE)) + R"(,"Location":)" +
            quoted("LOCATION_" + mapKey) + R"(,"LastUpdate":")" + CREATED + R"(","CreationTimestamp":")" + CREATED +
            R"(","CreatorUserId":")" + CREATOR +
            R"(","Type":"mission","Release":"3.0.0","Entitlements":["H2_LEGACY_EXPANSION"]},"UserData":{},"SMF":{}})";
    }

    // An unlockable of the game: a location or a way into one. @p more is further members, each before a comma.
    std::string unlockable(const std::string& guid, const std::string& type, const std::string& subtype,
        const std::string& properties, const std::string& more = {}) {
        return "{" + more + R"("Guid":)" + quoted(guid) + R"(,"Type":")" + type + R"(","Subtype":")" + subtype +
            R"(","RMTPrice":-1,"GamePrice":-1,"IsPurchasable":false,"IsPublished":true,"IsDroppable":false,)" +
            R"("Capabilities":[],"Qualities":{},"Properties":{)" + properties + "}}";
    }

    // The location of the campaign, which has the mission's in it. Peacock's own have no entitlements.
    std::string parentLocation(const Campaign& campaign, const bool forPeacock) {
        const std::string mapKey = key(campaign);
        const std::string icon = quoted(picture(campaign, GlacierCampaign::TILE_PICTURE));
        const std::string more = forPeacock
            ? R"("Id":)" + quoted("LOCATION_PARENT_" + mapKey) + R"(,"DisplayNameLocKey":"","GameAsset":"",)"
            : std::string();
        return unlockable(idOf(campaign, "parentlocation"), "location", "location",
            R"("Icon":)" + icon + R"(,"LockedIcon":)" + icon + R"(,"DlcImage":")" + GAME_PICTURE +
                R"(","DlcName":"GAME_STORE_METADATA_S3_GAME_TITLE","IsLocked":false,"UpcomingContent":false,)" +
                R"("UpcomingKey":"UI_MENU_LIVETILE_CONTENT_UPCOMING_HEADLINE","Background":)" +
                quoted(picture(campaign, GlacierCampaign::LOCATION_PICTURE)) +
                R"(,"Order":0,"LimitedLoadout":false,"NormalLoadoutUnlock":"","ProgressionKey":)" +
                quoted("LOCATION_" + mapKey) + R"(,"Season":1,"RequiredResources":[)" +
                quoted(sceneTemplate(campaign)) + R"(],"Entitlements":[)" +
                (forPeacock ? "" : R"("H1_LEGACY_STANDARD")") + "]",
            more);
    }

    std::string location(const Campaign& campaign, const bool forPeacock) {
        const std::string mapKey = key(campaign);
        const std::string icon = quoted(picture(campaign, GlacierCampaign::TILE_PICTURE));
        return unlockable(idOf(campaign, "location"), "location", "sublocation",
            R"("ParentLocation":)" + quoted("LOCATION_PARENT_" + mapKey) + R"(,"Icon":)" + icon + R"(,"LockedIcon":)" +
                icon + R"(,"DlcImage":")" + GAME_PICTURE +
                R"(","DlcName":"GAME_STORE_METADATA_S3_GAME_TITLE","IsLocked":false,"UpcomingContent":false,)" +
                R"("UpcomingKey":"UI_MENU_LIVETILE_CONTENT_UPCOMING_HEADLINE","Background":)" +
                quoted(picture(campaign, GlacierCampaign::MISSION_PICTURE)) +
                R"(,"Order":0,"LimitedLoadout":false,"ProgressionKey":)" + quoted("LOCATION_" + mapKey) +
                R"(,"CreateContractId":)" + quoted(idOf(campaign, "createcontract")) +
                R"(,"HideProgression":false,"RequiredResources":[)" + quoted(sceneTemplate(campaign)) +
                R"(],"Entitlements":[)" + (forPeacock ? "" : R"("H1_LEGACY_EXPANSION")") + "]",
            forPeacock ? R"("Id":)" + quoted("LOCATION_" + mapKey) + "," : std::string());
    }

    std::string unlockables(const Campaign& campaign) {
        const std::string mapKey = key(campaign);
        return "{" + quoted("LOCATION_PARENT_" + mapKey) + ":" + parentLocation(campaign, false) + "," +
            quoted("LOCATION_" + mapKey) + ":" + location(campaign, false) + "," +
            quoted("STARTING_LOCATION_" + mapKey) + ":" +
            unlockable(idOf(campaign, "startinglocation"), "access", "startinglocation",
                R"("Location":)" + quoted("LOCATION_" + mapKey) + R"(,"RepositoryId":)" +
                    quoted(GlacierCampaign::mission(campaign).entranceId) + R"(,"Equip":[],"UnlockOrder":3)") +
            "}";
    }

    std::string repository(const Campaign& campaign) {
        const std::string startKey = "UI_STARTING_LOCATION_" + key(campaign);
        std::map<std::string, std::string> pictures;
        for (size_t index = 0; index < campaign.targets.size(); ++index) {
            pictures[campaign.targets[index].repositoryId] = picture(campaign, GlacierCampaign::targetPicture(index));
        }
        std::vector<GlacierBrick::Npc> npcs = campaign.targets;
        npcs.insert(npcs.end(), campaign.others.begin(), campaign.others.end());
        const std::string people = GlacierBrick::repositoryEntries(npcs, pictures);
        const std::string outfits = GlacierBrick::outfitEntries(campaign.outfits);
        return "{" + quoted(GlacierCampaign::mission(campaign).entranceId) + R"(:{"Image":)" +
            quoted(picture(campaign, GlacierCampaign::ENTRANCE_PICTURE)) + R"(,"Name_LOC":)" +
            quoted(startKey + "_DEFAULT_NAME") + R"(,"Name":)" + quoted(campaign.name + " Starting Location") +
            R"(,"Description":)" + quoted(startKey + "_DESC") + "}" + (people.empty() ? "" : "," + people) +
            (outfits.empty() ? "" : "," + outfits) + "}";
    }

    std::string planningContract(const Campaign& campaign) {
        const GlacierBrick::Mission mission = GlacierCampaign::mission(campaign);
        std::string exits;
        for (const GlacierBrick::Exit& exit : mission.exits) {
            exits += (exits.empty() ? "" : ",") + std::string(R"({"id":)") + quoted(exit.id) + R"(,"WorldTransform":)" +
                quoted(GlacierBrick::planningTransform(exit.transform)) + R"(,"RequireKey":false})";
        }
        return R"({"scene":)" + quoted(campaign.sceneLoadPath) + R"(,"actors":[],"entrances":[{"id":)" +
            quoted(mission.entranceId) + R"(,"isDefaultSpawn":true,"isPreferredSpawn":true,"WorldTransform":)" +
            quoted(GlacierBrick::planningTransform(campaign.start)) + R"(}],"Exits":[)" + exits +
            R"(],"AgencyPickups":[]})";
    }

    // What the campaign is to the story menu, whose missions are @p storyData.
    std::string story(const Campaign& campaign, const std::string& storyData) {
        const std::string tile = quoted(picture(campaign, GlacierCampaign::CAMPAIGN_PICTURE));
        return R"("Name":)" + quoted("UI_" + key(campaign) + "_CAMPAIGN") +
            R"(,"Image":"","Properties":{"BackgroundImage":)" + tile + R"(},"StoryData":[)" + storyData + "]";
    }

    std::string storyConfigPatch(const Campaign& campaign) {
        return R"({"patch":[{"op":"add","path":"/0","value":{"Type":"mission",)" +
            story(campaign, R"({"Type":"Mission","Id":)" + quoted(contractId(campaign)) + "}") + R"(}}],"id":")" +
            STORY_CONFIG + R"("})";
    }

    std::string menuMapPatch(const Campaign& campaign) {
        const auto entityId = [&campaign](const std::string& what) {
            return "fe" + GlacierBrick::uuid(campaign.modId + "/" + what).substr(0, 8) +
                GlacierBrick::uuid(campaign.modId + "/" + what + "/2").substr(0, 6);
        };
        const std::string folder = entityId("menumaps");
        const std::string maps = MENU_MAPS;
        const std::string map = MENU_MAP_TEMPLATE;
        return R"({"factory":")" + maps + R"(.pc_entitytype","blueprint":")" + maps +
            R"(.pc_entityblueprint","patch":[{"AddEntity":[")" + folder + R"(",{"parent":")" + MENU_MAPS_PARENT +
            R"(","name":)" + quoted(campaign.modName) + R"(,"factory":"[modules:/zentity.class].pc_entitytype",)" +
            R"("blueprint":"[modules:/zentity.class].pc_entityblueprint"}]},{"AddEntity":[")" + entityId("menumap") +
            R"(",{"parent":")" + folder + R"(","name":)" + quoted("scene_" + GlacierBrick::fileName(campaign.name)) +
            R"(,"factory":")" + map + R"(.pc_entitytype","blueprint":")" + map +
            R"(.pc_entityblueprint","properties":{"m_pMetaDataResource":{"type":"ZRuntimeResourceID",)" +
            R"("value":{"resource":")" + planningHash(campaign) + R"(","type":"normal"}}}}]}],"patchVersion":7})";
    }

    std::string pluginName(const Campaign& campaign) {
        return campaign.modId + ".plugin.js";
    }

    std::string plugin(const Campaign& campaign) {
        const std::string mapKey = key(campaign);
        const std::string id = quoted(contractId(campaign));
        const std::string parent = quoted("LOCATION_PARENT_" + mapKey);
        const std::string child = quoted("LOCATION_" + mapKey);
        const std::string tile = quoted(picture(campaign, GlacierCampaign::CAMPAIGN_PICTURE));
        // As the demo's, but for the story data, which Peacock makes.
        return "// The Peacock plugin of " + campaign.modId + ", exported from NavKit.\n" +
            R"(const { log, LogLevel } = require("@peacockproject/core/loggingInterop")
const { getVersionedConfig } = require("@peacockproject/core/configSwizzleManager")
const { getUserData } = require("@peacockproject/core/databaseHandler")

module.exports = function navKitCampaignPlugin(controller) {
	controller.addMission()" +
            contract(campaign) + R"()
	controller.configManager.configs["Entrances"][)" +
            quoted(campaign.sceneLoadPath) + "] = [" + quoted(GlacierCampaign::mission(campaign).entranceId) + R"(]
	controller.configManager.configs["AgencyPickups"][)" +
            quoted(campaign.sceneLoadPath) + R"(] = []
	const locations = controller.configManager.getVersionedConfig("LocationsData", "h3", false)
	locations.parents[)" +
            parent + "] = " + parentLocation(campaign, true) + "\n\tlocations.children[" + child +
            "] = " + location(campaign, true) + "\n\tcontroller.missionsInLocations[" + child + "] = [" + id + R"(]
	const userDefault = getVersionedConfig("UserDefault", "h3", false)
	userDefault.Extensions.progression.Locations[)" +
            parent + R"(] = { Xp: 0, Level: 1, PreviouslySeenXp: 0 }
	// A profile from before the mod doesn't have the location, without which Peacock doesn't count its challenges.
	controller.hooks.onUserLogin.tap()" +
            quoted(campaign.modId) + R"(, (gameVersion, userId) => {
		if (gameVersion === "h3") {
			getUserData(userId, gameVersion).Extensions.progression.Locations[)" +
            parent + R"(] ??= { Xp: 0, Level: 1, PreviouslySeenXp: 0 }
		}
	})
	controller.hooks.contributeCampaigns.tap()" +
            quoted(campaign.modId) +
            R"(, (campaigns, genSingleMissionFunc, genSingleVideoFunc, gameVersion) => {
		if (gameVersion !== "h3") {
			return
		}
		campaigns.push({"Type":"","BackgroundImage":)" +
            tile + "," + story(campaign, "genSingleMissionFunc(" + id + ", gameVersion)") + R"(})
	})
	log(LogLevel.INFO, )" +
            quoted("Loaded the campaign of " + campaign.modId + ".") + R"()
}
)";
    }
} // namespace

namespace GlacierCampaign {
    std::string targetPicture(const size_t index) {
        return "target_" + std::to_string(index + 1);
    }

    std::vector<Picture> pictures(const size_t targetCount) {
        std::vector<Picture> all{{CAMPAIGN_PICTURE, 1989, 1198}, {MISSION_PICTURE, 1548, 1001},
            {LOCATION_PICTURE, 1919, 1330}, {TILE_PICTURE, 693, 517}, {ENTRANCE_PICTURE, 693, 517}};
        for (size_t index = 0; index < targetCount; ++index) {
            all.push_back({targetPicture(index), 693, 517});
        }
        return all;
    }

    GlacierBrick::Mission mission(const Campaign& campaign) {
        GlacierBrick::Mission mission{idOf(campaign, "entrance"), {}, planningHash(campaign)};
        if (campaign.exits.empty()) {
            mission.exits.push_back({idOf(campaign, "exit"), "Exit", GlacierBrick::exitTransform(campaign.start)});
        }
        for (size_t index = 0; index < campaign.exits.size(); ++index) {
            mission.exits.push_back({idOf(campaign, "exit" + (index == 0 ? "" : std::to_string(index + 1))),
                campaign.exits[index].name, GlacierBrick::exitTransform(campaign.exits[index])});
        }
        return mission;
    }

    std::string pictureFolder(const Campaign& campaign) {
        return "blobs/images/navkit/" + fileKey(campaign);
    }

    std::map<std::string, std::string> files(const Campaign& campaign) {
        const std::string content = "content/super/";
        const std::string file = content + GlacierBrick::fileName(campaign.name);
        return {{file + ".contract.json", contract(campaign)}, {file + ".unlockables.json", unlockables(campaign)},
            {file + ".repository.json", repository(campaign)},
            {content + planningHash(campaign) + ".JSON", planningContract(campaign)},
            {content + "storyconfig.JSON.patch.json", storyConfigPatch(campaign)},
            {content + "menumapsetup_s2.entity.patch.json", menuMapPatch(campaign)},
            {pluginName(campaign), plugin(campaign)}};
    }

    std::string manifestData(const Campaign& campaign) {
        const std::string mapKey = key(campaign);
        const std::string start = "UI_STARTING_LOCATION_" + mapKey;
        std::string who;
        for (const GlacierBrick::Npc& target : campaign.targets) {
            who += (who.empty() ? "" : " and ") + target.actorName;
        }
        const std::vector<std::pair<std::string, std::string>> texts{{"UI_" + mapKey + "_CAMPAIGN", campaign.name},
            {"UI_" + mapKey + "_TITLE", campaign.name},
            {"UI_" + mapKey + "_DESC",
                (who.empty() ? "Look around " + campaign.name : "Eliminate " + who + " in " + campaign.name) +
                    ", from " + campaign.sourceGameName + "."},
            {"UI_LOCATION_PARENT_" + mapKey + "_COUNTRY", campaign.sourceGameName},
            {"UI_LOCATION_PARENT_" + mapKey + "_CITY", campaign.name},
            {"UI_LOCATION_" + mapKey + "_COUNTRY", campaign.sourceGameName},
            {"UI_LOCATION_" + mapKey + "_CITY", campaign.name}, {"UI_LOCATION_" + mapKey + "_TITLE", campaign.name},
            {start + "_DEFAULT_NAME", "Default"}, {start + "_DESC", "47 starts in " + campaign.name + "."}};
        std::string localisation;
        for (const auto& [textKey, text] : texts) {
            localisation +=
                (localisation.empty() ? "" : ",") + quoted(textKey) + R"(:{"english":)" + quoted(text) + "}";
        }
        return (campaign.pictures.empty() ? std::string() : R"(,"blobFolders":["blobs"])") + R"(,"localisation":{)" +
            localisation + R"(},"peacockPlugins":[)" + quoted(pluginName(campaign)) + "]";
    }
} // namespace GlacierCampaign
