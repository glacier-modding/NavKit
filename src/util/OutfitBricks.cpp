#include "../../include/NavKit/util/OutfitBricks.h"

#include <algorithm>
#include <array>
#include <cctype>

namespace {
    // HITMAN 3's bricks of outfits, in [assembly:/_pro/<path>.brick].pc_entitytype.
    constexpr const char* BRICKS[] = {
        "scenes/bricks/outfits_cinematics",
        "scenes/bricks/outfits_evergreen",
        "scenes/bricks/outfits_vrtutorial",
        "scenes/bricks/outfits_vs_race",
        "scenes/missions/ancestral/outfits_bramble",
        "scenes/missions/ancestral/outfits_bulldog",
        "scenes/missions/ancestral/outfits_filur",
        "scenes/missions/ancestral/outfits_smoothsnake",
        "scenes/missions/ancestral/outfits_vesper",
        "scenes/missions/bangkok/bangkok_outfits",
        "scenes/missions/bangkok/bloodymary_outfits",
        "scenes/missions/bangkok/brassmonkey_outfits",
        "scenes/missions/bangkok/gimlet_outfits",
        "scenes/missions/bangkok/martini_outfits",
        "scenes/missions/bangkok/outfits_baiju",
        "scenes/missions/bangkok/outfits_zika",
        "scenes/missions/caged/mission_falcon/outfits_falcon",
        "scenes/missions/coastaltown/caipirinha_outfits",
        "scenes/missions/coastaltown/coastaltown_outfits",
        "scenes/missions/coastaltown/harveywallbanger_outfits",
        "scenes/missions/coastaltown/mamba_outfits",
        "scenes/missions/coastaltown/mimosa_outfits",
        "scenes/missions/coastaltown/mintjulep_outfits",
        "scenes/missions/coastaltown/outfits_ebola",
        "scenes/missions/coastaltown/piscosour_outfits",
        "scenes/missions/coastaltown/quadruplerumandcoke_outfits",
        "scenes/missions/coastaltown/sazerac_outfits",
        "scenes/missions/coastaltown/thelastword_outfits",
        "scenes/missions/coastaltown/zombie_outfits",
        "scenes/missions/colombia/colombia_outfits",
        "scenes/missions/colombia/highball_outfits",
        "scenes/missions/colombia/outfits_anaconda",
        "scenes/missions/colorado_2/blackrussian_outfits",
        "scenes/missions/colorado_2/bushwacker_outfits",
        "scenes/missions/colorado_2/colorado_outfits",
        "scenes/missions/colorado_2/flirtini_outfits",
        "scenes/missions/colorado_2/outfits_rabies",
        "scenes/missions/edgy/mission_fox/outfits_ambrosia",
        "scenes/missions/edgy/mission_fox/outfits_fox",
        "scenes/missions/edgy/mission_fox/outfits_radler",
        "scenes/missions/edgy/mission_fox/outfits_tomorrowland",
        "scenes/missions/elegant/outfits_clerico",
        "scenes/missions/elegant/outfits_frangipani",
        "scenes/missions/elegant/outfits_jockeyclub",
        "scenes/missions/elegant/outfits_llama",
        "scenes/missions/golden/mission_gecko/outfits_gecko",
        "scenes/missions/golden/mission_gecko/outfits_gibson",
        "scenes/missions/greedy/mission_raccoon/outfits_raccoon",
        "scenes/missions/hawk/outfits_hawk",
        "scenes/missions/hokkaido/bronxoutfits",
        "scenes/missions/hokkaido/dirtyoctopusoutfits",
        "scenes/missions/hokkaido/hokkaido_outfits",
        "scenes/missions/hokkaido/moscowmuleoutfits",
        "scenes/missions/hokkaido/outfits_bellini",
        "scenes/missions/hokkaido/outfits_flu",
        "scenes/missions/hokkaido/seabreeze_outfits",
        "scenes/missions/marrakesh/cosmopolitan_outfits",
        "scenes/missions/marrakesh/ginfizz_outfits",
        "scenes/missions/marrakesh/hottoddy_outfits",
        "scenes/missions/marrakesh/maitai_outfits",
        "scenes/missions/marrakesh/marrakesh_outfits",
        "scenes/missions/marrakesh/negronioutfits",
        "scenes/missions/marrakesh/python_outfits",
        "scenes/missions/marrakesh/screwdriver_outfits",
        "scenes/missions/miami/outfits_bloodhound",
        "scenes/missions/miami/outfits_cottonmouth",
        "scenes/missions/miami/outfits_miami",
        "scenes/missions/miami/outfits_sambuca",
        "scenes/missions/mumbai/outfits_kingcobra",
        "scenes/missions/mumbai/outfits_mongoose",
        "scenes/missions/opulent/mission_stingray/outfits_stingray",
        "scenes/missions/opulent/outfits_greentini",
        "scenes/missions/paris/blueblazer_outfits",
        "scenes/missions/paris/kamikaze_outfits",
        "scenes/missions/paris/kirroyal_outfits",
        "scenes/missions/paris/lumumba_outfits",
        "scenes/missions/paris/margarita_outfits",
        "scenes/missions/paris/mojito_outfits",
        "scenes/missions/paris/noel_outfits",
        "scenes/missions/paris/outfits_frenchmartini",
        "scenes/missions/paris/outfits_paris",
        "scenes/missions/paris/sakini_outfits",
        "scenes/missions/paris/shandy_outfits",
        "scenes/missions/paris/tequilasunrise_outfits",
        "scenes/missions/paris/whiterussian_outfits",
        "scenes/missions/rocky/outfits_dugong",
        "scenes/missions/rocky/outfits_grog",
        "scenes/missions/salty/mission_seagull/outfits_seagull",
        "scenes/missions/sheep/outfits_adonis",
        "scenes/missions/sheep/outfits_shamrock",
        "scenes/missions/sheep/outfits_sheep",
        "scenes/missions/skunk/outfits_alabamaslammer",
        "scenes/missions/skunk/outfits_gartersnake",
        "scenes/missions/skunk/outfits_skunk",
        "scenes/missions/snug/outfits_vanilla",
        "scenes/missions/theark/outfits_goldendoublet",
        "scenes/missions/theark/outfits_pomada",
        "scenes/missions/theark/outfits_skittlebomb",
        "scenes/missions/theark/outfits_theisland",
        "scenes/missions/thefacility/outfits_prologue",
        "scenes/missions/trapped/outfits_wolverine",
        "scenes/missions/wet/outfits_rat",
        "scenes/missions/wet/outfits_redsnapper",
    };

    int digit(const char c) {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        const int lower = std::tolower(static_cast<unsigned char>(c));
        return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
    }

    // A UUID as a Glacier resource stores it, a ZGuid: its first three numbers are little-endian. Nothing when it
    // isn't one.
    std::vector<uint8_t> guidBytes(const std::string& uuid) {
        std::vector<int> digits;
        for (const char c : uuid) {
            if (c == '-') {
                continue;
            }
            digits.push_back(digit(c));
        }
        if (digits.size() != 32 || std::ranges::find(digits, -1) != digits.end()) {
            return {};
        }
        std::vector<uint8_t> bytes;
        for (size_t index = 0; index < digits.size(); index += 2) {
            bytes.push_back(static_cast<uint8_t>(digits[index] * 16 + digits[index + 1]));
        }
        std::reverse(bytes.begin(), bytes.begin() + 4);
        std::reverse(bytes.begin() + 4, bytes.begin() + 6);
        std::reverse(bytes.begin() + 6, bytes.begin() + 8);
        return bytes;
    }
} // namespace

namespace OutfitBricks {
    std::vector<std::string> all() {
        std::vector<std::string> paths;
        for (const char* brick : BRICKS) {
            paths.push_back("[assembly:/_pro/" + std::string(brick) + ".brick].pc_entitytype");
        }
        return paths;
    }

    bool hasOutfit(const std::vector<uint8_t>& brick, const std::string& outfit) {
        const std::vector<uint8_t> guid = guidBytes(outfit);
        return !guid.empty() && !std::ranges::search(brick, guid).empty();
    }
} // namespace OutfitBricks
