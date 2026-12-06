#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <Command.h>
#include <CommandManager.h>
#include <sand.h>
#include <FileClasses/INIFile.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <players/QuantBot.h>
#include <players/QuantBotConfig.h>
#include <structures/ZoneStructure.h>
#include <units/UnitBase.h>
#include <dunecity/ZoneGarrisonPolicy.h>
#include <dunecity/CityStructurePopulation.h>
#include <misc/IMemoryStream.h>
#include <misc/OMemoryStream.h>
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <SDL_log.h>
#include <cstdlib>
#include <map>
#include <functional>
#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace GarrisonHoldProbe {
constexpr int mapWidth = 64, mapHeight = 48;
SettingsClass::GameOptionsClass modOptions;
QuantBotConfig probeConfig;
std::string outputDirectory;

void require(bool ok, const std::string& why) {
    if(!ok) throw std::runtime_error(why);
}

std::string stylePath(bool hold, bool grow = false) {
    if(grow) return outputDirectory + (hold ? "/garrison-hold-grow-on.ini" : "/garrison-grow-on.ini");
    return outputDirectory + (hold ? "/garrison-hold-on.ini" : "/garrison-hold-off.ini");
}

std::string fixtureMap() {
    std::string text = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=8\n"
                       "[MAP]\nSizeX=" + std::to_string(mapWidth) + "\nSizeY=" + std::to_string(mapHeight) + "\n";
    for(int y = 0; y < mapHeight; ++y) {
        char key[16];
        std::snprintf(key, sizeof(key), "%03d=", y);
        text += key + std::string(mapWidth, '%') + "\n";
    }
    return text + "[Player1]\nCredits=0\nBrain=Team1\n[Player2]\nCredits=0\nBrain=Team2\n"
        "[UNITS]\nID001=Player1,MCV,256,0,64,Guard\nID002=Player2,MCV,256,"
        + std::to_string(mapWidth * mapHeight - 1) + ",64,Guard\n";
}

struct Fixture {
    std::string name;
    std::unique_ptr<Game> game;
    House* own = nullptr;
    House* enemy = nullptr;
    QuantBot* bot = nullptr;
    HumanPlayer* human = nullptr;
    Player* opponent = nullptr;
    int controllerPasses = 0;

    Fixture(std::string label, bool hold, bool permission = true, bool defaultHold = false,
            bool sharedHuman = false, bool configuredTactics = false, bool grow = false) : name(std::move(label)) {
        getQuantBotConfig() = probeConfig;
        auto rules = modOptions;
        rules.garrisoningAndCapturing = permission;
        rules.fogOfWar = false;
        rules.startWithExploredMap = true;
        rules.concreteRequired = false;
        rules.immortalHumanPlayer = false;
        rules.instantBuild = false;
        GameInitSettings init("garrison-hold.ini", fixtureMap(), "Garrison Hold probe", true, rules);
        init.randomSeed = 20261128;
        GameInitSettings::HouseInfo owners(HOUSE_HARKONNEN, 1);
        owners.addPlayerInfo({"Hold QuantBot", "qBotBrutal"});
        if(sharedHuman) owners.addPlayerInfo({"Hold human", HUMANPLAYERCLASS});
        init.addHouseInfo(owners);
        GameInitSettings::HouseInfo observer(HOUSE_ATREIDES, 2);
        observer.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
        init.addHouseInfo(observer);
        pLocalPlayer = nullptr;
        pLocalHouse = nullptr;
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true;
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        own = game->getHouse(HOUSE_HARKONNEN);
        enemy = game->getHouse(HOUSE_ATREIDES);
        require(own && enemy && game->isCitySimEnabled(), name + ": real city houses missing");
        for(const auto& player : own->getPlayerList()) {
            if(auto* q = dynamic_cast<QuantBot*>(player.get())) bot = q;
            if(auto* h = dynamic_cast<HumanPlayer*>(player.get())) human = h;
        }
        opponent = game->getPlayerByName(settings.general.playerName);
        require(bot && opponent && pLocalHouse == enemy && bool(human) == sharedHuman,
                name + ": real controller roster differs");
        auto config = std::make_shared<QuantBotConfig>(probeConfig);
        auto& force = config->force;
        force.zoneGarrison = force.zoneFrontGarrison = force.zoneGarrisonReinforce = configuredTactics;
        force.zoneCaptureRaid = force.zoneCaptureLevy = force.zoneCaptureChain = configuredTactics;
        // Exercise the same INI overlay used by per-house @style and CLI experiment arms.
        if(!defaultHold) require(config->applyOverrides(stylePath(hold, grow)), name + ": per-house style missing");
        bot->configOverride = config;
        bot->setRole(AIRole::Both);
        require(bot->getRole() == AIRole::Both && bot->botConfig().force.garrisonHold == hold
                    && bot->botConfig().force.garrisonGrowRelease == grow
                    && !getQuantBotConfig().force.garrisonHold && !getQuantBotConfig().force.garrisonGrowRelease,
                name + ": raw per-house Hold/GrowRelease leaked into the global/control config");
        require(ZoneStructure::garrisonsEnabled() == permission, name + ": effective core permission differs");
        if(permission) require(bot->wantsGarrisonTactic(false), name + ": bundled tactics did not activate");
        for(House* house : {own, enemy}) {
            house->startingCredits = house->storedCredits = house->cityCredits = 0;
            house->enforceCreditCeiling();
        }
    }

    ~Fixture() {
        std::fflush(stdout); // Finish the observation before teardown can emit native events.
        game.reset();
        currentGame = nullptr;
        pLocalPlayer = nullptr;
        pLocalHouse = nullptr;
    }

    UnitBase* unit(Uint32 id) const {
        return dynamic_cast<UnitBase*>(game->getObjectManager().getObject(id));
    }
    ZoneStructure* zone(Uint32 id) const {
        return dynamic_cast<ZoneStructure*>(game->getObjectManager().getObject(id));
    }
    bool inside(Uint32 id, const ZoneStructure* target) const {
        return target && std::find(target->getGarrison().begin(), target->getGarrison().end(), id)
            != target->getGarrison().end();
    }
    void queue(const Command& command) { game->getCommandManager().addCommand(command); }
    void step() {
        const Uint32 before = game->getGameCycleCount();
        const auto timer = bot->attackTimer;
        const bool both = bot->getRole() == AIRole::Both;
        game->updateGameState();
        require(game->getGameCycleCount() > before, name + ": native game cycle did not advance");
        // A changed production attack timer witnesses a real unit-policy pass, after
        // updateZoneGarrisons(), rather than estimating passes from elapsed wall/cycle time.
        if(both && bot->attackTimer != timer) ++controllerPasses;
    }
    template<class F> bool until(int seconds, F done) {
        const Uint32 end = game->getGameCycleCount() + MILLI2CYCLES(seconds * 1000);
        while(game->getGameCycleCount() < end) {
            if(done()) return true;
            step();
        }
        return done();
    }
    void run(int seconds) { until(seconds, [] { return false; }); }
    ZoneStructure* addZone(House* house, int kind, Coord at, int level = 2) {
        const Coord size = getStructureSize(kind);
        for(int y = at.y; y < at.y + size.y; ++y) for(int x = at.x; x < at.x + size.x; ++x) {
            require(currentGameMap->tileExists(x, y) && !currentGameMap->getTile(x, y)->hasAGroundObject(),
                    name + ": occupied fixture footprint");
            currentGameMap->getTile(x, y)->setType(Terrain_Rock);
        }
        auto* result = dynamic_cast<ZoneStructure*>(house->placeStructure(NONE_ID, kind, at.x, at.y, true, true));
        require(result != nullptr, name + ": real zone placement failed");
        result->setStartingLevel(level);
        result->setVisible(VIS_ALL, true);
        return result;
    }
    UnitBase* spawn(House* house, int kind, Coord at) {
        auto* result = house->createUnit(kind, true);
        require(result && currentGameMap->tileExists(at)
                    && !currentGameMap->getTile(at)->hasANonInfantryGroundObject(), name + ": invalid unit deployment");
        result->deploy(at);
        result->setVisible(VIS_ALL, true);
        require(result->isActive() && result->getHealth() > 0, name + ": real unit did not deploy");
        return result;
    }
    // Main's GarrisonHoldRadius (after Stefan, 2026-11-29: "you will notice many r/i/c far behind enemy
    // lines do not get evacuated still"): Hold keeps a density-3 lot only with a visible hostile within
    // 30 tiles. A stopped, unarmed enemy MCV within 30 tiles of each NEAR lot and beyond 12 of every lot
    // is neither a threat nor GrowRelease contact; FAR lots are more than 30 tiles from it.
    void held(const ZoneStructure* target, const std::vector<Uint32>& ids) const {
        require(target && target->getGarrisonSize() == int(ids.size()), name + ": original occupancy changed");
        for(Uint32 id : ids) {
            const auto* man = unit(id);
            require(inside(id, target) && man && man->getHealth() > 0 && !man->isActive() && man->isPickedUp(),
                    name + ": an original live ID is no longer physically hidden inside");
        }
    }
    std::vector<Uint32> occupy(ZoneStructure* target, int count, bool mixed = false, bool troopers = false) {
        const AIRole saved = bot->getRole();
        bot->setRole(AIRole::Builder); // Setup only: restored before any treatment observation.
        std::vector<Uint32> ids;
        for(int i = 0; i < count; ++i) {
            auto* man = spawn(own, troopers || (mixed && i % 2) ? Unit_Trooper : Unit_Soldier,
                              target->getLocation() + Coord(-1, i % 2));
            ids.push_back(man->getObjectID());
            queue(Command(bot->getPlayerID(), CMD_INFANTRY_CAPTURE, man->getObjectID(), target->getObjectID()));
        }
        require(until(10, [&] { return target->getGarrisonSize() == count; }), name + ": native Capture setup never entered");
        held(target, ids);
        bot->setRole(saved);
        require(bot->getRole() == AIRole::Both, name + ": policy observation was not restored to Both");
        return ids;
    }
};
} // namespace GarrisonHoldProbe
int runGarrisonHoldProbe() {
    using namespace GarrisonHoldProbe;
    require(ModManager::instance().setActiveMod("dunecity"),"Missing dunecity mod");
    modOptions=ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    probeConfig=getQuantBotConfig();
    probeConfig.force.garrisonHold=false;
    probeConfig.force.garrisonGrowRelease=false;
    getQuantBotConfig()=probeConfig;
    outputDirectory=std::getenv("SCENARIO_OUT");
    std::ofstream(stylePath(true)) << "[Force Concentration]\nGarrisonHold=1\nGarrisonGrowRelease=0\n";
    Fixture f("rear-release",true);
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* lot=f.addZone(f.own,Structure_ZoneResidential,{16,8},3);
    const auto ids=f.occupy(lot,lot->getGarrisonCapacity(),true);
    const bool released=f.until(60,[&] { return lot->getGarrisonSize()==0; });
    bool alive=true;
    for(Uint32 id:ids) {
        const auto* unit=f.unit(id);
        alive &= unit && unit->getHealth()>0 && unit->isActive() && !unit->isPickedUp();
    }
    require(released && alive,"Rear-zone occupants were lost or remained garrisoned instead of rejoining the army");
    SDL_Log("SCENARIO_PASS: garrison_release occupants=%zu",ids.size());
    return MENU_QUIT_DEFAULT;
}

// After Stefan, 2026-12-06 ("game should win if only buildings left for a player have been
// captured"): a Deviator's capture ran out while the soldier sheltered in the deviating house's
// zone. That soldier was the beaten house's last unit, so the game must end as a win.
int runGarrisonCaptureWinProbe() {
    using namespace GarrisonHoldProbe;
    require(ModManager::instance().setActiveMod("dunecity"),"Missing dunecity mod");
    modOptions=ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    probeConfig=getQuantBotConfig();
    Fixture f("capture-win",false,true,true);
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* lot=f.addZone(f.enemy,Structure_ZoneResidential,{16,8},3);
    auto* man=f.spawn(f.own,Unit_Soldier,lot->getLocation()+Coord(-1,0));
    const Uint32 id=man->getObjectID();
    man->deviate(f.enemy);
    UnitBase* mcv=nullptr;
    for(UnitBase* unit:unitList) if(unit->getOwner()==f.own && unit->getItemID()==Unit_MCV) mcv=unit;
    require(mcv!=nullptr,"Beaten house has no starting MCV to remove");
    mcv->setVisible(VIS_ALL,false); // no surviving crew
    mcv->destroy();
    f.queue(Command(f.opponent->getPlayerID(),CMD_INFANTRY_CAPTURE,id,lot->getObjectID()));
    require(f.until(10,[&] { return f.inside(id,lot); }),"Deviated soldier never sheltered in the deviating house's zone");
    require(f.own->getNumStructures()==0 && !f.game->isGameFinished(),"Game ended before the capture ran out");
    const bool finished=f.until(150,[&] { return f.game->isGameFinished(); });
    const auto* trapped=f.unit(id);
    require(trapped && trapped->getOwner()==f.own && f.inside(id,lot),"Soldier did not revert while sheltered inside");
    require(finished && f.game->hasWon(),"Beaten house's last soldier, sheltered in a zone it lost, kept the game running");
    SDL_Log("SCENARIO_PASS: garrison_capture_win cycle=%u",f.game->getGameCycleCount());
    return MENU_QUIT_DEFAULT;
}
