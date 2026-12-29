#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <players/Player.h>
#include <mod/ModManager.h>
#include <sand.h>
#include <misc/IMemoryStream.h>
#include <misc/OMemoryStream.h>
#include <structures/StructureBase.h>
#include <structures/Refinery.h>
#include <structures/Worfinery.h>
#include <units/Carryall.h>
#include <units/Harvester.h>
#include <units/HarvesterHelpers.h>
#include <Network/GameInitSettingsPolicy.h>
#include <Map.h>
#include <Tile.h>
#include <SpiceIncome.h>

#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace SpiceIncomeProbe {

void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("SPICE_INCOME_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

/// Somewhere on the map with room for a refinery and a deploy spot next to it.
Coord findClearArea(int width, int height) {
    for(int y = 1; y + height < currentGameMap->getSizeY(); ++y) {
        for(int x = 1; x + width < currentGameMap->getSizeX(); ++x) {
            bool clear = true;
            for(int dy = 0; dy < height && clear; ++dy) {
                for(int dx = 0; dx < width && clear; ++dx) {
                    if(currentGameMap->getTile(x + dx, y + dy)->hasAGroundObject()) clear = false;
                }
            }
            if(clear) return Coord(x, y);
        }
    }
    return Coord::Invalid();
}

/// Keeps the measured house out of reach of anything that could earn or spend behind the
/// fixture's back: its controllers are parked, its power charge is pushed out, and its storage
/// is wide enough that nothing is lost unless a scenario wants it to be.
struct QuietHouse {
    House* house;
    std::list<std::unique_ptr<Player>> players;
    int capacity;
    Uint32 winFlags;

    explicit QuietHouse(House* measured, int storage = 4 * HARVESTERMAXSPICE * 10)
     : house(measured), players(std::move(measured->players)),
       capacity(measured->capacity), winFlags(currentGame->winFlags) {
        house->capacity = storage;
        house->powerUsageTimer = MILLI2CYCLES(15 * 1000);
        // A quota win would end the match in the middle of a measurement.
        currentGame->winFlags = 0;
    }
    ~QuietHouse() {
        house->players = std::move(players);
        house->capacity = capacity;
        currentGame->winFlags = winFlags;
    }

    void resetCredits() {
        house->storedCredits = 0;
        house->startingCredits = 0;
        house->cityCredits = 0;
        house->harvestedSpice = 0;
        house->oldCredits = 0;
    }
};

/// One measured delivery.
struct Delivery {
    FixPoint cargoDelivered;    ///< what physically left the harvester
    FixPoint creditsGained;     ///< what the house was paid for it
    FixPoint grossGained;       ///< what the harvested-spice statistic recorded
    int ticks;                  ///< how many refinery updates it took
};

/**
    Unloads \a cargo through the real structure, stopping early after \a maxTicks so an
    interrupted delivery can be measured too.
*/
Delivery unload(House* house, StructureBase* structure, UnitBase* harvester,
                FixPoint cargo, int maxTicks = 100000) {
    // Release whatever the structure is still holding, the way a finished delivery does in a
    // match: with no cargo left there is nothing to pay for, so this cannot disturb the
    // measurement, and a Worfinery will not accept a new harvester until it has let go.
    harvesterSetAmountOfSpice(harvester, 0);
    structure->update();

    harvesterSetAmountOfSpice(harvester, cargo);
    if(auto* refinery = dynamic_cast<Refinery*>(structure)) {
        refinery->assignHarvester(static_cast<TrackedUnit*>(harvester));
    } else if(auto* worfinery = dynamic_cast<Worfinery*>(structure)) {
        require(worfinery->receiveHarvester(static_cast<TrackedUnit*>(harvester)),
                "The Worfinery refused the fixture harvester");
    } else {
        require(false, "Unknown fixture structure");
    }

    const FixPoint creditsBefore = house->getStoredCredits();
    const FixPoint grossBefore = house->getHarvestedSpice();
    Delivery result{0, 0, 0, 0};
    for(int tick = 0; tick < maxTicks; ++tick) {
        if(harvesterGetAmountOfSpice(harvester) <= 0) break;
        structure->update();
        result.ticks++;
    }
    result.cargoDelivered = cargo - harvesterGetAmountOfSpice(harvester);
    result.creditsGained = house->getStoredCredits() - creditsBefore;
    result.grossGained = house->getHarvestedSpice() - grossBefore;
    return result;
}

} // namespace SpiceIncomeProbe
int runSpiceIncomeProbe() {
    using namespace SpiceIncomeProbe;
    require(ModManager::instance().setActiveMod("dunecity"),"Missing dunecity mod");
    auto options=ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.concreteRequired=false;options.fogOfWar=false;
    std::string map="[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=8\n[MAP]\nSizeX=32\nSizeY=32\n";
    for(int y=0;y<32;++y) { char row[16];std::snprintf(row,sizeof(row),"%03d=",y);map+=row+std::string(32,'%')+"\n"; }
    map+="[Harkonnen]\nCredits=10000\n[Atreides]\nCredits=10000\n[UNITS]\n"
        "ID001=Harkonnen,MCV,256,0,64,Guard\nID002=Atreides,MCV,256,1023,64,Guard\n";
    GameInitSettings init("spice-income.ini",map,true,options);
    init.randomSeed=42;
    for(int h=0;h<2;++h) {
        GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h),h+1);
        info.addPlayerInfo({h==0 ? settings.general.playerName : "Other harvester","HumanPlayer"});
        info.spiceIncomeMultiplier=2;init.addHouseInfo(info);
    }
    auto game=std::make_unique<Game>();currentGame=game.get();game->bReplay=true;game->initGame(init);
    game->bReplay=false;game->initializeGameLoop();
    House* own=game->getHouse(HOUSE_HARKONNEN);
    auto* refinery=own->placeStructure(NONE_ID,Structure_Refinery,10,10,true,true);
    auto* worker=own->createUnit(Unit_Harvester,true);
    require(refinery && worker,"Could not place Refinery and Harvester");
    worker->deploy(Coord(14,10));
    Delivery result;
    const FixPoint cargo=FixPoint(100);
    {
        QuietHouse quiet(own);quiet.resetCredits();own->producedPower=1000000;
        result=unload(own,refinery,worker,cargo);
    }
    require(result.cargoDelivered==cargo && result.ticks>0,"Refinery did not unload the real Harvester");
    require(result.creditsGained==cargo*2 && result.grossGained==cargo*2,"Delivery did not pay the house's configured spice rate");
    // A refinery can book a delivery carryall that is already on its way off the map. That booking must only be
    // released once.
    auto* carryall=dynamic_cast<Carryall*>(own->createUnit(Unit_Carryall,true));
    require(carryall,"Could not create a Carryall");
    carryall->deploy(Coord(1,10));
    carryall->aDropOfferer=carryall->droppedOffCargo=true;
    const int booked=refinery->getHarvesterDropoffBookings();
    carryall->setTarget(refinery);
    require(refinery->getHarvesterDropoffBookings()==booked+1,"The Carryall did not book the Refinery");
    carryall->realX=-2*TILESIZE;
    require(!carryall->update(),"The Carryall did not leave the map");
    require(refinery->getHarvesterDropoffBookings()==booked,"The Carryall released its booking more than once");

    // Regression (spriteissue.dls): a Harvester standing idle (!moving && !justStoppedMoving) on a
    // Refinery tile targeting that Refinery used to stay frozen there forever (unclickable because
    // Tile::getGroundObject() returns the Refinery), both while the Refinery was occupied and after
    // it became free.
    auto* parked = dynamic_cast<Harvester*>(own->createUnit(Unit_Harvester, true));
    require(parked, "Could not create parked Harvester");
    const Coord bayTile = refinery->getLocation() + Coord(2, 0);
    auto tileHasObject = [](const Coord& pos, Uint32 id) {
        for(Uint32 occ : currentGameMap->getTile(pos)->assignedNonInfantryGroundObjectList) {
            if(occ == id) return true;
        }
        return false;
    };

    // Case 1: Refinery is occupied; parked Harvester must step off the refinery footprint.
    harvesterSetAmountOfSpice(worker, FixPoint(200));
    static_cast<Refinery*>(refinery)->assignHarvester(static_cast<TrackedUnit*>(worker));
    require(!refinery->isHarvesterDropoffFree(), "Refinery should be occupied for parked-harvester check");
    parked->deploy(bayTile);
    parked->setAmountOfSpice(FixPoint(374));
    parked->setGuardPoint(Coord(20, 20));
    parked->doMove2Object(refinery);
    parked->destination = bayTile;
    parked->moving = false;
    parked->justStoppedMoving = false;
    for(int tick = 0; tick < 180; ++tick) {
        game->updateGameState();
        if(parked->isActive() && parked->getLocation() != bayTile && !tileHasObject(bayTile, parked->getObjectID())) {
            break;
        }
    }
    require(parked->isActive()
            && currentGameMap->getTile(parked->getLocation())->getGroundObject() != refinery
            && !tileHasObject(bayTile, parked->getObjectID()),
            "Harvester parked on an occupied Refinery stayed stuck on top of the building");

    // Case 2: Refinery is free; parked Harvester on its bay tile must dock and enter instead of freezing.
    harvesterSetAmountOfSpice(worker, 0);
    refinery->update();
    require(refinery->isHarvesterDropoffFree(), "Refinery did not free up after unloading");
    currentGameMap->removeObjectFromMap(parked->getObjectID());
    parked->deploy(bayTile);
    parked->setAmountOfSpice(FixPoint(100));
    parked->doMove2Object(refinery);
    parked->destination = bayTile;
    parked->moving = false;
    parked->justStoppedMoving = false;
    for(int tick = 0; tick < 10; ++tick) {
        game->updateGameState();
        if(!parked->isActive()) break;
    }
    require(!parked->isActive() && !refinery->isHarvesterDropoffFree()
            && refinery->getContainedHarvesterUnit() == parked
            && !tileHasObject(bayTile, parked->getObjectID()),
            "Harvester parked on a free Refinery did not dock into it");

    game.reset();currentGame=nullptr;pLocalHouse=nullptr;pLocalPlayer=nullptr;
    SDL_Log("SCENARIO_PASS: spice_income");return MENU_QUIT_DEFAULT;
}
