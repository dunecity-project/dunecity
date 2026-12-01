// Private real-engine entry point. The adjacent runner replaces main.cpp only and links the
// production objects. Capture commands prepare occupants; every policy observation runs Both.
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
    UnitBase* nearEnemy(Coord at, const std::vector<const ZoneStructure*>& near,
                        const std::vector<const ZoneStructure*>& clear, const std::vector<const ZoneStructure*>& far = {}) {
        auto* mcv = spawn(enemy, Unit_MCV, at);
        Command(opponent->getPlayerID(), CMD_UNIT_SETMODE, mcv->getObjectID(), STOP).executeCommand();
        const auto gap = [&](const ZoneStructure* lot) { return blockDistance(at, lot->getClosestPoint(at)); };
        require(mcv->isVisible(own->getTeamID()) && !mcv->canAttack() && !mcv->canCaptureStructures(),
                name + ": the near enemy is not a visible harmless unit");
        for(const auto* lot : near) require(gap(lot) > 12 && gap(lot) <= 30, name + ": near-enemy geometry differs");
        for(const auto* lot : clear) require(gap(lot) > 12, name + ": the near enemy is GrowRelease contact");
        for(const auto* lot : far) require(gap(lot) > 30, name + ": a far lot is within 30 tiles of the near enemy");
        return mcv;
    }
    void nearEnemyStays(const UnitBase* mcv, Coord at) const {
        require(unit(mcv->getObjectID()) == mcv && mcv->getHealth() > 0 && mcv->getLocation() == at,
                name + ": the near enemy died or moved");
    }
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
    void units(const char* phase, Uint32 targetID, const std::vector<Uint32>& ids) const {
        const auto* target = zone(targetID);
        for(Uint32 id : ids) {
            const auto* man = unit(id);
            std::printf("GARRISON_HOLD_UNIT: name=%s phase=%s zone=%u id=%u item=%d live=%d active=%d hidden=%d inside=%d health_raw=%lld\n",
                name.c_str(), phase, targetID, id, man ? man->getItemID() : -1,
                int(man && man->getHealth() > 0), int(man && man->isActive()), int(man && man->isPickedUp()),
                int(inside(id, target)), man ? static_cast<long long>(man->getHealth().getRawValue()) : 0LL);
        }
        std::fflush(stdout);
    }
};

void configSurface() {
    QuantBotConfig defaults;
    require(!defaults.force.garrisonHold && !probeConfig.force.garrisonHold, "Code/shipped GarrisonHold is not default OFF");
    require(!defaults.force.garrisonGrowRelease && !probeConfig.force.garrisonGrowRelease,
            "Code/shipped GarrisonGrowRelease is not default OFF");
    const INIFile shipped(ModManager::instance().getActiveQuantBotConfigPath());
    require(shipped.hasKey("Force Concentration", "GarrisonHold")
                && !shipped.getBoolValue("Force Concentration", "GarrisonHold", true),
            "Actually shipped Dune City INI is missing GarrisonHold=0");
    require(shipped.hasKey("Force Concentration", "GarrisonGrowRelease")
                && !shipped.getBoolValue("Force Concentration", "GarrisonGrowRelease", true),
            "Actually shipped Dune City INI is missing GarrisonGrowRelease=0");
    // GarrisonHoldRadius (Main, after Stefan's "you will notice many r/i/c far behind enemy lines do not get
    // evacuated still"): 30 tiles in code and shipped INI, hashed only while Hold is on.
    require(defaults.force.garrisonHoldRadius == 30 && probeConfig.force.garrisonHoldRadius == 30
                && shipped.hasKey("Force Concentration", "GarrisonHoldRadius")
                && shipped.getIntValue("Force Concentration", "GarrisonHoldRadius", 0) == 30,
            "Code/shipped GarrisonHoldRadius is not 30");
    auto radius = defaults;
    radius.force.garrisonHoldRadius = 24;
    require(radius.getConfigHash() == defaults.getConfigHash(), "GarrisonHoldRadius changed the hash with Hold OFF");
    radius.force.garrisonHold = true;
    auto radiusDefault = radius;
    radiusDefault.force.garrisonHoldRadius = 30;
    require(radius.getConfigHash() != radiusDefault.getConfigHash(), "GarrisonHoldRadius is not hashed with Hold ON");
    auto overlay = defaults;
    overlay.attackTimerMs = 12345;
    const std::string originalHash = overlay.getConfigHash();
    require(overlay.applyOverrides(stylePath(false)) && overlay.getConfigHash() == originalHash,
            "Explicit OFF changed the native hash or unrelated configuration");
    require(overlay.applyOverrides(stylePath(true)) && overlay.force.garrisonHold && !overlay.force.garrisonGrowRelease
                && overlay.attackTimerMs == 12345 && overlay.getConfigHash() != originalHash,
            "ON overlay was not loaded/hashed independently");
    const std::string holdHash = overlay.getConfigHash();
    require(overlay.applyOverrides(stylePath(true, true)) && overlay.force.garrisonHold && overlay.force.garrisonGrowRelease
                && overlay.attackTimerMs == 12345 && overlay.getConfigHash() != holdHash,
            "GrowRelease overlay was not loaded/hashed independently of Hold");
    const std::string saved = outputDirectory + "/garrison-hold-saved.ini";
    overlay.force.garrisonHoldRadius = 24;
    require(overlay.save(saved), "GarrisonHold save failed");
    const INIFile savedINI(saved);
    require(savedINI.getBoolValue("Force Concentration", "GarrisonHold", false)
                && savedINI.getBoolValue("Force Concentration", "GarrisonGrowRelease", false)
                && savedINI.getIntValue("Force Concentration", "GarrisonHoldRadius", 0) == 24,
            "Saved INI lost GarrisonHold/GarrisonGrowRelease/GarrisonHoldRadius");
    QuantBotConfig loaded;
    require(loaded.load(saved) && loaded.force.garrisonHold && loaded.force.garrisonGrowRelease
                && loaded.force.garrisonHoldRadius == 24 && loaded.attackTimerMs == 12345,
            "GarrisonHold/GarrisonGrowRelease/GarrisonHoldRadius load/save round trip lost configuration");
    overlay.force.garrisonHoldRadius = 30;
    require(overlay.applyOverrides(stylePath(false)) && overlay.getConfigHash() == originalHash,
            "OFF overlay failed to restore exactly the previous configuration/hash");
    std::printf("GARRISON_HOLD_CONFIG: code_default=0 shipped_default=0 saved_on=1 loaded_on=1 overlay_independent=1 off_hash_unchanged=1 on_hash_changed=1"
                " grow_code_default=0 grow_shipped_default=0 grow_saved_on=1 grow_loaded_on=1 grow_hash_changed=1"
                " radius_code_default=30 radius_shipped_default=30 radius_saved=24 radius_loaded=24"
                " radius_off_hash_unchanged=1 radius_on_hash_changed=1\n");
}

int lotDensity(const ZoneStructure* zone) {
    return currentGameMap->getTile(zone->getLocation())->getCityZoneDensity();
}

int lotPopulation(const ZoneStructure* zone) { return DuneCity::getStructurePopulation(zone, lotDensity(zone)); }

// GarrisonHold (Stefan, 2026-11-29: "dont give up a level 3 density garrison. others u can give up"):
// three full quiet lots of ours at densities 1, 2 and 3 under the ordinary rules (GrowRelease OFF).
// OFF releases all three; ON releases density 1 and 2 the same way, at the same time, and keeps
// density 3, which a harmless enemy keeps within GarrisonHoldRadius (hold_radius_on has far lots).
// The city clock stays paused so every lot keeps its declared density and live places.
void quiet(bool hold) {
    Fixture f(hold ? "quiet_on" : "quiet_default_off", hold, true, !hold);
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* low = f.addZone(f.own, Structure_ZoneResidential, {16, 8}, 1);
    auto* mid = f.addZone(f.own, Structure_ZoneResidential, {16, 22}, 2);
    auto* top = f.addZone(f.own, Structure_ZoneResidential, {16, 36}, 3);
    // Fill each lot's live places, whatever the density-to-places table: the Hold predicate is the
    // actual density, never a place count.
    require(lotDensity(low) == 1 && lotDensity(mid) == 2 && lotDensity(top) == 3 && low->getGarrisonCapacity() > 0
                && mid->getGarrisonCapacity() > 0 && top->getGarrisonCapacity() > 0,
            f.name + ": declared densities or live places differ");
    const auto lowIds = f.occupy(low, low->getGarrisonCapacity()), midIds = f.occupy(mid, mid->getGarrisonCapacity());
    const auto topIds = f.occupy(top, top->getGarrisonCapacity());
    const Coord enemyAt{40, 40};
    const auto* enemy = f.nearEnemy(enemyAt, {top}, {low, mid});
    const std::vector<std::tuple<ZoneStructure*, int, std::vector<Uint32>>> lots{
        {low, 1, lowIds}, {mid, 2, midIds}, {top, 3, topIds}};
    for(const auto& [lot, density, ids] : lots) f.units("onset", lot->getObjectID(), ids);
    const Uint32 began = f.game->getGameCycleCount();
    const int passes = f.controllerPasses;
    std::map<Uint32, std::set<Uint32>> departures;
    std::map<Uint32, Uint32> releasedAt; // lot -> cycles after onset when it was first empty
    f.until(60, [&] {
        require(f.bot->getRole() == AIRole::Both, f.name + ": controller role changed");
        f.nearEnemyStays(enemy, enemyAt);
        for(const auto& [lot, density, ids] : lots) {
            require(lotDensity(lot) == density, f.name + ": a lot left its declared density");
            for(Uint32 id : ids) {
                const auto* man = f.unit(id);
                require(man && man->getHealth() > 0, f.name + ": quiet original died/disappeared");
                if(!f.inside(id, lot)) departures[lot->getObjectID()].insert(id);
            }
            if(!lot->isGarrisoned()) releasedAt.emplace(lot->getObjectID(), f.game->getGameCycleCount() - began);
        }
        if(hold) f.held(top, topIds);
        return false;
    });
    const int observedPasses = f.controllerPasses - passes;
    require(observedPasses >= 8, f.name + ": fewer than eight witnessed real controller policy passes");
    int retained = 0;
    for(const auto& [lot, density, ids] : lots) {
        const bool kept = hold && density == 3;
        const auto& left = departures[lot->getObjectID()];
        require(kept ? left.empty() && lot->getGarrisonSize() == int(ids.size())
                     : left.size() == ids.size() && !lot->isGarrisoned(),
                f.name + ": density " + std::to_string(density) + " lot had no required release/retention effect");
        if(!kept) for(Uint32 id : ids) require(f.unit(id)->isActive() && !f.unit(id)->isPickedUp(),
                                              f.name + ": released ID is not on map");
        f.units("end", lot->getObjectID(), ids);
        for(Uint32 id : ids) retained += int(f.inside(id, lot));
    }
    auto released = [&](const ZoneStructure* lot) {
        const auto at = releasedAt.find(lot->getObjectID());
        return at == releasedAt.end() ? -1LL : static_cast<long long>(at->second);
    };
    const int originals = int(lowIds.size() + midIds.size() + topIds.size());
    std::printf("GARRISON_HOLD_RESULT: name=%s hold=%d permission=1 both=1 originals=%d retained=%d departures=%d"
                " low=%u mid=%u top=%u low_density=%d mid_density=%d top_density=%d low_originals=%zu"
                " mid_originals=%zu top_originals=%zu low_departures=%zu"
                " mid_departures=%zu top_departures=%zu low_release=%lld mid_release=%lld top_release=%lld"
                " ai_passes=%d cycles=%u\n",
        f.name.c_str(), int(hold), originals, retained, originals - retained, low->getObjectID(), mid->getObjectID(),
        top->getObjectID(), lotDensity(low), lotDensity(mid), lotDensity(top), lowIds.size(), midIds.size(),
        topIds.size(), departures[low->getObjectID()].size(),
        departures[mid->getObjectID()].size(), departures[top->getObjectID()].size(), released(low), released(mid),
        released(top), observedPasses, f.game->getGameCycleCount() - began);
}

// Rush replacement of one Soldier in a full, AI-only shelter by a free Trooper. GarrisonHold keeps a
// density-3 crew whole (Stefan, 2026-11-29: "dont give up a level 3 density garrison. others u can
// give up"); a full density-2 shelter is replaced exactly as with Hold OFF.
void replacement(bool hold, int density) {
    Fixture f(!hold ? "replacement_off" : density == 3 ? "replacement_on" : "replacement_low_on", hold);
    const bool blocked = hold && density == 3;
    f.game->getCitySimulation()->setCityEffectsEnabled(false); // Keep the declared density and places.
    auto* target = f.addZone(f.own, Structure_ZoneCommercial, {32, 20}, density);
    // Keep the native power-degradation loop out of this no-damage policy fixture:
    // a bare Commercial consumes power and loses HP even when nobody shoots it.
    auto* power = f.own->placeStructure(NONE_ID, Structure_WindTrap, 4, 4, true, true);
    require(power && f.own->getProducedPower() >= f.own->getPowerRequirement(),
            f.name + ": real power production does not cover the shelter");
    // A full shelter holds its live places; replacement needs at least two (one stays).
    require(lotDensity(target) == density && target->getGarrisonCapacity() >= 2,
            f.name + ": declared density or live places differ");
    const auto ids = f.occupy(target, target->getGarrisonCapacity());
    auto* free = f.spawn(f.own, Unit_Trooper, target->getLocation() - Coord(15, 0));
    auto* threat = f.spawn(f.enemy, Unit_Tank,
                           target->getLocation() + Coord(target->getStructureSizeX() - 1 + 6, 0));
    Command(f.opponent->getPlayerID(), CMD_UNIT_SETMODE, threat->getObjectID(), STOP).executeCommand();
    using Role = QuantBot::UnitRole;
    const Role claim = f.bot->unitRole(free, {Role::Human, Role::Repair, Role::BaseDefence, Role::LiveDefence,
        Role::Defence, Role::Wave, Role::Escort, Role::ColonyGuard});
    const FixPoint distance = blockDistance(threat->getLocation(), target->getClosestPoint(threat->getLocation()));
    require(claim == Role::Free && free->isRespondable() && !free->isAttackMoving() && !free->getTarget()
                && !free->getAttackPos().isValid() && free->getGarrisonRelocationTarget() == NONE_ID
                && !target->mayEnterGarrison(free), f.name + ": full shelter/free Trooper opportunity was not real");
    require(distance == FixPoint(6) && threat->isVisible(f.own->getTeamID()) && threat->canAttack()
                && threat->getAttackMode() == STOP && !threat->getTarget(), f.name + ": visible non-firing threat missing");
    for(Uint32 id : ids) require(f.unit(id)->getItemID() == Unit_Soldier && f.unit(id)->getWeaponRange() < distance,
                               f.name + ": shelter is not full of original out-of-range Soldiers");
    const Coord threatAt = threat->getLocation();
    const FixPoint zoneHealth = target->getHealth();
    f.units("onset", target->getObjectID(), ids);
    const Uint32 began = f.game->getGameCycleCount();
    const int passes = f.controllerPasses;
    std::set<Uint32> departures;
    const bool entered = f.until(blocked ? 60 : 40, [&] {
        for(Uint32 id : ids) {
            require(f.unit(id) && f.unit(id)->getHealth() > 0, f.name + ": replacement lost an original Soldier");
            if(!f.inside(id, target)) departures.insert(id);
        }
        if(threat->getAttackMode() != STOP || threat->getTarget() || threat->getLocation() != threatAt
           || target->getHealth() != zoneHealth) {
            std::printf("GARRISON_HOLD_CONTROL: name=%s cycle=%u mode=%d threat_target=%u"
                        " threat_x=%d threat_y=%d health_raw=%lld onset_health_raw=%lld"
                        " power_supply=%d power_demand=%d\n",
                f.name.c_str(), f.game->getGameCycleCount(), int(threat->getAttackMode()),
                threat->target.getObjectID(), threat->getLocation().x, threat->getLocation().y,
                static_cast<long long>(target->getHealth().getRawValue()),
                static_cast<long long>(zoneHealth.getRawValue()),
                f.own->getProducedPower(), f.own->getPowerRequirement());
        }
        require(threat->getAttackMode() == STOP && !threat->getTarget() && threat->getLocation() == threatAt
                    && target->getHealth() == zoneHealth, f.name + ": controlled threat fired/moved or shelter took damage");
        if(blocked) f.held(target, ids);
        return !blocked && f.inside(free->getObjectID(), target);
    });
    int retained = 0;
    for(Uint32 id : ids) retained += int(f.inside(id, target));
    const int observedPasses = f.controllerPasses - passes;
    require(observedPasses >= (blocked ? 8 : 1), f.name + ": real controller passes were not witnessed");
    require(lotDensity(target) == density, f.name + ": the shelter left its declared density");
    require(blocked ? !entered && departures.empty() && retained == int(ids.size()) && !f.inside(free->getObjectID(), target)
                    : entered && departures.size() == 1 && retained == int(ids.size()) - 1,
            f.name + ": paired full-Soldier replacement treatment did not activate correctly");
    f.units("end", target->getObjectID(), ids);
    std::printf("GARRISON_HOLD_RESULT: name=%s hold=%d density=%d permission=1 both=1 zone=%u originals=%zu retained=%d departures=%zu candidate=%u candidate_inside=%d free_troopers=1 threat=%u threat_distance_raw=%lld threat_firing=0 ai_passes=%d cycles=%u\n",
        f.name.c_str(), int(hold), density, target->getObjectID(), ids.size(), retained, departures.size(), free->getObjectID(),
        int(f.inside(free->getObjectID(), target)), threat->getObjectID(), static_cast<long long>(distance.getRawValue()),
        observedPasses, f.game->getGameCycleCount() - began);
}

// Stefan: "dont give up a level 3 density garrison" and "at 10% they stay till building blows up"; then
// "you will notice many r/i/c far behind enemy lines do not get evacuated still", after which Main had
// Hold keep density 3 only with a visible hostile within GarrisonHoldRadius (30 tiles). GrowRelease is on
// as in the Air dev build. Two full density-3 lots of ours more than 30 tiles from every hostile (one at
// 10% HP) release within 60 s with every original unharmed on the map; two within 30 tiles of a stopped
// unarmed enemy MCV, beyond its 12-tile contact, keep their crews for five game minutes at 10% HP and one
// HP; a far captured density-3 lot keeps both its men (captured lots are exempt). OFF is the unchanged
// rule: GrowRelease keeps every density-3 crew and the captured lot keeps only its one.
void holdRadius(bool hold) {
    Fixture f(hold ? "hold_radius_on" : "hold_radius_off", hold, true, false, false, false, true);
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* power = f.own->placeStructure(NONE_ID, Structure_WindTrap, 4, 4, true, true);
    require(power, f.name + ": real power placement failed");
    auto* farA = f.addZone(f.own, Structure_ZoneResidential, {8, 6}, 3);
    auto* farB = f.addZone(f.own, Structure_ZoneResidential, {8, 16}, 3);
    auto* nearC = f.addZone(f.own, Structure_ZoneResidential, {8, 26}, 3);
    auto* nearD = f.addZone(f.own, Structure_ZoneResidential, {8, 36}, 3);
    auto* captured = f.addZone(f.enemy, Structure_ZoneResidential, {24, 6}, 3);
    const std::vector<ZoneStructure*> own{farA, farB, nearC, nearD};
    std::vector<std::vector<Uint32>> originals;
    for(auto* lot : own) {
        require(lotDensity(lot) == 3 && lot->getGarrisonCapacity() == 3, f.name + ": density-3 native capacity is not three");
        originals.push_back(f.occupy(lot, 3, true));
    }
    const auto capturedIds = f.occupy(captured, 2, true);
    require(captured->getOwner() == f.own && captured->getGarrisonOriginalOwner() == f.enemy->getHouseID()
                && lotDensity(captured) == 3 && std::all_of(own.begin(), own.end(), [](const ZoneStructure* lot) {
                       return lot->getGarrisonOriginalOwner() < 0; }),
            f.name + ": native Capture did not mark only the enemy lot");
    require(f.own->getProducedPower() >= f.own->getPowerRequirement(),
            f.name + ": native power decay would contaminate the no-destruction fixture");
    // Setup only. No HP, density, policy, RNG or orders are forced during observation.
    farB->setHealth(FixPoint(farB->getMaxHealth()) * 10 / 100);
    nearC->setHealth(FixPoint(nearC->getMaxHealth()) * 10 / 100);
    nearD->setHealth(FixPoint(1));
    const Coord enemyAt{28, 42};
    const auto* enemy = f.nearEnemy(enemyAt, {nearC, nearD}, {}, {farA, farB, captured});
    // Every other hostile (the observer's starting MCV) is more than 30 tiles from every lot.
    FixPoint farthestNear = 0, nearestFar = FixPt_MAX;
    for(const auto* unit : unitList) {
        if(unit->getOwner()->getTeamID() == f.own->getTeamID() || !unit->isActive() || unit->getHealth() <= 0) continue;
        const Coord at = unit->getLocation();
        for(const ZoneStructure* lot : {farA, farB, nearC, nearD, captured}) {
            const FixPoint distance = blockDistance(at, lot->getClosestPoint(at));
            const bool near = unit == enemy && (lot == nearC || lot == nearD);
            require(near || distance > 30, f.name + ": another hostile is within 30 tiles of a lot");
            if(near) farthestNear = std::max(farthestNear, distance);
            else nearestFar = std::min(nearestFar, distance);
        }
    }
    require(std::none_of(structureList.begin(), structureList.end(), [&](const StructureBase* structure) {
                return structure->getOwner()->getTeamID() != f.own->getTeamID(); }),
            f.name + ": an enemy building would make a front");
    std::map<Uint32, int64_t> unitHealth;
    for(const auto& ids : originals) for(Uint32 id : ids) unitHealth.emplace(id, f.unit(id)->getHealth().getRawValue());
    for(Uint32 id : capturedIds) unitHealth.emplace(id, f.unit(id)->getHealth().getRawValue());
    for(size_t index = 0; index < own.size(); ++index) f.units("onset", own[index]->getObjectID(), originals[index]);
    f.units("onset", captured->getObjectID(), capturedIds);
    const Uint32 began = f.game->getGameCycleCount();
    const int passes = f.controllerPasses;
    std::map<Uint32, Uint32> releasedAt; // far lot -> cycles after onset when it was first empty
    const int seconds = hold ? 305 : 60;
    f.until(seconds, [&] {
        require(f.bot->getRole() == AIRole::Both, f.name + ": real controller role changed");
        f.nearEnemyStays(enemy, enemyAt);
        for(size_t index = 0; index < own.size(); ++index) {
            auto* lot = own[index];
            require(f.zone(lot->getObjectID()) == lot && lotDensity(lot) == 3 && lot->getHealth() > 0,
                    f.name + ": a subject disappeared, died or left density 3");
            for(Uint32 id : originals[index])
                require(f.unit(id) && f.unit(id)->getHealth().getRawValue() == unitHealth.at(id),
                        f.name + ": an original died or its HP changed in the no-damage/no-hospital fixture");
            const bool far = lot == farA || lot == farB;
            if(!hold || !far) {
                f.held(lot, originals[index]);
                continue;
            }
            if(!releasedAt.count(lot->getObjectID())) {
                if(lot->isGarrisoned()) {
                    f.held(lot, originals[index]);
                    continue;
                }
                releasedAt[lot->getObjectID()] = f.game->getGameCycleCount() - began;
            }
            require(!lot->isGarrisoned(), f.name + ": a far lot was refilled");
            for(Uint32 id : originals[index])
                require(f.unit(id)->isActive() && !f.unit(id)->isPickedUp(), f.name + ": a released original is not on the map");
        }
        for(Uint32 id : capturedIds)
            require(f.unit(id) && f.unit(id)->getHealth().getRawValue() == unitHealth.at(id),
                    f.name + ": a captured-lot original died or its HP changed");
        require(captured->getOwner() == f.own && captured->getGarrisonSize() >= 1,
                f.name + ": the captured lot was handed back");
        if(hold) f.held(captured, capturedIds);
        return false;
    });
    const Uint32 observedCycles = f.game->getGameCycleCount() - began;
    const int observedPasses = f.controllerPasses - passes;
    require(observedCycles >= Uint32(MILLI2CYCLES(seconds * 1000)) && observedPasses >= (hold ? 40 : 8),
            f.name + ": real-controller exposure was missing");
    auto released = [&](const ZoneStructure* lot) {
        const auto at = releasedAt.find(lot->getObjectID());
        return at == releasedAt.end() ? -1LL : static_cast<long long>(at->second);
    };
    if(hold)
        for(const ZoneStructure* lot : {farA, farB})
            require(released(lot) >= 0 && released(lot) <= static_cast<long long>(MILLI2CYCLES(60000)),
                    f.name + ": a far density-3 lot was not released within 60 s");
    else
        require(captured->getGarrisonSize() == 1, f.name + ": OFF did not release the captured lot down to one");
    int retained = 0, originalsTotal = int(capturedIds.size());
    for(size_t index = 0; index < own.size(); ++index) {
        f.units("end", own[index]->getObjectID(), originals[index]);
        originalsTotal += int(originals[index].size());
        for(Uint32 id : originals[index]) retained += int(f.inside(id, own[index]));
    }
    f.units("end", captured->getObjectID(), capturedIds);
    for(Uint32 id : capturedIds) retained += int(f.inside(id, captured));
    std::printf("GARRISON_HOLD_RESULT: name=%s hold=%d grow=1 density=3 permission=1 both=1 radius=%d originals=%d"
                " retained=%d departures=%d far_a=%u far_b=%u near_c=%u near_d=%u captured=%u enemy=%u"
                " far_a_release=%lld far_b_release=%lld captured_occupants=%d near_distance_max_raw=%lld"
                " far_distance_min_raw=%lld far_b_health_raw=%lld near_c_health_raw=%lld near_d_health_raw=%lld"
                " max_health=%d observed_seconds=%d cycles_per_second=%u city_frozen=1 units_hp_unchanged=1"
                " ai_passes=%d cycles=%u\n",
        f.name.c_str(), int(hold), f.bot->botConfig().force.garrisonHoldRadius, originalsTotal, retained,
        originalsTotal - retained, farA->getObjectID(), farB->getObjectID(), nearC->getObjectID(), nearD->getObjectID(),
        captured->getObjectID(), enemy->getObjectID(), released(farA), released(farB), captured->getGarrisonSize(),
        static_cast<long long>(farthestNear.getRawValue()), static_cast<long long>(nearestFar.getRawValue()),
        static_cast<long long>(farB->getHealth().getRawValue()), static_cast<long long>(nearC->getHealth().getRawValue()),
        static_cast<long long>(nearD->getHealth().getRawValue()), farB->getMaxHealth(), seconds,
        unsigned(MILLI2CYCLES(1000)), observedPasses, observedCycles);
}

// Main's decision on GarrisonHoldRadius for the front: "front lots are held only if they're really near the
// enemy", measured to the nearest enemy building or visible hostile unit, and "the front fill must skip such
// lots". A visible enemy Windtrap makes four own density-3 lots front lots: a full one and an empty one
// within 30 tiles of it, a full one and an empty one farther than 30 tiles from every hostile. Six free
// Troopers wait for the front fill. ON: the far full lot releases its crew unharmed within 60 s and
// nobody is ordered into either far lot, while the near lots are held and filled. OFF: all four are
// front lots as before; both empty lots are filled and both full ones keep their crews.
void holdRadiusFront(bool hold) {
    Fixture f(hold ? "hold_radius_front_on" : "hold_radius_front_off", hold, true, false, false, false, true);
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    require(f.own->placeStructure(NONE_ID, Structure_WindTrap, 4, 4, true, true), f.name + ": real power placement failed");
    auto* nearFull = f.addZone(f.own, Structure_ZoneResidential, {30, 40}, 3);
    auto* nearEmpty = f.addZone(f.own, Structure_ZoneResidential, {40, 24}, 3);
    auto* farFull = f.addZone(f.own, Structure_ZoneResidential, {8, 6}, 3);
    auto* farEmpty = f.addZone(f.own, Structure_ZoneResidential, {8, 20}, 3);
    // Troopers only: a front lot with more than one Soldier hands Soldiers back for Troopers anyway.
    const auto nearIds = f.occupy(nearFull, 3, false, true), farIds = f.occupy(farFull, 3, false, true);
    auto* trap = dynamic_cast<StructureBase*>(f.enemy->placeStructure(NONE_ID, Structure_WindTrap, 56, 40, true, true));
    require(trap, f.name + ": real enemy building placement failed");
    trap->setVisible(VIS_ALL, true);
    const auto gap = [&](const ZoneStructure* lot) {
        const Coord from = trap->getClosestPoint(lot->getLocation());
        return blockDistance(from, lot->getClosestPoint(from));
    };
    for(const auto* lot : {nearFull, nearEmpty}) require(gap(lot) > 12 && gap(lot) <= 30, f.name + ": near-lot geometry differs");
    for(const auto* lot : {farFull, farEmpty}) {
        require(gap(lot) > 30, f.name + ": far-lot geometry differs");
        for(const auto* unit : unitList)
            require(unit->getOwner() == f.own || blockDistance(unit->getLocation(), lot->getClosestPoint(unit->getLocation())) > 30,
                    f.name + ": a hostile unit is within 30 tiles of a far lot");
    }
    std::vector<Uint32> free;
    for(int i = 0; i < 6; ++i) free.push_back(f.spawn(f.own, Unit_Trooper, {20 + i % 3, 14 + i / 3})->getObjectID());
    std::map<Uint32, int64_t> unitHealth;
    for(Uint32 id : nearIds) unitHealth.emplace(id, f.unit(id)->getHealth().getRawValue());
    for(Uint32 id : farIds) unitHealth.emplace(id, f.unit(id)->getHealth().getRawValue());
    f.units("onset", nearFull->getObjectID(), nearIds);
    f.units("onset", farFull->getObjectID(), farIds);
    const Uint32 began = f.game->getGameCycleCount();
    const int passes = f.controllerPasses;
    long long farRelease = -1;
    int farOrders = 0;
    bool nearFilled = false, farFilled = false;
    f.until(60, [&] {
        require(f.bot->getRole() == AIRole::Both, f.name + ": real controller role changed");
        require(trap->getHealth() > 0 && f.game->getObjectManager().getObject(trap->getObjectID()) == trap,
                f.name + ": the enemy building died");
        for(const auto& [id, health] : unitHealth)
            require(f.unit(id) && f.unit(id)->getHealth().getRawValue() == health, f.name + ": an original died or lost HP");
        f.held(nearFull, nearIds);
        nearFilled |= nearEmpty->getGarrisonSize() > 0;
        farFilled |= farEmpty->getGarrisonSize() > 0;
        for(const auto* unit : unitList)
            if(unit->getOwner() == f.own && unit->getAttackMode() == CAPTURE
               && (unit->getTarget() == farEmpty || (unit->getTarget() == farFull && farRelease >= 0))) ++farOrders;
        if(!hold || farRelease < 0) {
            if(farFull->isGarrisoned()) f.held(farFull, farIds);
            else if(hold) farRelease = f.game->getGameCycleCount() - began;
            else require(false, f.name + ": OFF released the far front lot");
        }
        if(hold && farRelease >= 0) {
            require(!farFull->isGarrisoned() && !farEmpty->isGarrisoned(), f.name + ": a far lot was refilled");
            for(Uint32 id : farIds)
                require(f.unit(id)->isActive() && !f.unit(id)->isPickedUp(), f.name + ": a released original is not on the map");
        }
        return false;
    });
    const int observedPasses = f.controllerPasses - passes;
    require(observedPasses >= 8, f.name + ": fewer than eight witnessed real controller policy passes");
    require(nearFilled, f.name + ": the front fill never manned the near empty front lot");
    if(hold)
        require(farRelease >= 0 && farRelease <= static_cast<long long>(MILLI2CYCLES(60000)) && !farFilled && farOrders == 0,
                f.name + ": the far front lot was not released within 60 s, or a far lot was filled");
    else
        require(farFilled && farFull->getGarrisonSize() == 3, f.name + ": OFF no longer treats the far lots as the front");
    f.units("end", nearFull->getObjectID(), nearIds);
    f.units("end", farFull->getObjectID(), farIds);
    int retained = 0;
    for(Uint32 id : nearIds) retained += int(f.inside(id, nearFull));
    for(Uint32 id : farIds) retained += int(f.inside(id, farFull));
    std::printf("GARRISON_HOLD_RESULT: name=%s hold=%d grow=1 density=3 permission=1 both=1 originals=6 retained=%d"
                " departures=%d near_full=%u near_empty=%u far_full=%u far_empty=%u enemy_building=%u"
                " near_gap_raw=%lld,%lld far_gap_raw=%lld,%lld free_troopers=%zu far_release=%lld far_orders=%d"
                " near_filled=%d far_filled=%d near_empty_occupants=%d far_empty_occupants=%d ai_passes=%d cycles=%u\n",
        f.name.c_str(), int(hold), retained, 6 - retained, nearFull->getObjectID(), nearEmpty->getObjectID(),
        farFull->getObjectID(), farEmpty->getObjectID(), trap->getObjectID(),
        static_cast<long long>(gap(nearFull).getRawValue()), static_cast<long long>(gap(nearEmpty).getRawValue()),
        static_cast<long long>(gap(farFull).getRawValue()), static_cast<long long>(gap(farEmpty).getRawValue()),
        free.size(), farRelease, farOrders, int(nearFilled), int(farFilled), nearEmpty->getGarrisonSize(),
        farEmpty->getGarrisonSize(), observedPasses, f.game->getGameCycleCount() - began);
}

// Main, on a lot flipping on the GarrisonHoldRadius line: "release when nothing is within 30 tiles (as now),
// but the front fill / re-garrison of that lot only resumes when an enemy is within 25 tiles", with "an
// enemy oscillating between 27 and 33 tiles: at most one release and no refill". A visible enemy Windtrap
// 47 tiles away makes a full own density-3 lot a front lot; six free Troopers wait for the front fill. An
// enemy MCV stands 33, 27, 33, 27, 33 and 27 tiles from it for 12 s each, then 22 tiles: the lot releases
// once, is not refilled while the enemy is 27 tiles away, and is manned again once it is 22 tiles away.
void holdRadiusFlipFlop() {
    Fixture f("hold_radius_flipflop", true, true, false, false, false, true);
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    require(f.own->placeStructure(NONE_ID, Structure_WindTrap, 4, 4, true, true), f.name + ": real power placement failed");
    auto* lot = f.addZone(f.own, Structure_ZoneResidential, {8, 20}, 3);
    const auto ids = f.occupy(lot, 3, false, true);
    auto* trap = dynamic_cast<StructureBase*>(f.enemy->placeStructure(NONE_ID, Structure_WindTrap, 56, 20, true, true));
    require(trap, f.name + ": real enemy building placement failed");
    trap->setVisible(VIS_ALL, true);
    const Coord trapAt = trap->getClosestPoint(lot->getLocation());
    require(blockDistance(trapAt, lot->getClosestPoint(trapAt)) > 33, f.name + ": the enemy building is within 33 tiles");
    for(int i = 0; i < 6; ++i) f.spawn(f.own, Unit_Trooper, {14 + i % 3, 30 + i / 3});
    std::map<Uint32, int64_t> unitHealth;
    for(Uint32 id : ids) unitHealth.emplace(id, f.unit(id)->getHealth().getRawValue());
    f.units("onset", lot->getObjectID(), ids);
    struct Phase { int gap, y, seconds; };
    const std::vector<Phase> phases{{33, 20, 12}, {27, 20, 12}, {33, 21, 12}, {27, 21, 12}, {33, 22, 12}, {27, 22, 12}, {22, 20, 30}};
    const Uint32 began = f.game->getGameCycleCount();
    const int passes = f.controllerPasses;
    UnitBase* enemy = nullptr;
    int releases = 0, refills = 0, orders = 0;
    bool wasManned = true;
    long long refilledAt = -1;
    std::vector<long long> distances;
    for(size_t index = 0; index < phases.size(); ++index) {
        const auto& phase = phases[index];
        const bool last = index + 1 == phases.size();
        if(enemy) {
            require(f.unit(enemy->getObjectID()) == enemy && enemy->getHealth() > 0, f.name + ": the enemy MCV died");
            enemy->handleDamage(100000, NONE_ID, f.own);
        }
        const Coord at{lot->getLocation().x + lot->getStructureSizeX() - 1 + phase.gap, phase.y};
        enemy = f.spawn(f.enemy, Unit_MCV, at);
        Command(f.opponent->getPlayerID(), CMD_UNIT_SETMODE, enemy->getObjectID(), STOP).executeCommand();
        const FixPoint distance = blockDistance(at, lot->getClosestPoint(at));
        require(phase.gap > 30 ? distance > 30 : phase.gap > 25 ? distance > 25 && distance <= 30 : distance <= 25,
                f.name + ": oscillation geometry differs");
        distances.push_back(static_cast<long long>(distance.getRawValue()));
        f.until(phase.seconds, [&] {
            require(f.unit(enemy->getObjectID()) == enemy && enemy->getHealth() > 0 && enemy->getLocation() == at,
                    f.name + ": the enemy MCV died or moved");
            for(const auto& [id, health] : unitHealth)
                require(f.unit(id) && f.unit(id)->getHealth().getRawValue() == health, f.name + ": an original died or lost HP");
            const bool manned = lot->isGarrisoned();
            if(wasManned && !manned) ++releases;
            if(!wasManned && manned) {
                if(last && refilledAt < 0) refilledAt = f.game->getGameCycleCount() - began;
                else if(!last) ++refills;
            }
            wasManned = manned;
            if(!last)
                for(const auto* unit : unitList)
                    orders += int(unit->getOwner() == f.own && unit->getAttackMode() == CAPTURE && unit->getTarget() == lot);
            return false;
        });
    }
    const int observedPasses = f.controllerPasses - passes;
    require(observedPasses >= 40, f.name + ": too few witnessed real controller policy passes");
    require(releases == 1 && refills == 0 && orders == 0,
            f.name + ": the lot on the radius line released more than once or was refilled before the enemy came within 25");
    require(refilledAt >= 0, f.name + ": the front fill did not resume once the enemy was within 25 tiles");
    f.units("end", lot->getObjectID(), ids);
    int retained = 0;
    for(Uint32 id : ids) retained += int(f.inside(id, lot));
    std::string gaps;
    for(long long raw : distances) gaps += (gaps.empty() ? "" : ",") + std::to_string(raw);
    std::printf("GARRISON_HOLD_RESULT: name=hold_radius_flipflop hold=1 grow=1 density=3 permission=1 both=1 originals=3"
                " retained=%d departures=%d zone=%u enemy_building=%u phases=%zu distances_raw=%s releases=%d refills=%d"
                " oscillation_orders=%d refilled_at=%lld occupants=%d ai_passes=%d cycles=%u\n",
        retained, 3 - retained, lot->getObjectID(), trap->getObjectID(), phases.size(), gaps.c_str(), releases, refills,
        orders, refilledAt, lot->getGarrisonSize(), observedPasses, f.game->getGameCycleCount() - began);
}

void destruction() {
    Fixture f("destruction_on", true);
    auto* source = f.addZone(f.own, Structure_ZoneIndustrial, {32, 20}, 3);
    const Uint32 sourceID = source->getObjectID();
    const auto ids = f.occupy(source, 3, true);
    const int density = lotDensity(source);
    require(density == 3, f.name + ": the Hold-protected source is not density 3");
    require(f.game->objectData.garrisonCollapseDamagePercent > 0 && f.game->objectData.garrisonCollapseDamagePercent < 100,
            f.name + ": normal nonzero/nonlethal-at-full-health collapse rule missing");
    f.unit(ids.front())->setHealth(1); // A real weak occupant must die; full-health originals must survive.
    std::vector<FixPoint> health;
    for(Uint32 id : ids) health.push_back(f.unit(id)->getHealth());
    f.units("onset", sourceID, ids);
    const size_t explosions = f.game->getExplosionList().size();
    const Uint32 began = f.game->getGameCycleCount();
    source->handleDamage(100000, NONE_ID, f.enemy);
    require(source->getHealth() <= 0 && source->getGarrisonSize() == int(ids.size()),
            f.name + ": one lethal native hit did not reach destruction with all occupants still inside");
    for(size_t i = 0; i < ids.size(); ++i) require(f.unit(ids[i])->getHealth() == health[i], f.name + ": lethal building hit damaged the interior");
    require(f.until(5, [&] { return f.zone(sourceID) == nullptr; }), f.name + ": real zone destruction never completed");
    require(f.game->getExplosionList().size() > explosions, f.name + ": no actual building explosion");
    int living = 0, killed = 0;
    for(size_t i = 0; i < ids.size(); ++i) {
        const auto* man = f.unit(ids[i]);
        if(!man || man->getHealth() <= 0) { ++killed; continue; }
        const int injury = static_cast<int>((int64_t{man->getMaxHealth()}
            * f.game->objectData.garrisonCollapseDamagePercent + 99) / 100);
        require(man->isActive() && !man->isPickedUp() && man->isVisible()
                    && currentGameMap->tileExists(man->getLocation()) && man->getHealth() == health[i] - injury,
                f.name + ": a living original did not receive native on-map collapse ejection/injury");
        ++living;
    }
    require(living == 2 && killed == 1 && living + killed == int(ids.size()), f.name + ": original IDs were not completely accounted");
    f.units("end", sourceID, ids);
    std::printf("GARRISON_HOLD_RESULT: name=destruction_on hold=1 density=%d permission=1 both=1 zone=%u originals=%zu retained=0 departures=%zu deployed=%d killed=%d explosions=%zu cycles=%u\n",
        density, sourceID, ids.size(), ids.size(), living, killed, f.game->getExplosionList().size() - explosions,
        f.game->getGameCycleCount() - began);
}

void permissionOff() {
    Fixture f("permission_off", true, false, false, false, true);
    auto* own = f.addZone(f.own, Structure_ZoneResidential, {28, 20});
    auto* enemy = f.addZone(f.enemy, Structure_ZoneCommercial, {44, 30});
    auto* guard = f.spawn(f.own, Unit_Trooper, {27, 20});
    auto* attacker = f.spawn(f.own, Unit_Trooper, {41, 30});
    require(!own->mayEnterGarrison(guard) && !enemy->mayEnterGarrison(attacker), f.name + ": core permission was bypassed");
    f.queue(Command(f.bot->getPlayerID(), CMD_INFANTRY_CAPTURE, guard->getObjectID(), own->getObjectID()));
    f.queue(Command(f.bot->getPlayerID(), CMD_INFANTRY_CAPTURE, attacker->getObjectID(), enemy->getObjectID()));
    f.step();
    require(!own->isGarrisoned() && !enemy->isGarrisoned(), f.name + ": native Capture ignored OFF");
    const FixPoint health = enemy->getHealth();
    f.queue(Command(f.bot->getPlayerID(), CMD_UNIT_ATTACKOBJECT, attacker->getObjectID(), enemy->getObjectID()));
    const Uint32 began = f.game->getGameCycleCount();
    require(f.until(20, [&] {
        require(!ZoneStructure::garrisonsEnabled() && !own->isGarrisoned() && !enemy->isGarrisoned()
                    && own->getOwner() == f.own && enemy->getOwner() == f.enemy, f.name + ": Hold/configured tactics bypassed OFF");
        return enemy->getHealth() < health;
    }), f.name + ": normal native attack never activated while capture was forbidden");
    require(f.until(10, [&] {
        require(!ZoneStructure::garrisonsEnabled() && !own->isGarrisoned() && !enemy->isGarrisoned()
                    && own->getOwner() == f.own && enemy->getOwner() == f.enemy,
                f.name + ": a later Both pass bypassed permission OFF");
        return f.controllerPasses > 0;
    }), f.name + ": no actual Both controller policy pass while permission was OFF");
    std::printf("GARRISON_HOLD_RESULT: name=permission_off hold=1 permission=0 both=1 zone=%u enemy_zone=%u configured_tactics=6 capture_commands=2 entries=0 damage_raw=%lld ai_passes=%d cycles=%u\n",
        own->getObjectID(), enemy->getObjectID(), static_cast<long long>((health - enemy->getHealth()).getRawValue()),
        f.controllerPasses, f.game->getGameCycleCount() - began);
}

void humanOverride() {
    Fixture f("human_override", true, true, false, true);
    auto* source = f.addZone(f.own, Structure_ZoneResidential, {32, 20}, 3);
    const auto ids = f.occupy(source, 2);
    const int density = lotDensity(source);
    require(density == 3, f.name + ": the Hold-protected source is not density 3");
    f.units("onset", source->getObjectID(), ids);
    f.queue(Command(f.human->getPlayerID(), CMD_ZONE_EVACUATE, source->getObjectID()));
    require(f.until(5, [&] { return !source->isGarrisoned(); }), f.name + ": explicit human evacuation was blocked by Hold");
    for(Uint32 id : ids) require(f.unit(id) && f.unit(id)->getHealth() > 0 && f.unit(id)->isActive()
                                   && !f.unit(id)->isPickedUp(), f.name + ": human evacuation lost an original");
    f.units("end", source->getObjectID(), ids);
    std::printf("GARRISON_HOLD_RESULT: name=human_override hold=1 density=%d permission=1 both=1 zone=%u originals=%zu retained=0 departures=%zu human_commands=1\n",
        density, source->getObjectID(), ids.size(), ids.size());
}

// The real QuantBot stream: this build restores the GarrisonGrowRelease tail exactly, and a 9909
// stream (the same bytes without every tail newer than 9909) reads none.
void growSaveRoundTrip(Fixture& f, const char* phase) {
    auto& game = *f.game;
    const auto previous = game.loadedSavegameVersion;
    game.loadedSavegameVersion = SAVEGAMEVERSION;
    OMemoryStream full;
    full.open();
    f.bot->save(full);
    OMemoryStream tail;
    tail.open();
    f.bot->saveTailsAfter(tail, SAVEGAMEVERSION_GARRISON_GROW_RELEASE - 1);
    bool restoredSame = false, legacyEmpty = false;
    {
        IMemoryStream input(full.getData(), full.getDataLength());
        QuantBot restored(input, f.own);
        restoredSame = input.getRemainingLength() == 0 && restored.zoneGrowQuietSince_ == f.bot->zoneGrowQuietSince_
            && restored.zoneGrowResting_ == f.bot->zoneGrowResting_;
    }
    game.loadedSavegameVersion = SAVEGAMEVERSION_GARRISON_GROW_RELEASE - 1;
    {
        IMemoryStream legacyInput(full.getData(), full.getDataLength() - tail.getDataLength());
        QuantBot legacy(legacyInput, f.own);
        legacyEmpty = legacyInput.getRemainingLength() == 0 && legacy.zoneGrowQuietSince_.empty()
            && legacy.zoneGrowResting_.empty();
    }
    game.loadedSavegameVersion = previous;
    require(restoredSame, f.name + ": a " + phase + " reload changed GarrisonGrowRelease clocks or resting lots");
    require(legacyEmpty, f.name + ": a 9909 QuantBot stream read or invented GarrisonGrowRelease state");
    std::printf("GARRISON_HOLD_SAVE: name=%s phase=%s version=%d legacy_version=%d quiet=%zu resting=%zu"
                " tail_bytes=%d restored=1 legacy_empty=1\n",
        f.name.c_str(), phase, int(SAVEGAMEVERSION), int(SAVEGAMEVERSION_GARRISON_GROW_RELEASE - 1),
        f.bot->zoneGrowQuietSince_.size(), f.bot->zoneGrowResting_.size(), int(tail.getDataLength()));
}

// GarrisonGrowRelease: quiet lots of ours below density 3 empty after the full 10 s window, with Hold
// on too (Hold keeps only density 3); density 3 and a captured lot keep their crews. A harmless enemy
// keeps the density-3 lot within GarrisonHoldRadius in both arms. The city clock pauses during setup
// only, so each lot is manned at its starting density.
void growQuiet(bool hold) {
    Fixture f(hold ? "grow_hold_quiet" : "grow_quiet", hold, true, false, false, false, true);
    auto* sim = f.game->getCitySimulation();
    sim->setCityEffectsEnabled(false);
    auto* low = f.addZone(f.own, Structure_ZoneResidential, {16, 8}, 1);
    auto* mid = f.addZone(f.own, Structure_ZoneResidential, {16, 22}, 2);
    auto* top = f.addZone(f.own, Structure_ZoneResidential, {16, 36}, 3);
    auto* captured = f.addZone(f.enemy, Structure_ZoneResidential, {44, 22}, 2);
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
    // the full density-2 mid lot has two places; the density-3 top keeps the original pair.
    const auto lowIds = f.occupy(low, 1), midIds = f.occupy(mid, 2), topIds = f.occupy(top, 2);
    const auto capturedIds = f.occupy(captured, 1);
    const Coord enemyAt{36, 44};
    const auto* enemy = f.nearEnemy(enemyAt, {top}, {low, mid, captured});
    require(captured->getOwner() == f.own && captured->getGarrisonOriginalOwner() == f.enemy->getHouseID()
                && low->getGarrisonOriginalOwner() < 0 && mid->getGarrisonOriginalOwner() < 0
                && top->getGarrisonOriginalOwner() < 0, f.name + ": native Capture did not mark only the enemy lot");
    require(lotDensity(low) == 1 && lotDensity(mid) == 2 && lotDensity(top) == 3 && lotDensity(captured) < 3,
            f.name + ": starting densities differ");
    sim->setCityEffectsEnabled(true);
    const std::vector<std::pair<ZoneStructure*, std::vector<Uint32>>> lots{
        {low, lowIds}, {mid, midIds}, {top, topIds}, {captured, capturedIds}};
    for(const auto& [lot, ids] : lots) f.units("onset", lot->getObjectID(), ids);
    const Uint32 began = f.game->getGameCycleCount(), window = MILLI2CYCLES(10000), slack = MILLI2CYCLES(3000);
    const int passes = f.controllerPasses;
    std::map<Uint32, Uint32> quietSince, releasedAt;
    std::map<Uint32, std::pair<int, int>> atRelease; // density and population when emptied
    bool midQuietSaved = false, restingSaved = false;
    f.until(36, [&] {
        const Uint32 now = f.game->getGameCycleCount();
        require(f.bot->getRole() == AIRole::Both, f.name + ": controller role changed");
        f.nearEnemyStays(enemy, enemyAt);
        f.held(top, topIds);
        f.held(captured, capturedIds);
        require(captured->getOwner() == f.own && captured->getGarrisonOriginalOwner() == f.enemy->getHouseID()
                    && !f.bot->zoneGrowQuietSince_.count(captured->getObjectID())
                    && !f.bot->zoneGrowResting_.count(captured->getObjectID()),
                f.name + ": the captured lot was tracked, emptied or handed back");
        for(const auto* lot : {low, mid, top}) {
            const auto clock = f.bot->zoneGrowQuietSince_.find(lot->getObjectID());
            if(clock == f.bot->zoneGrowQuietSince_.end()) continue;
            const auto [known, first] = quietSince.emplace(lot->getObjectID(), clock->second);
            require(first || known->second == clock->second, f.name + ": a quiet clock restarted without contact");
        }
        for(const auto& [lot, ids] : lots) {
            if(lot == top || lot == captured) continue;
            const Uint32 id = lot->getObjectID();
            if(!releasedAt.count(id)) {
                if(lot->isGarrisoned()) {
                    f.held(lot, ids);
                    continue;
                }
                releasedAt[id] = now;
                atRelease[id] = {lotDensity(lot), lotPopulation(lot)};
            }
            require(!lot->isGarrisoned(), f.name + ": a lot resting to grow was refilled");
            for(Uint32 man : ids)
                require(f.unit(man) && f.unit(man)->getHealth() > 0 && f.unit(man)->isActive()
                            && !f.unit(man)->isPickedUp(), f.name + ": a released original is not on the map");
        }
        if(!midQuietSaved && quietSince.count(low->getObjectID()) && !releasedAt.count(low->getObjectID())
           && now - quietSince.at(low->getObjectID()) >= window / 2) {
            growSaveRoundTrip(f, "mid_quiet");
            midQuietSaved = true;
        }
        if(!restingSaved && releasedAt.size() == 2
           && now - std::max(releasedAt.begin()->second, releasedAt.rbegin()->second) >= slack) {
            growSaveRoundTrip(f, "resting");
            restingSaved = true;
        }
        return false;
    });
    const int observedPasses = f.controllerPasses - passes;
    require(observedPasses >= 8, f.name + ": fewer than eight witnessed real controller policy passes");
    require(midQuietSaved && restingSaved, f.name + ": save round trips were not taken mid-quiet and resting");
    for(const auto* lot : {low, mid}) {
        const Uint32 id = lot->getObjectID();
        require(quietSince.count(id) && releasedAt.count(id), f.name + ": a quiet lot below density 3 was never released");
        const Uint32 waited = releasedAt.at(id) - quietSince.at(id);
        require(waited >= window && waited <= window + slack, f.name + ": release did not follow the full 10 s quiet window");
    }
    require(quietSince.count(top->getObjectID()) && f.bot->zoneGrowStats_.kept[0] > 0,
            f.name + ": the density-3 hold never activated");
    require(f.bot->zoneGrowResting_ == std::map<Uint32, Uint32>{{low->getObjectID(), 1}, {mid->getObjectID(), 2}},
            f.name + ": resting lots or their crews differ");
    int retained = 0;
    for(const auto& [lot, ids] : lots) {
        f.units("end", lot->getObjectID(), ids);
        for(Uint32 id : ids) retained += int(f.inside(id, lot));
    }
    const Uint32 lowID = low->getObjectID(), midID = mid->getObjectID();
    std::printf("GARRISON_HOLD_RESULT: name=%s hold=%d grow=1 permission=1 both=1 originals=6 retained=%d departures=%d"
                " low=%u mid=%u top=%u captured=%u low_quiet=%u mid_quiet=%u low_release=%u mid_release=%u window=%u"
                " resting_low=%u resting_mid=%u density3_holds=%llu captured_owner=%d captured_original=%d"
                " low_density=%d->%d mid_density=%d->%d low_population=%d->%d mid_population=%d->%d"
                " top_density=%d captured_density=%d ai_passes=%d cycles=%u\n",
        f.name.c_str(), int(hold), retained, 6 - retained, lowID, midID, top->getObjectID(), captured->getObjectID(),
        quietSince.at(lowID), quietSince.at(midID), releasedAt.at(lowID), releasedAt.at(midID), window,
        f.bot->zoneGrowResting_.at(lowID), f.bot->zoneGrowResting_.at(midID),
        static_cast<unsigned long long>(f.bot->zoneGrowStats_.kept[0]), captured->getOwner()->getHouseID(),
        captured->getGarrisonOriginalOwner(), atRelease.at(lowID).first, lotDensity(low), atRelease.at(midID).first,
        lotDensity(mid), atRelease.at(lowID).second, lotPopulation(low), atRelease.at(midID).second, lotPopulation(mid),
        lotDensity(top), lotDensity(captured), observedPasses, f.game->getGameCycleCount() - began);
}

// Contact keeps a garrison: a hostile building 12 tiles from the footprint keeps its lot. A resting
// front lot is not refilled while quiet; a harmless hostile unit (an unarmed MCV) appearing at exactly
// 12 tiles sends its crew back at once and keeps it while it stays; once it is dead the lot empties
// again a fresh full window later, and an armed tank arriving at 11 tiles sends the crew back again.
// Native spawns and lethal damage set the contact edges exactly.
void growContact() {
    Fixture f("grow_contact", true, true, false, false, false, true);
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    // This case measures contact/re-entry, not growth (grow_quiet does): retain the declared
    // legal room instead of letting an empty, unpowered lot vacate to capacity zero.
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* walled = f.addZone(f.own, Structure_ZoneResidential, {8, 36});
    auto* far = f.addZone(f.own, Structure_ZoneResidential, {44, 22});
    const auto walledIds = f.occupy(walled, 2), farIds = f.occupy(far, 2);
    auto* trap = dynamic_cast<StructureBase*>(f.enemy->placeStructure(NONE_ID, Structure_WindTrap, 21, 36, true, true));
    require(trap != nullptr, f.name + ": real enemy building placement failed");
    trap->setVisible(VIS_ALL, true);
    const int buildingGap = trap->getLocation().x - (walled->getLocation().x + walled->getStructureSizeX() - 1);
    require(buildingGap == 12 && trap->getLocation().y == walled->getLocation().y && trap->isVisible(f.own->getTeamID())
                && trap->getLocation().x + trap->getStructureSizeX() - 1 < far->getLocation().x - 12,
            f.name + ": building contact geometry differs");
    // Main's GarrisonHoldRadius hysteresis: "the front fill / re-garrison of that lot only resumes when an enemy
    // is within 25 tiles". The Windtrap is 28.5 tiles from the far lot, so a stopped, unarmed enemy MCV 17 tiles
    // east keeps the resting lot a front lot whose refill GrowRelease must suppress. It is beyond 12 tiles of
    // every lot, so it is no GrowRelease contact.
    const Coord sentinelAt{62, 22};
    const auto* sentinel = f.nearEnemy(sentinelAt, {far}, {walled});
    require(blockDistance(sentinelAt, far->getClosestPoint(sentinelAt)) <= 25, f.name + ": the sentinel is beyond 25 tiles");
    const std::vector<std::pair<ZoneStructure*, std::vector<Uint32>>> lots{{walled, walledIds}, {far, farIds}};
    for(const auto& [lot, ids] : lots) f.units("onset", lot->getObjectID(), ids);
    const Uint32 began = f.game->getGameCycleCount(), window = MILLI2CYCLES(10000), slack = MILLI2CYCLES(3000);
    const int passes = f.controllerPasses;
    Uint32 farQuiet = 0, farReleased = 0;
    require(f.until(25, [&] {
        f.held(walled, walledIds);
        require(!f.bot->zoneGrowQuietSince_.count(walled->getObjectID()), f.name + ": a lot in contact counted as quiet");
        const auto clock = f.bot->zoneGrowQuietSince_.find(far->getObjectID());
        if(clock != f.bot->zoneGrowQuietSince_.end() && farQuiet == 0) farQuiet = clock->second;
        if(far->isGarrisoned()) {
            f.held(far, farIds);
            return false;
        }
        farReleased = f.game->getGameCycleCount();
        return true;
    }), f.name + ": the quiet lot beyond 12 tiles was never released");
    require(farQuiet > 0 && farReleased - farQuiet >= window && farReleased - farQuiet <= window + slack,
            f.name + ": the quiet lot did not wait the full window");
    const Uint64 refillBefore = f.bot->zoneGrowStats_.kept[1], demandBefore = f.bot->zoneGrowStats_.kept[2];
    bool spare = false;
    f.until(8, [&] {
        require(!far->isGarrisoned(), f.name + ": the resting lot was refilled while quiet");
        f.nearEnemyStays(sentinel, sentinelAt);
        for(const auto* unit : unitList) {
            require(unit->getOwner() != f.own || unit->getAttackMode() != CAPTURE || unit->getTarget() != far,
                    f.name + ": an AI soldier was sent into the resting lot while quiet");
            spare |= unit->getOwner() == f.own && f.bot->spareForZoneGarrison(unit) && far->mayEnterGarrison(unit);
        }
        f.held(walled, walledIds);
        return false;
    });
    const Uint64 refills = f.bot->zoneGrowStats_.kept[1] - refillBefore, demand = f.bot->zoneGrowStats_.kept[2] - demandBefore;
    require(refills > 0, f.name + ": the resting front lot was never a suppressed refill");
    require(lotDensity(far) >= 1 && far->getGarrisonCapacity() >= int(farIds.size()),
            f.name + ": the contact-return premise has no legal room for its crew");
    auto* zeroRoom = f.addZone(f.own, Structure_ZoneResidential, {44, 30});
    zeroRoom->setStartingLevel(0);
    const auto* zeroProbe = f.unit(farIds.front());
    require(zeroProbe && zeroProbe->isActive(), f.name + ": the released zero-room probe is not on the map");
    const FixPoint zeroHealth = zeroProbe->getHealth();
    Command(f.bot->getPlayerID(), CMD_INFANTRY_CAPTURE, farIds.front(), zeroRoom->getObjectID()).executeCommand();
    require(zeroRoom->getGarrisonCapacity() == 0 && !zeroRoom->isGarrisoned()
                && zeroProbe->isActive() && !zeroProbe->isPickedUp() && zeroProbe->getHealth() == zeroHealth
                && (zeroProbe->getAttackMode() != CAPTURE || zeroProbe->getTarget() != zeroRoom),
            f.name + ": a native own-house Capture entered a zero-capacity lot or lost its soldier");
    // Any visible hostile unit is contact: the unarmed MCV is neither in the combat threat list nor a capturer.
    auto* harmless = f.spawn(f.enemy, Unit_MCV, {32, 22});
    Command(f.opponent->getPlayerID(), CMD_UNIT_SETMODE, harmless->getObjectID(), STOP).executeCommand();
    const Uint32 harmlessID = harmless->getObjectID(), contactAt = f.game->getGameCycleCount();
    const Coord harmlessAt = harmless->getLocation();
    const FixPoint unitDistance = blockDistance(harmlessAt, far->getClosestPoint(harmlessAt));
    require(unitDistance == FixPoint(12) && harmless->isVisible(f.own->getTeamID()) && !harmless->canAttack()
                && !harmless->canCaptureStructures() && blockDistance(harmlessAt, walled->getClosestPoint(harmlessAt)) > 12,
            f.name + ": harmless unit contact geometry differs");
    const auto returnTo = [&](Uint32& orderedAt, const char* what) {
        const bool returned = f.until(10, [&] {
            // A crew standing at the door is ordered and enters within one step; its entry is the order
            // (the runner still requires the native grow_return order events).
            if(orderedAt == 0 && far->getGarrisonSize() > 0) orderedAt = f.game->getGameCycleCount();
            if(orderedAt == 0)
                for(const auto* unit : unitList)
                    if(unit->getOwner() == f.own && unit->getAttackMode() == CAPTURE && unit->getTarget() == far)
                        orderedAt = f.game->getGameCycleCount();
            f.held(walled, walledIds);
            return orderedAt != 0 && far->getGarrisonSize() > 0;
        });
        if(!returned)
            for(Uint32 id : farIds)
                if(const auto* unit = f.unit(id))
                    std::printf("GARRISON_HOLD_DIAG: name=grow_contact contact=%s id=%u x=%d y=%d active=%d mode=%d"
                                " target=%u spare=%d may_enter=%d ordered=%u\n", what, id, unit->getLocation().x,
                        unit->getLocation().y, int(unit->isActive()), int(unit->getAttackMode()),
                        unit->getTarget() ? unit->getTarget()->getObjectID() : NONE_ID,
                        int(f.bot->spareForZoneGarrison(unit)), int(far->mayEnterGarrison(unit)), orderedAt);
        require(returned, f.name + ": " + what + " contact did not send the resting crew back");
    };
    Uint32 orderedAt = 0;
    returnTo(orderedAt, "harmless");
    require(orderedAt - contactAt <= Uint32(MILLI2CYCLES(2500)), f.name + ": the return order was not immediate");
    const Uint32 backAt = f.game->getGameCycleCount();
    f.until(13, [&] {
        require(far->isGarrisoned() && !f.bot->zoneGrowQuietSince_.count(far->getObjectID()),
                f.name + ": a lot with a harmless hostile unit at 12 tiles emptied or counted as quiet");
        require(harmless->getLocation() == harmlessAt, f.name + ": controlled MCV moved");
        f.held(walled, walledIds);
        return false;
    });
    int back = 0;
    for(Uint32 id : farIds) back += int(f.inside(id, far));
    const int occupants = far->getGarrisonSize();
    const Uint32 keptCycles = f.game->getGameCycleCount() - backAt;
    harmless->handleDamage(100000, NONE_ID, f.own);
    const Uint32 contactEnd = f.game->getGameCycleCount();
    Uint32 secondRelease = 0;
    require(f.until(20, [&] {
        f.held(walled, walledIds);
        if(far->isGarrisoned()) return false;
        secondRelease = f.game->getGameCycleCount();
        return true;
    }), f.name + ": the lot never emptied after its hostile died");
    require(secondRelease - contactEnd >= window && secondRelease - contactEnd <= window + slack,
            f.name + ": the lot did not wait a fresh full window after contact ended");
    // An armed enemy returning to 11 tiles of the resting rear lot: the crew is ordered back again.
    auto* tank = f.spawn(f.enemy, Unit_Tank, {33, 22});
    Command(f.opponent->getPlayerID(), CMD_UNIT_SETMODE, tank->getObjectID(), STOP).executeCommand();
    const Uint32 tankID = tank->getObjectID(), tankContact = f.game->getGameCycleCount();
    require(blockDistance(tank->getLocation(), far->getClosestPoint(tank->getLocation())) == FixPoint(11)
                && tank->canAttack(), f.name + ": armed unit contact geometry differs");
    Uint32 tankOrdered = 0;
    returnTo(tankOrdered, "armed");
    require(tankOrdered - tankContact <= Uint32(MILLI2CYCLES(2500)), f.name + ": the second return order was not immediate");
    require(zeroRoom->getGarrisonCapacity() == 0 && !zeroRoom->isGarrisoned(),
            f.name + ": contact re-entry garrisoned the zero-capacity neighbouring house");
    std::printf("GARRISON_HOLD_ZERO_ROOM: name=grow_contact zone=%u attempts=1 entered=0 live=1 hurt=0"
                " contact_returns_preserved=1\n", zeroRoom->getObjectID());
    int retained = 0;
    for(const auto& [lot, ids] : lots) {
        f.units("end", lot->getObjectID(), ids);
        for(Uint32 id : ids) retained += int(f.inside(id, lot));
    }
    std::printf("GARRISON_HOLD_RESULT: name=grow_contact hold=1 grow=1 permission=1 both=1 originals=4 retained=%d"
                " departures=%d walled=%u far=%u harmless=%u tank=%u building=%u unit_distance_raw=%lld building_gap=%d"
                " far_quiet=%u far_release=%u window=%u refill_suppressed=%llu demand_suppressed=%llu spare=%d"
                " contact=%u ordered=%u far_back=%d far_occupants=%d kept_cycles=%u contact_end=%u second_release=%u"
                " tank_contact=%u tank_ordered=%u tank_occupants=%d ai_passes=%d cycles=%u\n",
        retained, 4 - retained, walled->getObjectID(), far->getObjectID(), harmlessID, tankID, trap->getObjectID(),
        static_cast<long long>(unitDistance.getRawValue()), buildingGap, farQuiet, farReleased, window,
        static_cast<unsigned long long>(refills), static_cast<unsigned long long>(demand), int(spare), contactAt,
        orderedAt, back, occupants, keptCycles, contactEnd, secondRelease, tankContact, tankOrdered,
        far->getGarrisonSize(), f.controllerPasses - passes, f.game->getGameCycleCount() - began);
}

// A house shared with a human is never growth-released; the human's own Evacuate still works.
void growSharedHuman() {
    Fixture f("grow_shared_human", true, true, false, true, false, true);
    auto* source = f.addZone(f.own, Structure_ZoneResidential, {32, 20});
    const auto ids = f.occupy(source, 2);
    f.units("onset", source->getObjectID(), ids);
    const int passes = f.controllerPasses;
    f.until(16, [&] { f.held(source, ids); return false; });
    require(f.controllerPasses - passes >= 8 && f.bot->zoneGrowQuietSince_.empty() && f.bot->zoneGrowResting_.empty(),
            f.name + ": GrowRelease acted for a house shared with a human");
    f.queue(Command(f.human->getPlayerID(), CMD_ZONE_EVACUATE, source->getObjectID()));
    require(f.until(5, [&] { return !source->isGarrisoned(); }), f.name + ": explicit human evacuation was blocked");
    for(Uint32 id : ids) require(f.unit(id) && f.unit(id)->getHealth() > 0 && f.unit(id)->isActive()
                                   && !f.unit(id)->isPickedUp(), f.name + ": human evacuation lost an original");
    f.units("end", source->getObjectID(), ids);
    std::printf("GARRISON_HOLD_RESULT: name=grow_shared_human hold=1 grow=1 permission=1 both=1 zone=%u originals=%zu"
                " retained=0 departures=%zu human_commands=1 ai_passes=%d\n",
        source->getObjectID(), ids.size(), ids.size(), f.controllerPasses - passes);
}
struct PlayerLogCapture {
    SDL_LogOutputFunction previous = nullptr;
    void* previousData = nullptr;
    SDL_LogPriority previousPriority = SDL_LogGetPriority(SDL_LOG_CATEGORY_APPLICATION);
    int rejected = 0, guardTraces = 0, debug = 0, warnings = 0;
    bool priorityOK = true, prefixOK = true, payloadExact = false;
    const char* expectedPayload = nullptr;
    PlayerLogCapture() {
        SDL_LogGetOutputFunction(&previous, &previousData);
        SDL_LogSetOutputFunction(collect, this);
        SDL_LogSetPriority(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_VERBOSE);
    }
    ~PlayerLogCapture() {
        SDL_LogSetOutputFunction(previous, previousData);
        SDL_LogSetPriority(SDL_LOG_CATEGORY_APPLICATION, previousPriority);
    }
    static void SDLCALL collect(void* data, int category, SDL_LogPriority priority, const char* message) {
        if(category != SDL_LOG_CATEGORY_APPLICATION) return;
        auto& capture = *static_cast<PlayerLogCapture*>(data);
        if(std::strstr(message, "tries to change the attack mode")) {
            ++capture.rejected;
            capture.priorityOK &= priority == SDL_LOG_PRIORITY_WARN;
        }
        if(std::strstr(message, "UNIT GUARD->AREAGUARD:")) {
            ++capture.guardTraces;
            capture.priorityOK &= priority == SDL_LOG_PRIORITY_DEBUG;
        }
        if(const char* marker = std::strstr(message, "AI_LOG_DIAGNOSTIC: ")) {
            capture.debug += priority == SDL_LOG_PRIORITY_DEBUG;
            capture.warnings += priority == SDL_LOG_PRIORITY_WARN;
            capture.prefixOK &= std::strncmp(message, "Hold QuantBot (", sizeof("Hold QuantBot (") - 1) == 0;
            if(capture.expectedPayload) capture.payloadExact =
                std::strcmp(marker + sizeof("AI_LOG_DIAGNOSTIC: ") - 1, capture.expectedPayload) == 0;
        }
    }
};

void inactiveGuardRetry() {
    Fixture f("inactive_guard_retry", true);
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    require(f.own->placeStructure(NONE_ID, Structure_WindTrap, 4, 4, true, true),
            f.name + ": native power setup failed");
    auto* lot = f.addZone(f.own, Structure_ZoneResidential, {12, 12}, 3);
    const auto ids = f.occupy(lot, 2, true);
    // Within GarrisonHoldRadius of a harmless enemy, so Hold keeps this density-3 lot.
    const Coord enemyAt{32, 12};
    const auto* enemy = f.nearEnemy(enemyAt, {lot}, {});
    for(Uint32 id : ids) require(f.unit(id)->getAttackMode() == GUARD,
            f.name + ": real sheltered infantry did not retain the rejected GUARD state");
    PlayerLogCapture logs;
    f.bot->doSetAttackMode(f.unit(ids.front()), AREAGUARD);
    require(logs.rejected == 1 && f.unit(ids.front())->getAttackMode() == GUARD,
            f.name + ": inactive-unit rejection was not actually exercised");
    const int initialRejected = logs.rejected;
    const int initialTraces = logs.guardTraces;
    const Uint32 began = f.game->getGameCycleCount();
    const std::clock_t started = std::clock();
    constexpr int passes = 512;
    for(int pass = 0; pass < passes; ++pass) {
        f.bot->checkAllUnits();
        f.step();
        f.held(lot, ids);
        f.nearEnemyStays(enemy, enemyAt);
    }
    const auto cpuUs = static_cast<long long>(1000000.0 * (std::clock() - started) / CLOCKS_PER_SEC);
    const int retries = logs.rejected - initialRejected;
    const int guardTraces = logs.guardTraces - initialTraces;
    for(Uint32 id : ids) require(f.unit(id)->getAttackMode() == GUARD,
            f.name + ": a hidden unit's attack mode changed");
    auto* active = f.spawn(f.own, Unit_Trooper, {20, 20});
    const int refusedBefore = logs.rejected;
    f.bot->doSetAttackMode(active, AREAGUARD);
    require(active->getAttackMode() == AREAGUARD && logs.rejected == refusedBefore,
            f.name + ": valid active-unit mode order changed");
    const std::string payload = std::string(5000, 'x') + "% kept";
    logs.expectedPayload = payload.c_str();
    f.bot->logDebug("AI_LOG_DIAGNOSTIC: %s", payload.c_str());
    require(logs.debug == 1 && logs.payloadExact && logs.prefixOK,
            f.name + ": enabled live diagnostic lost its prefix or long payload");
    logs.expectedPayload = nullptr;
    SDL_LogSetPriority(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_WARN);
    f.bot->logDebug("AI_LOG_DIAGNOSTIC: hidden");
    f.bot->logWarn("AI_LOG_DIAGNOSTIC: warning kept");
    f.bot->doSetAttackMode(f.unit(ids.front()), AREAGUARD);
    require(logs.debug == 1 && logs.warnings == 1 && logs.rejected == refusedBefore + 1 && logs.priorityOK,
            f.name + ": normal priorities suppressed a warning or leaked DEBUG");
    std::printf("GARRISON_HOLD_RETRY: name=inactive_guard_retry infantry=%zu passes=%d cycles=%u"
                " initial_rejected=%d rejected=%d guard_traces=%d active_accepted=1"
                " logging_levels=1 long_payload=1 retained=%d cpu_us=%lld\n",
        ids.size(), passes, f.game->getGameCycleCount() - began, initialRejected, retries,
        guardTraces, lot->getGarrisonSize(), cpuUs);
    std::fflush(stdout);
    require(retries == 0 && guardTraces == 0, f.name + ": rejected inactive guard orders were retried");
}

} // namespace GarrisonHoldProbe

int runGarrisonHoldProbe() {
    using namespace GarrisonHoldProbe;
    const char* output = std::getenv("GARRISON_HOLD_OUT");
    require(output && *output, "Missing GARRISON_HOLD_OUT");
    outputDirectory = output;
    settings.general.playerName = "Hold observer";
    require(ModManager::instance().setActiveMod("dunecity"), "Normal bundled Dune City content missing");
    modOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    struct Restore { QuantBotConfig value; ~Restore() { getQuantBotConfig() = value; } } restore{getQuantBotConfig()};
    probeConfig = QuantBotConfig();
    require(probeConfig.load(ModManager::instance().getActiveQuantBotConfigPath()), "Cannot load actually shipped QuantBot INI");
    getQuantBotConfig() = probeConfig;
    int cases = 0, failures = 0;
    auto check = [&](const char* name, const std::function<void()>& test) {
        ++cases;
        std::printf("GARRISON_HOLD_BEGIN: name=%s\n", name);
        std::fflush(stdout);
        try {
            test();
            std::printf("GARRISON_HOLD_CASE: name=%s pass=1\n", name);
        } catch(const std::exception& error) {
            ++failures;
            currentGame = nullptr;
            std::printf("GARRISON_HOLD_FAIL: name=%s pass=0 reason=%s\n", name, error.what());
        }
        std::fflush(stdout);
    };
    check("config_surface", configSurface);
    check("inactive_guard_retry", inactiveGuardRetry);
    check("quiet_default_off", [] { quiet(false); });
    check("quiet_on", [] { quiet(true); });
    check("replacement_off", [] { replacement(false, 3); });
    check("replacement_on", [] { replacement(true, 3); });
    check("replacement_low_on", [] { replacement(true, 2); });
    check("hold_radius_on", [] { holdRadius(true); });
    check("hold_radius_off", [] { holdRadius(false); });
    check("hold_radius_front_on", [] { holdRadiusFront(true); });
    check("hold_radius_front_off", [] { holdRadiusFront(false); });
    check("hold_radius_flipflop", holdRadiusFlipFlop);
    check("destruction_on", destruction);
    check("permission_off", permissionOff);
    check("human_override", humanOverride);
    check("grow_quiet", [] { growQuiet(false); });
    check("grow_hold_quiet", [] { growQuiet(true); });
    check("grow_contact", growContact);
    check("grow_shared_human", growSharedHuman);
    std::printf("GARRISON_HOLD_PASS: cases=%d failures=%d\n", cases, failures);
    std::fflush(stdout);
    require(failures == 0, std::to_string(failures) + " Garrison Hold probe cases failed");
    return MENU_QUIT_DEFAULT;
}
