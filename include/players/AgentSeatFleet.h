// Harvester fleet observation shared by the agent seat (its `fleet` state and receipts) and the
// probe's DuneCity audit (scenarios/harness/dunecity-audit.inc). Read-only: it never resolves an
// ObjectPointer (even a const getter can populate its cache), calls a path planner, constructs a
// unit, or consults the AI's fogged spice cache. Defined in src/players/AgentSeat.cpp.
#pragma once
#include <DataTypes.h>
#include <array>
#include <cstdint>
#include <map>
#include <vector>

class Game;
class Map;

namespace DuneCityAudit {

struct FleetHouseObservation {
    int harvesters{}, carryalls{}, refineries{}, repairYards{}, bays{}, occupied{}, unloading{};
    int64_t capital{}, capitalCycles{}, harvesterCycles{}, bayCycles{}, occupiedCycles{}, unloadingCycles{};
    int64_t unloadStarts{}, unloadCensored{}, trips{}, tripCycles{}, tripMin{-1}, tripMax{-1};
    int64_t tripLeftCensored{}, leftCensoredCycles{}, tripCensored{}, censoredTripCycles{};
    int64_t unstartedCensored{}, unstartedCensoredCycles{};
};
struct FleetHarvesterObservation {
    int owner{-1};
    Uint32 cycle{}, firstCycle{};
    int64_t unloadCycle{-1};
    int64_t cargoRaw{}, previousCargoRaw{};
    bool inBay{}, nowInBay{}, previous{};
};
struct FleetFieldObservation {
    int64_t cycle{-1};
    int distance{-1}, field{-1}, fieldTiles{}, component{-1}, componentTiles{}, accessibleTiles{};
    double fieldAmount{}, componentAmount{}, accessibleAmount{};
};
struct FleetRefineryObservation {
    int owner{-1}, bays{}, occupied{}, unloading{};
    Uint32 cycle{};
    int64_t bayCycles{}, occupiedCycles{}, unloadingCycles{};
    FleetFieldObservation field;
};
struct FleetSpiceComponent {
    int root{}, tiles{};
    double amount{};
};
struct FleetGeometry {
    int64_t cycle{-1}, samples{};
    // Reuse work buffers; geometry is O(map area), at most once per game minute.
    std::vector<char> passable;
    std::vector<double> spice;
    std::vector<int> field, component, distance, nearestField, queue, accessible;
    std::vector<FleetSpiceComponent> fields, components;
};
struct FleetObservation {
    const Game* game{};
    const Map* map{};
    Uint32 cycle{};
    bool initialized{};
    int64_t steps{}, observedCycles{}, gaps{}, gapCycles{}, maxStep{};
    std::array<FleetHouseObservation,NUM_HOUSES> houses;
    std::map<Uint32,FleetHarvesterObservation> harvesters;
    std::map<Uint32,FleetRefineryObservation> refineries;
    FleetGeometry geometry;
};
extern FleetObservation fleet;

/// Integrate the fleet over the cycles since the last call; a repeated cycle is ignored.
void observeFleet(Game& game);

} // namespace DuneCityAudit
