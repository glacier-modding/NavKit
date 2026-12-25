#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "../model/Json.h"
#include "GlacierBrick.h"

/// The campaign of a mod for HITMAN 3 and Simple Mod Framework v3, with one mission in one location: what puts the
/// mod's scene in the game's menu, played offline or with Peacock, whose plugin is part of it. Laid out as the
/// glaciermodding.org custom campaign guide and its HitmanCampaignDemo have it.
namespace GlacierCampaign {
    /// A picture of the campaign, by its file name without the extension, and the size the game shows it at.
    struct Picture {
        std::string name;
        int width = 0;
        int height = 0;
    };
    inline constexpr const char* CAMPAIGN_PICTURE = "campaign";
    inline constexpr const char* MISSION_PICTURE = "mission";
    inline constexpr const char* LOCATION_PICTURE = "location";
    inline constexpr const char* TILE_PICTURE = "tile";
    inline constexpr const char* ENTRANCE_PICTURE = "entrance";

    /// The picture of the target at @p index of Campaign::targets.
    [[nodiscard]] std::string targetPicture(size_t index);

    /// The pictures of a campaign with @p targetCount targets.
    [[nodiscard]] std::vector<Picture> pictures(size_t targetCount);

    struct Campaign {
        std::string modId;
        std::string modName;
        std::string sourceGame; // a Scene game ID
        std::string sourceGameName;
        std::string name; // the brick's, which is the mission's
        std::string sceneLoadPath;
        /// The people 47 is to kill, who are in the brick. Without any, the mission is to look around.
        std::vector<GlacierBrick::Npc> targets;
        /// Everyone else in the brick.
        std::vector<GlacierBrick::Npc> others;
        /// What of theirs the mod itself has.
        std::vector<GlacierBrick::Outfit> outfits;
        /// Where 47 starts.
        Json::PfSeedPoint start;
        /// Where he can leave. Without any, he leaves where he came in, the one place that is surely in his reach.
        std::vector<Json::Exit> exits;
        /// The names of the pictures that there are. The game's own takes the place of any other.
        std::set<std::string> pictures;
        /// The scene's PRIMs that are not to be seen in the pictures.
        std::set<std::string> hiddenPrims;
    };

    /// The mission's IDs in the brick of @p campaign.
    [[nodiscard]] GlacierBrick::Mission mission(const Campaign& campaign);

    /// The folder of the campaign's pictures, <picture's name>.jpg, in the mod's.
    [[nodiscard]] std::string pictureFolder(const Campaign& campaign);

    /// The text files of the campaign, by their path in the mod's folder.
    [[nodiscard]] std::map<std::string, std::string> files(const Campaign& campaign);

    /// The members of the "data" of the mod's manifest.json that the campaign needs, each after a comma, for
    /// GlacierBrick::smfManifestJson.
    [[nodiscard]] std::string manifestData(const Campaign& campaign);
} // namespace GlacierCampaign
