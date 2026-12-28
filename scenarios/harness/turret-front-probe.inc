#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <ObjectManager.h>
#include <mod/ModManager.h>
#include <players/Player.h>
#include <players/QuantBot.h>
#include <players/QuantBotConfig.h>
#include <players/TurretFrontPolicy.h>
#include <structures/BuilderBase.h>
#include <structures/StructureBase.h>
#include <structures/TurretBase.h>
#include <units/UnitBase.h>
#include <sand.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace TurretFrontProbe {

constexpr int kMapX = 128, kMapY = 64;
std::string gOut;
SettingsClass::GameOptionsClass gModOptions;
std::ofstream gChecks;

void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("TURRET_FRONT_PROBE_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

std::string fixtureMap() {
    std::string data = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTimeOut=0\nTechLevel=8\n[MAP]\nSizeX="
                       + std::to_string(kMapX) + "\nSizeY=" + std::to_string(kMapY) + "\n";
    for(int row = 0; row < kMapY; ++row) {
        char key[16];
        std::snprintf(key, sizeof(key), "%03d=", row);
        data += key + std::string(kMapX, '%') + "\n";
    }
    // The idle human keeps an MCV in its far corner; the bot has no authored starting units.
    // Ordinary producers can buy MCVs; newGame() caps the far case at its one fixed yard.
    data += "[Player1]\nCredits=30000\nQuota=0\n[Player2]\nCredits=0\nQuota=0\n"
            "[UNITS]\nID001=Player2,MCV,256," + std::to_string(kMapX * kMapY - 1) + ",64,Area Guard\n";
    return data;
}

struct Fixture {
    std::unique_ptr<Game> game;
    House* own = nullptr;
    House* enemy = nullptr;
    QuantBot* bot = nullptr;
    std::shared_ptr<QuantBotConfig> config;
};

/// Atreides: a Brutal QuantBot with 30,000 credits; Harkonnen: the idle human tester's house.
Fixture newGame(bool front, bool advance, bool creep, bool retire, bool drill = false, bool fireOnBuildings = false, bool fixedBase = false) {
    Fixture f;
    auto options = gModOptions;
    options.turretsFireOnBuildings = fireOnBuildings;
    options.immortalHumanPlayer = false;
    options.instantBuild = true;          // the probe tests where turrets go, not how fast they build
    // The far negative case promises one stationary base. Ordinary MCVs otherwise found a
    // new yard beside the enemy (observed at 106,16 by cycle 4289), invalidating that promise.
    if(fixedBase) options.maximumNumberOfConstructionYardsOverride = 1;
    options.fogOfWar = false;
    options.startWithExploredMap = true;
    GameInitSettings init("turret-front.ini", fixtureMap(), "Turret front", true, options);
    init.randomSeed = 20261127;
    GameInitSettings::HouseInfo bot(HOUSE_ATREIDES, 1);
    bot.addPlayerInfo({"Turret bot", "qBotBrutal"});
    init.addHouseInfo(bot);
    GameInitSettings::HouseInfo human(HOUSE_HARKONNEN, 2);
    human.addPlayerInfo({"Turret tester", "HumanPlayer"});
    init.addHouseInfo(human);

    f.game = std::make_unique<Game>();
    currentGame = f.game.get();
    f.game->bReplay = true; // Private fixture, never a public match-analytics sample.
    f.game->initGame(init);
    f.game->bReplay = false;
    f.game->initializeGameLoop();
    f.own = f.game->getHouse(HOUSE_ATREIDES);
    f.enemy = f.game->getHouse(HOUSE_HARKONNEN);
    require(f.own && f.enemy, "The fixture houses are missing");
    for(const auto& player : f.own->getPlayerList())
        if(auto* q = dynamic_cast<QuantBot*>(player.get())) f.bot = q;
    require(f.bot != nullptr, "Atreides has no QuantBot");
    f.config = std::make_shared<QuantBotConfig>(f.bot->botConfig());
    f.config->force.frontTurrets = front;
    f.config->force.advancingTurrets = advance;
    f.config->force.turretCreep = creep;
    f.config->force.rearTurretRetire = retire;
    f.config->force.turretDrill = drill;
    // EconomyFirst (default on since 2026-11-28) is pinned off: this fixture is a city game with no harvesting
    // economy and a 5,000-credit top-up, i.e. a no-spice poverty start, so the switch would build yards and zones
    // toward the cases' units (reinforce-far's Quads, 20 tiles from every own building, stopped being far at
    // 54a8a1189) and hold the bot's cash. The probe tests the turret rules alone; economy_first tests that switch.
    f.config->force.economyFirst = false;
    f.bot->configOverride = f.config;
    require(f.game->getGameInitSettings().getGameOptions().turretsFireOnBuildings == fireOnBuildings,
            "The game did not keep its Turrets Can Fire On Buildings rule");
    require(f.bot->frontTurretsEnabled() == front && f.bot->advancingTurretsEnabled() == advance
            && f.bot->turretCreepEnabled() == creep && f.bot->rearTurretRetireEnabled() == retire
            && f.bot->turretDrillEnabled() == drill,
            "The switches do not read the bot's config (a DUNECITY_TEST_* override is set?)");
    return f;
}

StructureBase* place(House* house, int item, int x, int y) {
    auto* structure = house->placeStructure(NONE_ID, item, x, y, true, true);
    require(structure != nullptr, "Could not place item " + std::to_string(item) + " at "
                                  + std::to_string(x) + "," + std::to_string(y));
    return structure;
}

UnitBase* unit(House* house, int item, int x, int y) {
    auto* u = house->createUnit(item, true);
    require(u != nullptr, "Could not create unit " + std::to_string(item));
    u->deploy(Coord(x, y));
    return u;
}

/// The own base every case starts from: a Construction Yard, a Radar, a Refinery and power, in the
/// west (x 6..18, y 26..37).
void ownBase(Fixture& f) {
    // A fully upgraded yard, as in a mid-game base: Rocket Turrets need the upgrade.
    auto* yard = static_cast<BuilderBase*>(place(f.own, Structure_ConstructionYard, 10, 28));
    yard->curUpgradeLev = yard->getMaxUpgradeLevel();
    yard->updateBuildList();
    place(f.own, Structure_Radar, 13, 28);
    place(f.own, Structure_Refinery, 14, 32);
    for(int i = 0; i < 6; ++i) place(f.own, Structure_WindTrap, 6 + 2 * (i % 2), 26 + 2 * (i / 2) + (i / 2));
}

/// The enemy base in the east: a Construction Yard and power, at \a x.
void enemyBase(Fixture& f, int x) {
    place(f.enemy, Structure_ConstructionYard, x, 30);
    place(f.enemy, Structure_WindTrap, x + 3, 30);
    place(f.enemy, Structure_WindTrap, x + 3, 33);
}

const QuantBot::TurretFrontCounts& counts(const Fixture& f, QuantBot::TurretFrontMode mode) {
    return f.bot->turretFrontCounts[size_t(mode)];
}

std::vector<const StructureBase*> rocketTurrets(House* house) {
    std::vector<const StructureBase*> out;
    for(const StructureBase* s : structureList)
        if(s->getOwner() == house && s->getItemID() == Structure_RocketTurret && s->getHealth() > 0) out.push_back(s);
    return out;
}
int health(Uint32 id) {
    const auto* object = currentGame->getObjectManager().getObject(id);
    return object ? int(lround(object->getHealth())) : 0;
}

/// Plays until \a done or \a cycles; returns the cycles played. With \a topUp the bot's cash is topped
/// up to 5,000 whenever it falls below (a mid-game income; the fixture has no harvesting economy, and
/// the bot otherwise spends its starting credits on its base before the case's situation matters).
template<typename Done> int play(Fixture& f, int cycles, Done done, bool topUp = true) {
    for(int c = 0; c < cycles; ++c) {
        if(topUp && f.own->getCredits() < 5000) f.own->addCredits(FixPoint(5000 - f.own->getCredits()));
        f.game->updateGameState();
        if(c % 64 == 0 && done()) return c;
    }
    return cycles;
}
/// An ornithopter keeps attacking the Refinery of a poor vanilla house whose factories spend every
/// credit on units: the house must save for a Rocket Turret and put it beside the Refinery.
void ornithopterCase() {
    require(ModManager::instance().setActiveMod("vanilla"), "Missing vanilla mod");
    gModOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    auto f = newGame(false, false, false, false);
    ownBase(f);
    enemyBase(f, 110);
    place(f.own, Structure_LightFactory, 18, 28);
    place(f.own, Structure_HeavyFactory, 21, 28);
    unit(f.own, Unit_Harvester, 16, 36);
    f.own->takeCredits(f.own->getCredits());
    auto* raider = unit(f.enemy, Unit_Ornithopter, 24, 33);
    const Uint32 raiderID = raider->getObjectID();
    const StructureBase* refinery = nullptr;
    for(const StructureBase* s : structureList)
        if(s->getOwner() == f.own && s->getItemID() == Structure_Refinery) refinery = s;
    const auto covered = [&] {
        for(const auto* turret : rocketTurrets(f.own))
            if(TurretFrontPolicy::tileDistance(turret->getLocation().x, turret->getLocation().y, 15, 33) <= 8) return true;
        return false;
    };
    int cycle = 0;
    for(; cycle < 9000 && !covered(); ++cycle) {
        // 375 credits a game minute; a Rocket Turret costs 250 and its slabs.
        if(cycle % 10 == 0) f.own->addCredits(FixPoint(1));
        auto* alive = dynamic_cast<UnitBase*>(currentGame->getObjectManager().getObject(raiderID));
        if(alive != nullptr && cycle % 64 == 0) {
            alive->setHealth(alive->getMaxHealth());
            // Repairs would take the income: this case is about units against the turret.
            for(StructureBase* s : structureList)
                if(s->getOwner() == f.own) s->setHealth(s->getMaxHealth());
            if(alive->getTarget() != refinery) alive->doAttackObject(refinery, true);
        }
        f.game->updateGameState();
    }
    SDL_Log("ORNITHOPTER_DEFENCE cycle=%d credits=%d", cycle, f.own->getCredits());
    require(covered(), "AI attacked by an ornithopter did not build a Rocket Turret beside its Refinery");
    f.game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr;
}
} // namespace TurretFrontProbe
int runTurretFrontProbe() {
    using namespace TurretFrontProbe;
    settings.general.playerName="Turret tester";
    ornithopterCase();
    require(ModManager::instance().setActiveMod("dunecity"),"Missing dunecity mod");
    gModOptions=ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    auto f=newGame(true,false,false,false);
    ownBase(f); enemyBase(f,110);
    std::vector<Uint32> quads;
    for(int i=0;i<6;++i) {
        auto* q=unit(f.enemy,Unit_Quad,19+i%2,31+i/2);
        q->doSetAttackMode(GUARD);quads.push_back(q->getObjectID());
    }
    auto quadHealth=[&] { int sum=0;for(Uint32 id:quads) sum+=health(id);return sum; };
    const int before=quadHealth();
    const auto& c=counts(f,QuantBot::TurretFrontMode::Reinforce);
    play(f,9000,[&] { return c.engaged>0 && quadHealth()<before; });
    int beside=0;
    for(const auto* turret:rocketTurrets(f.own))
        beside+=TurretFrontPolicy::tileDistance(turret->getLocation().x,turret->getLocation().y,15,33)
                <=TurretFrontPolicy::kReinforceSiteTiles+1;
    require(c.placed>0 && c.engaged>0 && beside>0,"AI did not place and fire a turret beside its attacked Refinery");
    require(quadHealth()<before,"Front turrets did not damage the attacking army");
    f.game.reset();currentGame=nullptr;pLocalPlayer=nullptr;pLocalHouse=nullptr;
    SDL_Log("SCENARIO_PASS: ai_turrets");
    return MENU_QUIT_DEFAULT;
}
