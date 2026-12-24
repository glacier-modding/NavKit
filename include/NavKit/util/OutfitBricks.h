#pragma once

#include <cstdint>
#include <string>
#include <vector>

/// The bricks of HITMAN 3 that hold its people's outfits. An NPC wears an outfit only when a brick that has it is
/// loaded, and the game's resources don't say which one that is.
namespace OutfitBricks {
    /// What Hitman: Absolution's people wear in HITMAN 3, which hasn't their own outfits, all of them Miami's. A target
    /// has Robert Knox's suit, or Lindsey LaCoeur's for a woman.
    inline constexpr const char* SUIT = "2bdd2a3d-83f9-4f9e-891b-c5f64ecf6771";
    inline constexpr const char* WOMANS_SUIT = "97e728e1-b96e-426c-a731-d5260f3a91ff";
    inline constexpr const char* GUARD = "dc5b1ccd-0997-4834-93a0-db7543e729cc";
    inline constexpr const char* WOMAN_GUARD = "2bc4db75-a3c3-4cdf-a2be-896bdabcf236"; // event staff
    inline constexpr const char* CIVILIAN = "f97447b3-502c-416e-ad36-0a8ea085ada2";
    inline constexpr const char* WOMAN_CIVILIAN = "55222767-adf7-4562-a52a-b0925ac34f07";
    /// The variations, from 0, that the game's own people have of the guards' and the civilians' outfits.
    inline constexpr int GUARD_VARIATIONS = 11;
    inline constexpr int WOMAN_GUARD_VARIATIONS = 4;
    inline constexpr int CIVILIAN_VARIATIONS = 15;
    /// The brick that has them all.
    inline constexpr const char* SUIT_BRICK =
        "[assembly:/_pro/scenes/missions/miami/outfits_miami.brick].pc_entitytype";

    /// The bone rigs of HITMAN 3's men and women, which every mesh of an outfit follows:
    /// [assembly:/_pro/characters/assets/_sourcefiles/male_reg/geometry/male_reg.wl2?/bones.weightedprim](bodypart)
    /// .pc_bonerig and fem_reg's.
    inline constexpr const char* MANS_BONES = "00E6D746D26D3871";
    inline constexpr const char* WOMANS_BONES = "0097F69B78D93F12";

    /// The IOI paths of all the bricks NavKit knows, whose TEMPs' hashes they make.
    [[nodiscard]] std::vector<std::string> all();

    /// Whether the TEMP @p brick, read from the game's packages, has the outfit with the repository ID @p outfit.
    [[nodiscard]] bool hasOutfit(const std::vector<uint8_t>& brick, const std::string& outfit);
} // namespace OutfitBricks
