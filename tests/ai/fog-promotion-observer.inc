// Included only by scenario-match.inc (run-campaign-balance.py --scenario, driven by
// tests/ai/fog-promotion.py). Read-only observations of an ordinary all-AI game, one game per
// process: each house's actual starting state, its exact harvested spice at 240 s and at the end,
// its first custom wave and whether the city simulation runs. No orders, RNG or simulation state.
#include <dunecity/CityConstants.h>
#include <dunecity/CitySimulation.h>
#include <players/QuantBot.h>
#include <players/QuantBotMissionAuthority.h>
#include <units/UnitBase.h>

#include <algorithm>
#include <array>
#include <cstdlib>

namespace FogPromotionObserver {

inline bool enabled() {
    static const bool value = std::getenv("BALANCE_FOG_PROMOTION_OBSERVER") != nullptr;
    return value;
}

inline const QuantBot* botOf(const House* house) {
    for (const auto& player : house->getPlayerList())
        if (const auto* bot = dynamic_cast<const QuantBot*>(player.get())) return bot;
    return nullptr;
}

struct Track {
    Uint32 firstLaunch = 0, lastLaunch = 0;
    int waves = 0;
    int maxPopulation = 0;
    int missionSamples = 0, maxScopedMissions = 0, maxScopedLocks = 0;
};

inline std::array<Track, NUM_HOUSES>& tracks() {
    static std::array<Track, NUM_HOUSES> value{};
    return value;
}

inline int population(Game& game, int houseID) {
    const auto* city = game.getCitySimulation();
    if (!city || !game.isCitySimEnabled() || !city->isInitialized() || houseID >= DuneCity::kMaxCityHouses) return -1;
    return city->getHouseState(houseID).getTotalPop() * DuneCity::CitySimulation::kPopDisplayMultiplier;
}

inline void city(Game& game, const char* phase) {
    const auto* simulation = game.getCitySimulation();
    const bool initialized = simulation && simulation->isInitialized();
    int zones = 0;
    for (const auto* structure : structureList)
        if (structure->getHealth() > 0 && DuneCity::isCityZoneStructure(structure->getItemID())) ++zones;
    SDL_Log("FOG_PROMOTION_CITY: phase=%s cycle=%u city_sim=%d initialized=%d year=%d day=%d zones=%d",
            phase, game.getGameCycleCount(), int(game.isCitySimEnabled()), int(initialized),
            initialized ? simulation->getCityYear() : -1, initialized ? simulation->getCityDay() : -1, zones);
}

inline void sampleMissions(Game& game) {
    std::array<int, NUM_HOUSES> counts{}, locks{};
    for (const auto& [id, mission] : game.getQuantBotMissionAuthority().missions) {
        const auto* actor = game.getObjectManager().getObject(id);
        if (!actor || !actor->isAUnit() || actor->getOwner()->getHouseID() != mission.owner) continue;
        ++counts[mission.owner];
        locks[mission.owner] += actor->target.getObjectID() != NONE_ID;
    }
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const auto* house = game.getHouse(h);
        if (!house || house->getPlayerList().empty()) continue;
        auto& track = tracks()[h];
        ++track.missionSamples;
        track.maxScopedMissions = std::max(track.maxScopedMissions, counts[h]);
        track.maxScopedLocks = std::max(track.maxScopedLocks, locks[h]);
    }
}

/// Called before the first cycle and after every cycle of ScenarioMatch::run.
inline void observe(Game& game) {
    if (!enabled()) return;
    const Uint32 cycle = game.getGameCycleCount();
    if (cycle % MILLI2CYCLES(60000) == 0) sampleMissions(game);
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        if (!house || house->getPlayerList().empty()) continue;
        Track& track = tracks()[h];
        if (cycle == 0) {
            int yards = 0, mcvs = 0, armyUnits = 0, armyValue = 0;
            for (const auto* structure : structureList)
                if (structure->getOwner() == house && structure->getItemID() == Structure_ConstructionYard) ++yards;
            for (const auto* unit : unitList) {
                if (unit->getOwner() != house) continue;
                if (unit->getItemID() == Unit_MCV) ++mcvs;
                if (unit->canAttack()) {
                    ++armyUnits;
                    armyValue += game.objectData.data[unit->getItemID()][h].price;
                }
            }
            SDL_Log("FOG_PROMOTION_KIT: house=%d team=%d credits=%d starting=%d stored=%d city_credits=%d tech=%d "
                    "structures=%d units=%d yards=%d mcvs=%d army_units=%d army_value=%d",
                    h, house->getTeamID(), house->getCredits(), house->getStartingCredits().lround(),
                    house->getStoredCredits().lround(), house->getCityCredits().lround(), house->getTechLevel(),
                    house->getNumStructures(), house->getNumUnits(), yards, mcvs, armyUnits, armyValue);
        }
        if (cycle == MILLI2CYCLES(240000))
            SDL_Log("FOG_PROMOTION_INCOME4: house=%d cycle=%u harvested=%d", h, cycle,
                    house->getHarvestedSpice().lround());
        if (cycle % MILLI2CYCLES(60000) == 0) track.maxPopulation = std::max(track.maxPopulation, population(game, h));
        const QuantBot* bot = botOf(house);
        if (!bot || bot->customWave.launched == 0 || bot->customWave.launched == track.lastLaunch) continue;
        track.lastLaunch = bot->customWave.launched;
        if (++track.waves > 1) continue;
        track.firstLaunch = bot->customWave.launched;
        int members = 0, value = 0;
        for (const auto id : bot->customWave.members)
            if (const auto* unit = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(id))) {
                ++members;
                value += game.objectData.data[unit->getItemID()][unit->getProductionHouseID()].price;
            }
        SDL_Log("FOG_PROMOTION_FIRST_WAVE: house=%d cycle=%u launched=%u members=%d value=%d",
                h, cycle, bot->customWave.launched, members, value);
    }
    if (cycle == 0) city(game, "start");
}

/// Called once after the last cycle of ScenarioMatch::run.
inline void finish(Game& game) {
    if (!enabled()) return;
    sampleMissions(game);
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        if (!house || house->getPlayerList().empty()) continue;
        Track& track = tracks()[h];
        track.maxPopulation = std::max(track.maxPopulation, population(game, h));
        SDL_Log("FOG_PROMOTION_END: house=%d cycle=%u harvested=%d credits=%d waves=%d first_launch=%u "
                "population=%d max_population=%d mission_samples=%d mission_peak=%d mission_held_peak=%d",
                h, game.getGameCycleCount(), house->getHarvestedSpice().lround(), house->getCredits(), track.waves,
                track.firstLaunch, population(game, h), track.maxPopulation,
                track.missionSamples, track.maxScopedMissions, track.maxScopedLocks);
    }
    city(game, "end");
}

} // namespace FogPromotionObserver
