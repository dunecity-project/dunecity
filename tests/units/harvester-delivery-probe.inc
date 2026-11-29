// A harvester carrying spice reaches its refinery and unloads within a bounded time.
//
// Stefan's 3v3 Civilization Wars seed, 2026-11-29: a Dune City harvester holding 584 spice shuttled
// between two spice tiles from cycle ~22500 to the end of the game and never delivered. Each time a
// tile emptied it was sent to the next one; Harvester::move()/checkPos() then took the cycles before
// navigate() requested that route, the search itself and the staged last step for a blocked route,
// dropped the harvesting job and searched again from wherever it stood (UnitBase::routeExhausted()).
//
// Every case runs production units on a 64x32 map, rock in the west (the refinery), sand in the
// east (the spice), for Harvester under each mod the runner names and RebelHarvester (Tornie only):
//  - route: sent from an empty tile to spice two tiles away while the path scheduler is held, the
//    harvester keeps its job and destination; released, it reaches the tile and harvests there;
//  - sparse: carrying 584 in a field of single spice tiles two apart, run by Game::updateGameState,
//    it fills, returns and unloads all of it within three game minutes;
//  - full: carrying a full load on spice, it returns and unloads within two game minutes.
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <mod/ModManager.h>
#include <sand.h>
#include <players/HumanPlayer.h>
#include <structures/StructureBase.h>
#include <units/Harvester.h>
#include <units/RebelHarvester.h>
#include <units/UnitBase.h>
#include <cstdlib>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace HarvesterDeliveryProbe {

inline void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("HARVESTER_DELIVERY_PROBE_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

constexpr int kSizeX = 64, kSizeY = 32, kRockEnd = 20;
const Coord kRefinery(10, 14);

struct Fixture {
    std::unique_ptr<Game> game;
    House* owner = nullptr;
    StructureBase* refinery = nullptr;
    UnitBase* harvester = nullptr;
    std::string label;

    Fixture(int item, const std::string& caseName) : label(resolveItemName(item) + "/" + caseName) {
        std::ostringstream map;
        map << "[BASIC]\nVersion=2\nTechLevel=8\n[MAP]\nSizeX=" << kSizeX << "\nSizeY=" << kSizeY << '\n';
        for(int y = 0; y < kSizeY; ++y) {
            map << std::setw(3) << std::setfill('0') << y << '=';
            for(int x = 0; x < kSizeX; ++x) map << (x < kRockEnd ? '%' : '-');
            map << '\n';
        }
        map << "[Player1]\nCredits=0\nBrain=Team1\n[Player2]\nCredits=0\nBrain=Team2\n";
        settings.general.playerName = "Harvest tester";
        game = std::make_unique<Game>();
        currentGame = game.get();
        GameInitSettings init("harvester-delivery.ini", map.str(), false, settings.gameOptions);
        init.randomSeed = 79;
        GameInitSettings::HouseInfo own(HOUSE_ATREIDES, 1);
        own.addPlayerInfo({"Harvest tester", "HumanPlayer"});
        init.addHouseInfo(own);
        GameInitSettings::HouseInfo foe(HOUSE_HARKONNEN, 2);
        foe.addPlayerInfo({"Enemy", "HumanPlayer"});
        init.addHouseInfo(foe);
        game->initGame(init);
        game->initializeGameLoop();
        owner = game->getHouse(HOUSE_ATREIDES);
        require(owner != nullptr && game->getHouse(HOUSE_HARKONNEN) != nullptr, label + ": fixture houses missing");
        refinery = owner->placeStructure(NONE_ID, Structure_Refinery, kRefinery.x, kRefinery.y, true, true);
        require(refinery != nullptr, label + ": cannot place the refinery");
        harvester = owner->createUnit(item, true);
        require(harvester != nullptr && harvester->getItemID() == item, label + ": cannot create the harvester");
        int units = 0;
        for(const UnitBase* unit : unitList) units += unit->getOwner() == owner;
        require(units == 1, label + ": the fixture house has units besides its harvester");
        SDL_Log("HARVESTER_DELIVERY_CASE_BEGIN: %s", label.c_str());
    }

    FixPoint cargo() const {
        return harvester->getItemID() == Unit_RebelHarvester
            ? static_cast<const RebelHarvester*>(harvester)->getAmountOfSpice()
            : static_cast<const Harvester*>(harvester)->getAmountOfSpice();
    }
    void setCargo(FixPoint amount) {
        if(harvester->getItemID() == Unit_RebelHarvester) static_cast<RebelHarvester*>(harvester)->setAmountOfSpice(amount);
        else static_cast<Harvester*>(harvester)->setAmountOfSpice(amount);
        require(cargo() == amount, label + ": cargo was not loaded");
    }
    bool harvesting() const {
        return harvester->getItemID() == Unit_RebelHarvester
            ? static_cast<const RebelHarvester*>(harvester)->harvestingMode
            : static_cast<const Harvester*>(harvester)->harvestingMode;
    }
    bool returning() const {
        return harvester->getItemID() == Unit_RebelHarvester
            ? static_cast<const RebelHarvester*>(harvester)->isReturning()
            : static_cast<const Harvester*>(harvester)->isReturning();
    }
    int capacity() const {
        return harvester->getItemID() == Unit_RebelHarvester ? HARVESTERMAXSPICE
            : static_cast<const Harvester*>(harvester)->getSpiceCapacity();
    }

    // Runs the whole game until the harvester has unloaded everything it carried, then reports the
    // cycles taken; fails when the bound passes first.
    Uint32 deliver(Uint32 bound) {
        const FixPoint before = owner->getHarvestedSpice();   // refined, before storage limits
        const Uint32 start = game->getGameCycleCount();
        bool returned = false;
        FixPoint carried = cargo();
        while(game->getGameCycleCount() - start < bound) {
            game->updateGameState();
            returned |= returning();
            carried = std::max(carried, cargo());
            if(returned && cargo() == 0 && owner->getHarvestedSpice() > before) break;
        }
        const Uint32 cycles = game->getGameCycleCount() - start;
        const int paid = (owner->getHarvestedSpice() - before).lround();
        SDL_Log("HARVESTER_DELIVERY_CASE: %s cycles=%u bound=%u returned=%d carried=%d cargo=%d paid=%d loc=(%d,%d) dest=(%d,%d) harvesting=%d",
            label.c_str(), cycles, bound, returned ? 1 : 0, carried.lround(), cargo().lround(), paid,
            harvester->getLocation().x, harvester->getLocation().y, harvester->getDestination().x,
            harvester->getDestination().y, harvesting() ? 1 : 0);
        require(returned && cargo() == 0 && cycles < bound,
                label + ": the harvester did not return and unload within " + std::to_string(bound) + " cycles");
        require(paid >= carried.lround() * static_cast<int>(owner->getSpiceIncomeMultiplier()) - 1,
                label + ": the refinery did not pay for the whole load");
        return cycles;
    }
};

void clearSpice() {
    for(int y = 0; y < kSizeY; ++y)
        for(int x = kRockEnd; x < kSizeX; ++x) currentGameMap->getTile(x, y)->setSpice(0);
}

// Sent to spice two tiles away while no route can be computed yet, it keeps its job.
void route(int item) {
    Fixture f(item, "route");
    clearSpice();
    const Coord from(34, 14), to(36, 14);
    currentGameMap->getTile(to)->setSpice(200);
    f.harvester->deploy(from);
    f.setCargo(584);
    f.harvester->doMove2Pos(to, false);
    require(f.harvesting() && f.harvester->getDestination() == to, f.label + ": the order to spice did not start harvesting");
    // Held scheduler: the request stays queued, as it does for a busy frame or a suspended search.
    for(int i = 0; i < 40; ++i) {
        f.harvester->update();
        ++f.game->gameCycleCount;
        require(f.harvesting() && f.harvester->getDestination() == to,
                f.label + ": a route not computed yet dropped the harvesting job (cycle " + std::to_string(i) + ")");
    }
    require(f.harvester->hasPendingPathRequest(), f.label + ": the queued route was not pending");
    int cycles = 0;
    while(cycles < 3000 && !(f.harvester->getLocation() == to && f.cargo() > 584)) {
        f.game->processPathRequests();
        f.harvester->update();
        ++f.game->gameCycleCount;
        ++cycles;
        require(f.harvesting() || f.returning(), f.label + ": the harvester lost its job on the way");
    }
    SDL_Log("HARVESTER_DELIVERY_CASE: %s cycles=%d loc=(%d,%d) cargo=%d", f.label.c_str(), cycles,
        f.harvester->getLocation().x, f.harvester->getLocation().y, f.cargo().lround());
    require(f.harvester->getLocation() == to && f.cargo() > 584, f.label + ": the harvester did not reach and harvest the spice");
}

// 584 cargo, single spice tiles two apart: the shuttle that never delivered.
void sparse(int item) {
    Fixture f(item, "sparse");
    clearSpice();
    for(int y = 8; y <= 20; y += 2)
        for(int x = 30; x <= 42; x += 2) currentGameMap->getTile(x, y)->setSpice(30);
    f.harvester->deploy(Coord(31, 14));
    f.setCargo(584);
    f.harvester->doSetAttackMode(HARVEST);
    f.deliver(MILLI2CYCLES(180 * 1000));
}

// A full load on spice goes home.
void full(int item) {
    Fixture f(item, "full");
    clearSpice();
    currentGameMap->getTile(36, 14)->setSpice(200);
    f.harvester->deploy(Coord(36, 14));
    f.setCargo(f.capacity());
    f.harvester->doSetAttackMode(HARVEST);
    f.deliver(MILLI2CYCLES(120 * 1000));
}

} // namespace HarvesterDeliveryProbe

int runHarvesterDeliveryProbe() {
    using namespace HarvesterDeliveryProbe;
    const char* mod = std::getenv("HARVESTER_DELIVERY_PROBE_MOD");
    require(mod != nullptr && ModManager::instance().setActiveMod(mod), "missing fixture mod");
    std::vector<int> items{Unit_Harvester};
    if(ModManager::instance().isTornieFamilyContentActive()) items.push_back(Unit_RebelHarvester);
    for(const int item : items) {
        route(item);
        sparse(item);
        full(item);
    }
    SDL_Log("HARVESTER_DELIVERY_PROBE_PASS: mod=%s route, sparse and full for %zu harvester kinds", mod, items.size());
    currentGame = nullptr;   // Each fixture owned its game.
    return -1;  // Leaves the host's menu loop, the same convention the stall probe uses.
}
