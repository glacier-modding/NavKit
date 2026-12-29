#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <vector>
#include "../../NavWeakness/NavPower.h"
#include "../util/Math.h"

class Properties {
public:
    Math::Vec4 vMin;
    Math::Vec4 vMax;
    uint32_t nGridWidth;
    float fGridSpacing;
    uint32_t nVisibilityRange;
};

class SizedArray {
public:
    std::vector<uint8_t> m_aBytes;
    uint32_t m_nSize;
};

struct WaypointVisibility {
    bool low;
    bool high;
};

class Waypoint {
public:
    Waypoint() :
        nNeighbors{65535, 65535, 65535, 65535, 65535, 65535, 65535, 65535}, vPos({}), nVisionDataOffset(0),
        nLayerIndex(0), cellBitmap{false}, xi(-1), yi(-1), zi(-1) {}

    std::vector<uint16_t> nNeighbors;
    Math::Vec4 vPos;
    uint32_t nVisionDataOffset;
    int32_t nLayerIndex;
    bool cellBitmap[25];

    int xi;
    int yi;
    int zi;
};

class ReasoningGridBuilderHelper {
public:
    float spacing;
    float zSpacing;
    Vec3* min;
    int gridXSize;
    int gridYSize;
    int gridZSize;
    float tolerance;
    float zTolerance;
    std::vector<std::vector<int>>* areasByZLevel;
    std::vector<int>* waypointZLevels;
    std::vector<NavPower::Area*> waypointAreas;
    std::vector<std::vector<std::vector<int>*>*>* grid;
    int result = 0;
};

class ReasoningGrid {
public:
    ReasoningGrid() : m_Properties(), m_HighVisibilityBits(), m_LowVisibilityBits(), m_deadEndData(), m_nNodeCount() {}

    Properties m_Properties;
    SizedArray m_HighVisibilityBits;
    SizedArray m_LowVisibilityBits;
    SizedArray m_deadEndData;
    uint32_t m_nNodeCount;
    std::vector<Waypoint> m_WaypointList;
    std::vector<uint8_t> m_pVisibilityData;

    /// Writes a HITMAN 3 AIRG. A grid read from Hitman: Absolution is written as Absolution's instead, with only its
    /// waypoints' connections changed; throws std::runtime_error when it has gained or lost waypoints.
    void writeAirg(const std::filesystem::path& p_AirgPath) const;

    /// Reads an AIRG of HITMAN 3, or of Hitman: Absolution, which has no layers, dead ends or vision data: it keeps a
    /// bit for every pair of waypoints that see each other, crouched and standing. Also reads one of the Hitman (2016)
    /// Alpha, which is HITMAN 3's without dead ends.
    void readAirg(const std::filesystem::path& p_AirgPath);

    std::vector<uint8_t> getWaypointVisionData(int waypointIndex) const;

    std::optional<WaypointVisibility> getVisibility(int fromWaypointIndex, int toWaypointIndex) const;

    // The ray callback must support concurrent calls; progress calls are serialized.
    // Rays use game coordinates (Z up). Heights are policy defaults, not recovered engine constants.
    void generateVisionData(const std::function<bool(const Math::Vec4&, const Math::Vec4&)>& unblocked,
        float lowHeight = 0.6f, float highHeight = 1.6f, const std::function<void(size_t, size_t)>& progress = {});

    /// The HITMAN 3 grid of a level's Hitman: Absolution grids, one for each of its parts that has one. The waypoints
    /// and their connections stay as they are, and see each other as they do in Absolution: a waypoint sees none of
    /// another grid. The layers and dead ends that Absolution's have none of are made. Throws std::invalid_argument
    /// when one is not Absolution's, they have no waypoints, more than an AIRG can index, or different spacings.
    [[nodiscard]] static ReasoningGrid fromAbsolution(const std::vector<ReasoningGrid>& grids);

    void generateDeadEndData(const std::function<void(size_t, size_t)>& progress = {});

    /// Whether the grid was read from an AIRG of Hitman: Absolution.
    [[nodiscard]] bool isAbsolution() const {
        return !m_absolutionFile.empty();
    }

    static void build(ReasoningGrid* airg, NavPower::NavMesh* navMesh, float spacing, float zSpacing, float tolerance,
        float zTolerance);

private:
    /// Writes the vision data, in which @p sees says whether a waypoint sees another, by their indices, standing
    /// (true) or crouched. It must support concurrent calls.
    void writeVisionData(
        const std::function<bool(size_t, size_t, bool)>& sees, const std::function<void(size_t, size_t)>& progress);

    /// Gives each waypoint without a layer one, the same for connected waypoints unless one is there in that cell.
    void assignLayers();

    bool m_alignedBin1 = true;
    std::vector<uint8_t> m_bin1Extensions;
    // The file a Hitman: Absolution grid was read from.
    std::vector<uint8_t> m_absolutionFile;
};
