#include <Command.h>
#include <CommandManager.h>
#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <mod/ModManager.h>
#include <players/Player.h>
#include <players/QuantBot.h>
#include <structures/RepairYard.h>
#include <structures/ZoneStructure.h>
#include <GameInterface.h>
#include <GUI/ObjectInterfaces/UnitInterface.h>
#include <GUI/ObjectInterfaces/MultiUnitInterface.h>
#include <GUI/ObjectInterfaces/ZoneStructureInterface.h>
#include <misc/Hotkeys.h>
#include <misc/FileSystem.h>
#include <Menu/CustomGameMenu.h>
#include <Menu/CustomGamePlayers.h>
#include <Menu/PlaySetup.h>
#include <players/PlayerFactory.h>
#include <units/Carryall.h>
#include <units/GroundUnit.h>
#include <units/InfantryBase.h>
#include <dunecity/CitySimulation.h>
#include <dunecity/HospitalCare.h>
#include <sand.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace HospitalCareProbe {

namespace HC = DuneCity::HospitalCare;
using DuneCity::HospitalTrip;

constexpr int kMapSize = 64;
std::string gOut;
SettingsClass::GameOptionsClass gModOptions;
std::ofstream gChecks;

void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("HOSPITAL_CARE_PROBE_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}
std::string fixtureMap(int players = 2) {
    std::string data = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTimeOut=0\nTechLevel=8\n[MAP]\nSizeX="
                       + std::to_string(kMapSize) + "\nSizeY=" + std::to_string(kMapSize) + "\n";
    for(int row = 0; row < kMapSize; ++row) {
        char key[16];
        std::snprintf(key, sizeof(key), "%03d=", row);
        data += key + std::string(kMapSize, '%') + "\n";
    }
    // MCVs keep the houses alive, far from everything.
    data += "[Player1]\nCredits=5000\nQuota=0\n[Player2]\nCredits=5000\nQuota=0\n"
            + std::string(players > 2 ? "[Player3]\nCredits=5000\nQuota=0\n" : "")
            + "[UNITS]\nID001=Player1,MCV,256,0,64,Area Guard\nID002=Player2,MCV,256,"
            + std::to_string(kMapSize * kMapSize - 1) + ",64,Area Guard\n"
            + (players > 2 ? "ID003=Player3,MCV,256," + std::to_string((kMapSize - 1) * kMapSize) + ",64,Area Guard\n" : "");
    return data;
}

/// Atreides is the human tester; Harkonnen an AI Player house (no QuantBot), or with \a aiClass
/// another AI player class. With \a ally, Ordos joins Atreides' team as a support QuantBot (fixtureMap(3)).
std::unique_ptr<Game> newGame(const std::string& mapData, int seed, bool hospitalCare,
                              const std::string& aiClass = "AIPlayer:hard", bool slowCityYear = true, bool ally = false) {
    auto options = gModOptions;
    options.hospitalCare = hospitalCare;
    options.slowCityYear = slowCityYear;
    options.immortalHumanPlayer = false;
    GameInitSettings init("hospital-care.ini", mapData, "Hospital care", true, options);
    init.randomSeed = seed;
    GameInitSettings::HouseInfo human(HOUSE_ATREIDES, 1);
    human.addPlayerInfo({"Hospital tester", "HumanPlayer"});
    init.addHouseInfo(human);
    GameInitSettings::HouseInfo ai(HOUSE_HARKONNEN, 2);
    ai.addPlayerInfo({"Hospital AI", aiClass});
    init.addHouseInfo(ai);
    if(ally) {
        GameInitSettings::HouseInfo friendHouse(HOUSE_ORDOS, 1);
        friendHouse.addPlayerInfo({"Hospital ally", "qBotSupportHard"});
        init.addHouseInfo(friendHouse);
    }

    auto game = std::make_unique<Game>();
    currentGame = game.get();
    game->bReplay = true; // Private fixture, never a public match-analytics sample.
    game->initGame(init);
    game->bReplay = false;
    game->initializeGameLoop();
    require(game->isCitySimEnabled(), "The fixture is not a city game");
    require(game->getGameInitSettings().getGameOptions().hospitalCare == hospitalCare,
            "The game did not keep its Hospital Care rule");
    require(game->getHouse(HOUSE_HARKONNEN)->isAI(), "The second house is not an AI house");
    return game;
}

DuneCity::HospitalCareState& care() { return currentGame->getCitySimulation()->hospitalCare(); }

ZoneStructure* zone(Uint32 id) {
    return dynamic_cast<ZoneStructure*>(currentGame->getObjectManager().getObject(id));
}

Uint32 placeHospital(House* house, Coord at) {
    auto* z = dynamic_cast<ZoneStructure*>(house->placeStructure(NONE_ID, Structure_ZoneResidential, at.x, at.y, true, true));
    require(z != nullptr, "Could not place a Residential zone");
    z->setVisible(VIS_ALL, true);
    z->setCivicOverlay(ZoneStructure::CivicOverlay::Hospital);
    auto overlays = care().overlays();
    overlays.emplace_back(z->getObjectID(), static_cast<uint8_t>(ZoneStructure::CivicOverlay::Hospital));
    care().setOverlays(overlays);
    return z->getObjectID();
}

/// The fixture's Hospitals stay Hospitals, as a populated city's would.
void keep(const std::vector<Uint32>& hospitals) {
    auto overlays = care().overlays();
    for(Uint32 id : hospitals) {
        auto* z = zone(id);
        if(!z) continue;
        z->setCivicOverlay(ZoneStructure::CivicOverlay::Hospital);
        const auto entry = std::make_pair(id, static_cast<uint8_t>(ZoneStructure::CivicOverlay::Hospital));
        if(std::find(overlays.begin(), overlays.end(), entry) == overlays.end()) overlays.push_back(entry);
    }
    care().setOverlays(overlays);
}

void step(Game& game, const std::vector<Uint32>& hospitals, int cycles = 1) {
    for(int i = 0; i < cycles; ++i) {
        game.updateGameState();
        keep(hospitals);
    }
}

GroundUnit* soldier(House* house, Coord at, int health, int item = Unit_Soldier) {
    auto* unit = dynamic_cast<GroundUnit*>(house->createUnit(item, true));
    require(unit != nullptr, "Could not create the soldier");
    unit->deploy(at);
    unit->setVisible(VIS_ALL, true);
    unit->setHealth(FixPoint(health));
    unit->doSetAttackMode(GUARD);
    return unit;
}

GroundUnit* unitByID(Uint32 id) {
    return dynamic_cast<GroundUnit*>(currentGame->getObjectManager().getObject(id));
}

void order(Game& game, Uint32 unitID) {
    game.getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_SENDTOREPAIR, unitID));
}

bool beside(const ZoneStructure* z, const Coord& at) {
    const Coord& o = z->getLocation();
    const bool ring = at.x >= o.x - 1 && at.x <= o.x + 2 && at.y >= o.y - 1 && at.y <= o.y + 2;
    const bool in = at.x >= o.x && at.x < o.x + 2 && at.y >= o.y && at.y < o.y + 2;
    return ring && !in;
}
void finish(std::unique_ptr<Game>& game) {
    if(game) {
        game->unselectAll(game->selectedList);
        game->selectedList.clear();
    }
    game.reset();
    currentGame = nullptr;
    pLocalHouse = nullptr;
    pLocalPlayer = nullptr;
}
ObjectInterface* select(Game& game, const std::vector<Uint32>& ids) {
    require(game.pInterface != nullptr, "The game has no interface");
    game.unselectAll(game.selectedList);
    game.selectedList.clear();
    for(Uint32 id : ids) {
        game.selectedList.insert(id);
        game.getObjectManager().getObject(id)->setSelected(true);
    }
    game.selectionChanged();
    game.pInterface->updateObjectInterface();
    ObjectInterface* panel = game.pInterface->pObjectContainer;
    require(panel != nullptr && panel->update(), "Selecting the soldiers opened no unit panel");
    return panel;
}

void clickButton(Widget& button) {
    button.handleMouseLeft(2, 2, true);
    button.handleMouseLeft(2, 2, false);
}
} // namespace HospitalCareProbe
int runHospitalCareProbe() {
    using namespace HospitalCareProbe;
    require(ModManager::instance().setActiveMod("dunecity"), "Missing dunecity mod");
    settings.general.playerName="Hospital tester";
    gModOptions=ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    gModOptions.garrisoningAndCapturing=false;
    gModOptions.woundedInfantrySeekHospital=false;
    auto game=newGame(fixtureMap(),21,true);
    House* owner=game->getHouse(HOUSE_ATREIDES);
    const std::vector<Uint32> hospitals{placeHospital(owner,Coord(20,20))};
    auto* yard=dynamic_cast<RepairYard*>(owner->placeStructure(NONE_ID,Structure_RepairYard,30,30,true,true));
    require(yard!=nullptr,"Could not place Repair Yard");
    auto* wounded=soldier(owner,Coord(34,34),1);
    wounded->setHealth(FixPoint(std::max(1,wounded->getMaxHealth()/4)));
    const Uint32 id=wounded->getObjectID();
    step(*game,hospitals,2);
    auto* panel=dynamic_cast<UnitInterface*>(select(*game,{id}));
    require(panel && panel->orders.orders[UnitOrders::Repair].isVisible()
                && panel->orders.orders[UnitOrders::Repair].isEnabled(),
            "Wounded soldier cannot request Hospital care from its panel");
    clickButton(panel->orders.orders[UnitOrders::Repair]);
    bool healed=false, treated=false;
    for(int i=0;i<20000 && !healed;++i) {
        step(*game,hospitals);
        const auto* trip=care().trip(id);
        const auto* unit=unitByID(id);
        treated |= trip && trip->hospitalID==hospitals[0] && trip->stage==HospitalTrip::Stage::Healing
            && unit && beside(zone(hospitals[0]),unit->getLocation());
        healed=treated && unit && !trip && unit->getHealth()==unit->getMaxHealth();
    }
    require(healed && yard->getNumBookings()==0,"Soldier did not walk to Hospital, heal fully, and leave");
    finish(game);
    SDL_Log("SCENARIO_PASS: hospital_heals");
    return MENU_QUIT_DEFAULT;
}
