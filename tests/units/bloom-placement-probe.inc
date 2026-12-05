// Units a scenario starts with on a spice or special bloom must load alive, visible to every
// team and targetable, with the bloom still intact. A unit that arrives on a bloom later must
// still set it off and die. Before the fix the loader's [UNITS] health revived a unit the bloom
// had just killed, leaving it alive but invisible to everyone (reworked Atreides mission 13).
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <mod/ModManager.h>
#include <units/UnitBase.h>
#include <structures/BuilderBase.h>
#include <structures/Palace.h>
#include <structures/PoliceStation.h>
#include <Trigger/ReinforcementTrigger.h>
#include <dunecity/CitySimulation.h>
#include <vector>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

namespace BloomPlacementProbe {

struct StartUnit {
    const char* name;
    int x, y, house, itemID, iniHealth;
    bool specialBloom;
};

// tests/units/run-bloom-placement-probe.py adds these [UNITS] lines to the fixture map.
constexpr StartUnit startUnits[] = {
    {"enemy tank on spice bloom", 4, 6, HOUSE_HARKONNEN, Unit_Tank, 128, false},
    {"own trike on spice bloom", 29, 6, HOUSE_ATREIDES, Unit_Trike, 256, false},
    {"enemy quad on special bloom", 46, 24, HOUSE_HARKONNEN, Unit_Quad, 192, true},
};
constexpr int arrivalX = 21, arrivalY = 24;   // a spice bloom left free for the arrival check

inline void require(bool ok, const std::string& why) {
    if(!ok) throw std::runtime_error("BLOOM_PLACEMENT_PROBE_FAIL: " + why);
}

inline UnitBase* unitAt(int x, int y, int itemID) {
    for(auto* unit : unitList)
        if(unit->getItemID() == itemID && unit->getLocation() == Coord(x, y)) return unit;
    return nullptr;
}

/// No unit is ever active and alive yet hidden from a team: that unit could never be targeted.
inline void requireNoGhosts(Game& game, const std::string& when) {
    for(const auto* unit : unitList) {
        if(isSandwormUnit(unit->getItemID()) || !unit->isActive() || unit->getHealth() <= 0) continue;
        for(int team : {1, 2})
            require(unit->isVisible(team), when + ": object " + std::to_string(unit->getObjectID())
                    + " item " + std::to_string(unit->getItemID()) + " is alive but invisible to team "
                    + std::to_string(team));
    }
}

void factoryDeployment(Game& game) {
    auto* own = game.getHouse(HOUSE_ATREIDES);
    const Coord origin(12, 12);
    for(int y = 10; y < 18; ++y)
        for(int x = 10; x < 18; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Rock);
    auto* factory = static_cast<BuilderBase*>(
        own->placeStructure(NONE_ID, Structure_LightFactory, origin.x, origin.y, true, true));
    require(factory != nullptr, "factory fixture missing");
    factory->setDestination(Coord::Invalid().x, Coord::Invalid().y);
    game.randomGen.setSeed(8224);
    auto* witness = own->createUnit(Unit_Trike, false);
    require(witness != nullptr, "cannot create deployment witness");
    Random order = game.randomGen;
    const Coord first = currentGameMap->findDeploySpot(witness, origin, order, Coord::Invalid(), factory->getStructureSize());
    witness->cancelDeployment();
    const auto controlSeed = order.getSeed();
    auto produce = [&]() {
        factory->doProduceItem(Unit_Trike);
        require(factory->getCurrentProducedItem() == Unit_Trike, "factory rejected trike order");
        factory->productionProgress = factory->getCurrentProductionPrice();
        factory->deployTimer = 1;
        const auto firstID = game.getObjectManager().nextFreeObjectID;
        game.randomGen.setSeed(8224);
        require(factory->update(), "factory update failed");
        UnitBase* result = nullptr;
        for(auto* unit : unitList)
            if(unit->getObjectID() >= firstID && unit->getItemID() == Unit_Trike) result = unit;
        require(result && result->isActive() && result->getHealth() > 0, "factory delivered a dead trike");
        return result;
    };
    auto* control = produce();
    require(control->getLocation() == first && game.randomGen.getSeed() == controlSeed,
            "no-bloom deployment changed its tile or random state");
    control->cancelDeployment();
    auto* bloom = currentGameMap->getTile(first);
    bloom->setType(Terrain_SpiceBloom);
    auto* safe = produce();
    require(safe->getLocation() != first && bloom->isSpiceBloom(),
            "factory placed a trike on its first-choice bloom or detonated it");
    require(blockDistance(safe->getLocation(), origin) <= 4, "factory missed its free adjacent tiles");
    SDL_Log("BLOOM_PLACEMENT_FACTORY: control=%d,%d safe=%d,%d bloom=intact health=%d",
            first.x, first.y, safe->getX(), safe->getY(), safe->getHealth().lround());
    bloom->setType(Terrain_SpecialBloom);
    game.randomGen.setSeed(8224);
    witness = own->createUnit(Unit_Trike, false);
    Random bonusOrder = game.randomGen;
    require(currentGameMap->findDeploySpot(witness, origin, bonusOrder, Coord::Invalid(), factory->getStructureSize()) == first,
            "beneficial special bloom was excluded from deployment");
    witness->cancelDeployment();
}

void automaticProducers(Game& game) {
    auto* own = game.getHouse(HOUSE_ATREIDES);
    for(int y = 0; y < currentGameMap->getSizeY(); ++y)
        for(int x = 0; x < currentGameMap->getSizeX(); ++x)
            currentGameMap->getTile(x, y)->setType(Terrain_Sand);
    auto* palace = static_cast<Palace*>(own->placeStructure(NONE_ID, Structure_Palace, 25, 12, true, true));
    auto* police = static_cast<PoliceStation*>(own->placeStructure(NONE_ID, Structure_PoliceStation, 35, 12, true, true));
    require(palace && police, "automatic producer fixtures missing");
    require(game.getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_WindTrap, 3, 12, true, true) != nullptr,
            "crime opposition fixture missing");
    DuneCity::CitySimulation city;
    city.init(currentGameMap->getSizeX(), currentGameMap->getSizeY());
    const char* names[] = {"edge", "fremen", "vehicles", "police", "crime"};
    for(int kind = 0; kind < 5; ++kind) {
        auto spawn = [&]() {
            const auto firstID = game.getObjectManager().nextFreeObjectID;
            game.randomGen.setSeed(8224);
            switch(kind) {
                case 0: ReinforcementTrigger(HOUSE_ATREIDES, Unit_Trike, Drop_North, false, 1).trigger(); break;
                case 1: require(palace->callFremen(), "Fremen did not spawn"); break;
                case 2: require(palace->callLightVehicles(), "vehicles did not spawn"); break;
                case 3: police->spawnTimer = 0; police->doSpawnVehicles(); break;
                case 4: city.raiseCrimeTroopers(police, 1); break;
            }
            std::vector<UnitBase*> added;
            for(auto* unit : unitList) if(unit->getObjectID() >= firstID) added.push_back(unit);
            require(!added.empty(), std::string(names[kind]) + ": producer inactive");
            return added;
        };
        auto control = spawn();
        const Coord first = control.front()->getLocation();
        const auto seed = game.randomGen.getSeed();
        SDL_Log("BLOOM_PLACEMENT_CONTROL: producer=%s first=%d,%d seed=%u count=%zu",
                names[kind], first.x, first.y, seed, control.size());
        for(auto* unit : control) unit->cancelDeployment();
        auto repeat = spawn();
        require(repeat.front()->getLocation() == first && game.randomGen.getSeed() == seed,
                std::string(names[kind]) + ": no-bloom control changed");
        for(auto* unit : repeat) unit->cancelDeployment();
        auto* bloom = currentGameMap->getTile(first);
        bloom->setType(Terrain_SpiceBloom);
        auto safe = spawn();
        for(auto* unit : safe)
            require(unit->isActive() && unit->getHealth() > 0 && unit->getLocation() != first,
                    std::string(names[kind]) + ": new unit died on a bloom");
        require(bloom->isSpiceBloom(), std::string(names[kind]) + ": production burst the bloom");
        SDL_Log("BLOOM_PLACEMENT_AUTOMATIC: producer=%s safe=%d,%d bloom=intact count=%zu",
                names[kind], safe.front()->getX(), safe.front()->getY(), safe.size());
        for(auto* unit : safe) unit->cancelDeployment();
        bloom->setType(Terrain_Sand);
    }
}

} // namespace BloomPlacementProbe

int runBloomPlacementProbe() {
    using namespace BloomPlacementProbe;
    const std::string mod = std::getenv("BLOOM_PLACEMENT_PROBE_MOD");
    require(ModManager::instance().setActiveMod(mod), "missing fixture mod " + mod);
    settings.general.playerName = "Bloom tester";
    std::ifstream map(PROBE_MAP_PATH);
    const std::string mapData((std::istreambuf_iterator<char>(map)), {});
    require(!mapData.empty(), "fixture map missing");
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    GameInitSettings init("bloom-placement.ini", mapData, "Bloom placement regression", true, settings.gameOptions);
    init.randomSeed = 67;
    GameInitSettings::HouseInfo humans(HOUSE_ATREIDES, 1);
    humans.addPlayerInfo({"Bloom tester", "HumanPlayer"});
    init.addHouseInfo(humans);
    GameInitSettings::HouseInfo enemies(HOUSE_HARKONNEN, 2);
    enemies.addPlayerInfo({"Enemy", "HumanPlayer"});
    init.addHouseInfo(enemies);
    game->initGame(init);
    require(pLocalHouse == game->getHouse(HOUSE_ATREIDES), "local house is not the Atreides tester");

    Uint32 startIDs[std::size(startUnits)];
    for(size_t i = 0; i < std::size(startUnits); ++i) {
        const auto& start = startUnits[i];
        auto* unit = unitAt(start.x, start.y, start.itemID);
        require(unit != nullptr, std::string(start.name) + ": not on its tile after loading");
        require(unit->getOwner()->getHouseID() == start.house, std::string(start.name) + ": wrong owner");
        const FixPoint expected = unit->getMaxHealth() * std::min(FixPoint(start.iniHealth) / 256, FixPoint(1));
        require(unit->isActive() && unit->getHealth() == expected,
                std::string(start.name) + ": health " + std::to_string(unit->getHealth().lround())
                + " instead of its [UNITS] health " + std::to_string(expected.lround()));
        for(int team : {1, 2})
            require(unit->isVisible(team), std::string(start.name) + ": invisible to team " + std::to_string(team));
        const Tile* tile = currentGameMap->getTile(start.x, start.y);
        require(start.specialBloom ? tile->isSpecialBloom() : tile->isSpiceBloom(),
                std::string(start.name) + ": the bloom under it went off at load");
        startIDs[i] = unit->getObjectID();
        SDL_Log("BLOOM_PLACEMENT_START: mod=%s unit=\"%s\" object=%u health=%d visible=1 bloom=intact",
                mod.c_str(), start.name, startIDs[i], unit->getHealth().lround());
    }
    requireNoGhosts(*game, "after loading");

    game->initializeGameLoop();
    for(int cycle = 0; cycle < 120; ++cycle) {
        game->updateGameState();
        requireNoGhosts(*game, "cycle " + std::to_string(game->getGameCycleCount()));
    }
    for(size_t i = 0; i < std::size(startUnits); ++i) {
        const auto* object = game->getObjectManager().getObject(startIDs[i]);
        require(object != nullptr && object->getHealth() > 0,
                std::string(startUnits[i].name) + ": died without being attacked");
        for(int team : {1, 2})
            require(object->isVisible(team), std::string(startUnits[i].name) + ": became invisible");
    }

    // A unit that arrives on a bloom still sets it off and is destroyed, never kept as a ghost.
    require(currentGameMap->getTile(arrivalX, arrivalY)->isSpiceBloom(), "arrival bloom missing");
    auto* arrival = game->getHouse(HOUSE_HARKONNEN)->createUnit(Unit_Quad, false);
    require(arrival != nullptr, "cannot create the arriving quad");
    const Uint32 arrivalID = arrival->getObjectID();
    arrival->deploy(Coord(arrivalX, arrivalY));
    require(!currentGameMap->getTile(arrivalX, arrivalY)->isSpiceBloom(), "the arriving quad did not set off the bloom");
    require(arrival->getHealth() == 0, "the arriving quad survived the bloom");
    int cycles = 0;
    for(; cycles < 10 && game->getObjectManager().getObject(arrivalID) != nullptr; ++cycles) {
        game->updateGameState();
        requireNoGhosts(*game, "after the arrival");
    }
    require(game->getObjectManager().getObject(arrivalID) == nullptr, "the bloom's victim was never removed");

    factoryDeployment(*game);
    automaticProducers(*game);

    game.reset();
    currentGame = nullptr;
    SDL_Log("BLOOM_PLACEMENT_PROBE_PASS: mod=%s arrival_removed_after=%d", mod.c_str(), cycles);
    return -1;
}
