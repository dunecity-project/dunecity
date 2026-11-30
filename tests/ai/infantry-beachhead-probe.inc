// Private real-engine entry point, linked against the production objects by the adjacent runner.
// InfantryBeachhead (Stefan, 2026-11-29: "you can use infantry to capture enemy buildings on different
// rock formations and use them as a beachhead to grow a base of rocket turrets and other buildings to
// capture the terrain"). A real Brutal QuantBot (role Both) on a city map: its base rock, a separate
// rock islet across the sand with an enemy zone on it, and the enemy's own rock beyond. Nothing here
// orders a unit or a building for the bot: its own unit and build passes act, and the probe only
// watches the game. The Troopers stand further from the islet than ZoneCaptureRaid (24) and
// ZoneCaptureChain (40) reach, so with the switch off no tactic sends them there.
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <sand.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <players/QuantBot.h>
#include <players/QuantBotConfig.h>
#include <structures/ZoneStructure.h>
#include <units/MCV.h>
#include <units/UnitBase.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace InfantryBeachheadProbe {
constexpr int mapWidth = 96, mapHeight = 48;
/// Home rock x 0..23; the islet x 56..71, y 12..35; the enemy's rock x 80..95; sand between.
constexpr int homeEnd = 23, isletX0 = 56, isletX1 = 71, isletY0 = 12, isletY1 = 35, enemyX0 = 80;
const Coord target(62, 22);
constexpr Uint32 noCycle = std::numeric_limits<Uint32>::max();
/// The bound for capture and the first beachhead Rocket Turret: five game minutes.
constexpr int kBoundSeconds = 300;
/// The negative cases watch the bot for a minute (fifteen target scans and two mission gaps).
constexpr int kQuietSeconds = 60;
/// The switch-off game runs as long as the slowest switch-on game needed, and half a minute more.
Uint32 onLongestCycles = 0;
SettingsClass::GameOptionsClass modOptions;
QuantBotConfig probeConfig;

void require(bool ok, const std::string& why) {
    if(!ok) throw std::runtime_error(why);
}

bool onIslet(Coord at) { return at.x >= isletX0 && at.x <= isletX1 && at.y >= isletY0 && at.y <= isletY1; }

std::string fixtureMap() {
    std::string text = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=8\n"
                       "[MAP]\nSizeX=" + std::to_string(mapWidth) + "\nSizeY=" + std::to_string(mapHeight) + "\n";
    for(int y = 0; y < mapHeight; ++y) {
        char key[16];
        std::snprintf(key, sizeof(key), "%03d=", y);
        std::string row;
        for(int x = 0; x < mapWidth; ++x)
            row += x <= homeEnd || x >= enemyX0 || onIslet(Coord(x, y)) ? '%' : '-';
        text += key + row + "\n";
    }
    return text + "[Player1]\nCredits=0\nBrain=Team1\n[Player2]\nCredits=0\nBrain=Team2\n"
        "[UNITS]\nID001=Player1,MCV,256," + std::to_string(6 * mapWidth + 6) + ",64,Guard\n"
        "ID002=Player2,MCV,256," + std::to_string(40 * mapWidth + 88) + ",64,Guard\n";
}

struct Fixture {
    std::string name;
    std::unique_ptr<Game> game;
    House* own = nullptr;
    House* enemy = nullptr;
    QuantBot* bot = nullptr;
    std::vector<Uint32> troopers;
    std::vector<std::pair<Uint32, int>> densities; ///< every enemy lot and its declared density

    Fixture(std::string label, bool beachhead) : name(std::move(label)) {
        getQuantBotConfig() = probeConfig;
        getQuantBotConfig().force.infantryBeachhead = beachhead;
        auto rules = modOptions;
        rules.garrisoningAndCapturing = true;
        rules.fogOfWar = false;
        rules.startWithExploredMap = true;
        rules.concreteRequired = false;
        rules.immortalHumanPlayer = false;
        rules.instantBuild = false;
        GameInitSettings init("infantry-beachhead.ini", fixtureMap(), "Infantry beachhead probe", true, rules);
        init.randomSeed = 20261129;
        GameInitSettings::HouseInfo owners(HOUSE_HARKONNEN, 1);
        owners.addPlayerInfo({"Beachhead QuantBot", "qBotBrutal"});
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
        require(own && enemy && game->isCitySimEnabled() && ZoneStructure::garrisonsEnabled(),
                name + ": real city houses with Garrisoning and Capturing missing");
        for(const auto& player : own->getPlayerList())
            if(auto* q = dynamic_cast<QuantBot*>(player.get())) bot = q;
        require(bot != nullptr, name + ": the real QuantBot is missing");
        bot->setRole(AIRole::Both);
        require(bot->botConfig().force.infantryBeachhead == beachhead, name + ": the bot plays another switch value");
        // Each house's MCV deploys into its first Construction Yard.
        std::vector<MCV*> mcvs;
        for(auto* unit : unitList) if(auto* mcv = dynamic_cast<MCV*>(unit)) mcvs.push_back(mcv);
        require(mcvs.size() == 2, name + ": fixture MCVs missing");
        for(auto* mcv : mcvs) require(mcv->doDeploy(), name + ": native MCV deploy failed");
        own->startingCredits = 20000;
        own->storedCredits = own->cityCredits = 0;
        enemy->startingCredits = enemy->storedCredits = enemy->cityCredits = 0;
        own->enforceCreditCeiling();
        enemy->enforceCreditCeiling();
        // A working base: a second yard, power and the Radar that Rocket Turrets need.
        place(own, Structure_ConstructionYard, Coord(6, 38));
        for(const Coord at : {Coord(10, 6), Coord(13, 6), Coord(10, 9), Coord(13, 9)}) place(own, Structure_WindTrap, at);
        place(own, Structure_Radar, Coord(16, 6));
        for(int i = 0; i < 4; ++i)
            troopers.push_back(spawn(own, Unit_Trooper, Coord(3 + i % 2, 22 + i / 2))->getObjectID());
    }

    ~Fixture() {
        game.reset();
        currentGame = nullptr;
        pLocalPlayer = nullptr;
        pLocalHouse = nullptr;
    }

    ObjectBase* object(Uint32 id) const { return game->getObjectManager().getObject(id); }
    ZoneStructure* zone(Uint32 id) const { return dynamic_cast<ZoneStructure*>(object(id)); }
    Uint32 cycle() const { return game->getGameCycleCount(); }
    void step() {
        const Uint32 before = cycle();
        game->updateGameState();
        keepDensities();
        require(cycle() > before, name + ": native game cycle did not advance");
    }
    template<class F> bool until(int seconds, F done) {
        const Uint32 end = cycle() + MILLI2CYCLES(seconds * 1000);
        while(cycle() < end) {
            if(done()) return true;
            step();
        }
        return done();
    }
    StructureBase* place(House* house, int item, Coord at) {
        const Coord size = getStructureSize(item);
        for(int y = at.y; y < at.y + size.y; ++y) for(int x = at.x; x < at.x + size.x; ++x)
            require(currentGameMap->tileExists(x, y) && currentGameMap->getTile(x, y)->isRock()
                    && !currentGameMap->getTile(x, y)->hasAGroundObject(), name + ": occupied or sand fixture footprint");
        auto* result = house->placeStructure(NONE_ID, item, at.x, at.y, true, true);
        require(result != nullptr, name + ": real structure placement failed");
        result->setVisible(VIS_ALL, true);
        return result;
    }
    ZoneStructure* addZone(House* house, Coord at, int density) {
        auto* result = dynamic_cast<ZoneStructure*>(place(house, Structure_ZoneResidential, at));
        require(result != nullptr, name + ": zone structure missing");
        if(density > 0) result->setStartingLevel(density);
        densities.emplace_back(result->getObjectID(), currentGameMap->getTile(at)->getCityZoneDensity());
        return result;
    }
    // An empty unpowered lot vacates a density step every city day; each enemy lot keeps its
    // declared density (its garrison capacity) until a garrison holds it.
    void keepDensities() {
        for(const auto& [id, density] : densities)
            if(auto* lot = zone(id); lot && !lot->isGarrisoned()
               && currentGameMap->getTile(lot->getLocation())->getCityZoneDensity() != density)
                lot->setStartingLevel(density);
    }
    UnitBase* spawn(House* house, int item, Coord at) {
        auto* unit = house->createUnit(item, true);
        require(unit != nullptr && currentGameMap->tileExists(at)
                && !currentGameMap->getTile(at)->hasANonInfantryGroundObject(), name + ": unit creation failed");
        unit->deploy(at);
        unit->setVisible(VIS_ALL, true);
        require(unit->isActive() && unit->getHealth() > 0, name + ": deployment did not activate the real unit");
        return unit;
    }
    /// The bot's standing Rocket Turrets on the islet.
    int isletTurrets() const {
        int count = 0;
        for(const auto* structure : structureList)
            if(structure->getOwner() == own && structure->getItemID() == Structure_RocketTurret
               && structure->getHealth() > 0 && onIslet(structure->getLocation())) ++count;
        return count;
    }
    /// The bot's buildings on the islet other than zones it captured.
    int isletBuilt() const {
        int count = 0;
        for(const auto* structure : structureList)
            if(structure->getOwner() == own && structure->getHealth() > 0 && onIslet(structure->getLocation())
               && structure->getOriginalHouseID() == own->getHouseID()) ++count;
        return count;
    }
};

struct Watch {
    Uint32 order = noCycle, capture = noCycle, turret = noCycle, firstTurretOrder = noCycle, firstZoneOrder = noCycle;
};

/// One step's observations: first mission, capture, turret order, zone order and standing turret.
void observe(Fixture& f, const ZoneStructure* lot, Uint32 lotID, Watch& watch) {
    const auto& counts = f.bot->beachheadCounts_;
    if(watch.order == noCycle && counts.orders > 0) watch.order = f.cycle();
    if(watch.capture == noCycle && f.zone(lotID) && f.zone(lotID)->getOwner() == f.own) watch.capture = f.cycle();
    if(watch.firstTurretOrder == noCycle && counts.turretsOrdered > 0) watch.firstTurretOrder = f.cycle();
    if(watch.firstZoneOrder == noCycle && counts.zonesOrdered > 0) watch.firstZoneOrder = f.cycle();
    if(watch.turret == noCycle && f.isletTurrets() > 0) watch.turret = f.cycle();
    (void)lot;
}

void report(const char* name, Fixture& f, int density, Uint32 start, const Watch& watch, Uint32 lotID) {
    const auto& c = f.bot->beachheadCounts_;
    const auto* lot = f.zone(lotID);
    std::printf("INFANTRY_BEACHHEAD_RESULT: name=%s switch=%d density=%d start=%u order=%u capture=%u first_turret_order=%u"
                " first_zone_order=%u turret=%u islet_turrets=%d islet_built=%d zone_owner=%d garrison=%d orders=%d captured=%d"
                " abandoned=%d made=%d turrets_ordered=%d turrets_placed=%d zones_ordered=%d zones_placed=%d end=%u\n",
                name, int(f.bot->botConfig().force.infantryBeachhead), density, start, watch.order, watch.capture,
                watch.firstTurretOrder, watch.firstZoneOrder, watch.turret, f.isletTurrets(), f.isletBuilt(),
                lot ? lot->getOwner()->getHouseID() : -1, lot ? lot->getGarrisonSize() : -1, c.orders, c.captured,
                c.abandoned, c.made, c.turretsOrdered, c.turretsPlaced, c.zonesOrdered, c.zonesPlaced, f.cycle());
    std::fflush(stdout);
}

/// The switch on: the bot's own passes send the crew, capture the islet lot and build a Rocket Turret
/// on the islet, the turret ordered before any zone, all within kBoundSeconds.
void captureAndBuild(const char* name, int density) {
    Fixture f(name, true);
    auto* lot = f.addZone(f.enemy, target, density);
    const Uint32 lotID = lot->getObjectID();
    // A house lot (density 0) has no garrison places and is taken from outside; a developed lot is garrisoned.
    require((lot->getGarrisonCapacity() > 0) == (density > 0), std::string(name) + ": fixture lot has another garrison mode");
    f.bot->refreshBeachheadFormations(f.cycle());
    const int home = f.bot->beachheadFormationAt(6, 20), islet = f.bot->beachheadFormationAt(target.x, target.y);
    require(home > 0 && islet > 0 && home != islet && f.bot->beachheadFormationAt(enemyX0 + 2, 20) != islet,
            std::string(name) + ": the islet is not its own rock formation");
    const Uint32 start = f.cycle();
    Watch watch;
    const bool done = f.until(kBoundSeconds, [&] {
        observe(f, lot, lotID, watch);
        return watch.turret != noCycle && f.bot->beachheadCounts_.turretsPlaced > 0;
    });
    report(name, f, density, start, watch, lotID);
    if(watch.turret != noCycle) onLongestCycles = std::max(onLongestCycles, watch.turret - start);
    require(watch.order != noCycle, std::string(name) + ": no beachhead mission was ordered");
    require(f.bot->beachheadCounts_.orders == 1 || watch.capture != noCycle,
            std::string(name) + ": missions repeated without a capture");
    require(watch.capture != noCycle && watch.order <= watch.capture, std::string(name) + ": the islet lot was not captured");
    if(density > 0) {
        const auto* held = f.zone(lotID);
        require(held && held->getGarrisonSize() > 0, std::string(name) + ": the captured lot has no garrison");
        for(Uint32 id : held->getGarrison())
            require(std::find(f.troopers.begin(), f.troopers.end(), id) != f.troopers.end(),
                    std::string(name) + ": a garrison member is not one of the bot's Troopers");
    }
    require(done && f.isletTurrets() > 0 && f.bot->beachheadCounts_.turretsPlaced > 0,
            std::string(name) + ": no beachhead Rocket Turret stood on the islet within the bound");
    require(watch.firstTurretOrder != noCycle && watch.capture <= watch.firstTurretOrder
            && (watch.firstZoneOrder == noCycle || watch.firstTurretOrder <= watch.firstZoneOrder),
            std::string(name) + ": the first beachhead order was not a Rocket Turret after the capture");
    require(f.bot->beachheadCounts_.made >= 1, std::string(name) + ": the beachhead was not recorded as made");
}

/// The switch off: the same game sends no mission and builds nothing on the islet.
void switchOff() {
    Fixture f("off", false);
    auto* lot = f.addZone(f.enemy, target, 0);
    const Uint32 lotID = lot->getObjectID();
    const Uint32 start = f.cycle();
    Watch watch;
    const int seconds = onLongestCycles == 0 ? kBoundSeconds
        : std::min<int>(kBoundSeconds, int(onLongestCycles * GAMESPEED_DEFAULT / 1000) + 30);
    f.until(seconds, [&] { observe(f, lot, lotID, watch); return false; });
    report("off", f, 0, start, watch, lotID);
    const auto& c = f.bot->beachheadCounts_;
    require(c.orders == 0 && c.captured == 0 && c.made == 0 && c.turretsOrdered == 0 && c.zonesOrdered == 0
            && !f.bot->beachheadMission_.active && !f.bot->beachheadPlan_.active,
            "off: the switched-off bot acted on a beachhead");
    require(f.isletTurrets() == 0 && f.isletBuilt() == 0, "off: the switched-off bot built on the islet");
    // Whether the army's ordinary attack took the lot anyway is reported (capture=), not judged: with the
    // switch off a captured islet lot gets no beachhead build-out, which is what this case measures.
}

/// Not lightly defended: an enemy Rocket Turret within nine tiles of the islet lot.
void guarded() {
    Fixture f("guarded", true);
    auto* lot = f.addZone(f.enemy, target, 0);
    const Uint32 lotID = lot->getObjectID();
    f.place(f.enemy, Structure_RocketTurret, Coord(target.x - 3, target.y + 4));
    const Uint32 start = f.cycle();
    Watch watch;
    f.until(kQuietSeconds, [&] { observe(f, lot, lotID, watch); return false; });
    report("guarded", f, 0, start, watch, lotID);
    require(f.bot->beachheadCounts_.orders == 0 && !f.bot->beachheadMission_.active,
            "guarded: a crew was sent at a lot covered by an enemy turret");
}

/// On our own rock: an enemy lot on the formation of our base is no beachhead target.
void connected() {
    Fixture f("connected", true);
    auto* lot = f.addZone(f.enemy, Coord(20, 30), 0);
    const Uint32 lotID = lot->getObjectID();
    f.bot->refreshBeachheadFormations(f.cycle());
    require(f.bot->beachheadFormationAt(20, 30) == f.bot->beachheadFormationAt(6, 6),
            "connected: the lot is not on the base's rock formation");
    const Uint32 start = f.cycle();
    Watch watch;
    f.until(kQuietSeconds, [&] { observe(f, lot, lotID, watch); return false; });
    report("connected", f, 0, start, watch, lotID);
    require(f.bot->beachheadCounts_.orders == 0 && f.bot->beachheadCounts_.made == 0,
            "connected: a lot on the base's own rock was taken as a beachhead");
}

/// The way there (bh225 air-1v3: the whole crew died on its way in 110 of 167 missions). An enemy Gun
/// Turret stands on the straight way from the bot's Troopers to the islet lot, well beyond the lot's
/// turret and guard radii, where the old rule sent the crew: while it stands no crew is sent, and the
/// lot is refused for its way; once it is destroyed the same lot is ordered and captured.
void wayUnderFire() {
    Fixture f("way_under_fire", true);
    auto* lot = f.addZone(f.enemy, target, 0);
    const Uint32 lotID = lot->getObjectID();
    const Coord post(40, 22);
    currentGameMap->getTile(post)->setType(Terrain_Rock);
    const Uint32 turretID = f.place(f.enemy, Structure_GunTurret, post)->getObjectID();
    require(blockDistance(post, lot->getClosestPoint(post)) > 12, "way_under_fire: the turret guards the lot itself");
    const Uint32 start = f.cycle();
    Watch watch;
    f.until(kQuietSeconds, [&] { observe(f, lot, lotID, watch); return false; });
    const auto& funnel = f.bot->beachheadFunnel_;
    const int refused = funnel.wayUnsafe, before = f.bot->beachheadCounts_.orders;
    require(f.object(turretID) != nullptr, "way_under_fire: the turret fell before the quiet minute ended");
    require(before == 0 && !f.bot->beachheadMission_.active, "way_under_fire: a crew was sent along a way under fire");
    require(refused > 0, "way_under_fire: the lot was never refused for its way");
    f.object(turretID)->handleDamage(100000, NONE_ID, f.own);
    const Uint32 cleared = f.cycle();
    const bool ordered = f.until(30, [&] { observe(f, lot, lotID, watch); return f.bot->beachheadCounts_.orders > 0; });
    f.until(kBoundSeconds, [&] { observe(f, lot, lotID, watch); return watch.capture != noCycle; });
    report("way_under_fire", f, 0, start, watch, lotID);
    std::printf("INFANTRY_BEACHHEAD_WAY: name=way_under_fire refused_way=%d orders_under_fire=%d cleared=%u order=%u"
                " capture=%u\n", refused, before, cleared, watch.order, watch.capture);
    std::fflush(stdout);
    require(f.object(turretID) == nullptr, "way_under_fire: the turret was not destroyed");
    require(ordered && watch.order >= cleared, "way_under_fire: no crew was sent once the way was clear");
    require(watch.capture != noCycle, "way_under_fire: the lot was not captured once the way was clear");
}

/// Fit to go: with every Trooper hurt to 60% (above the garrison passes' half-health mark, below
/// kCrewHealthPercent) no crew is sent and the soldiers are counted unfit; healed, they go.
void hurtCrew() {
    Fixture f("hurt_crew", true);
    auto* lot = f.addZone(f.enemy, target, 0);
    const Uint32 lotID = lot->getObjectID();
    const auto hurt = [&](int percent) {
        for(const Uint32 id : f.troopers) {
            auto* unit = dynamic_cast<UnitBase*>(f.object(id));
            require(unit != nullptr, "hurt_crew: a Trooper is missing");
            unit->setHealth(FixPoint(unit->getMaxHealth()) * percent / 100);
        }
    };
    hurt(60);
    const Uint32 start = f.cycle();
    Watch watch;
    f.until(kQuietSeconds, [&] { observe(f, lot, lotID, watch); return false; });
    const int unfit = f.bot->beachheadFunnel_.crewUnfit, before = f.bot->beachheadCounts_.orders;
    require(before == 0 && !f.bot->beachheadMission_.active, "hurt_crew: a crew of hurt Troopers was sent");
    require(unfit > 0, "hurt_crew: the hurt Troopers were never counted unfit");
    hurt(100);
    const Uint32 healed = f.cycle();
    const bool ordered = f.until(30, [&] { observe(f, lot, lotID, watch); return f.bot->beachheadCounts_.orders > 0; });
    report("hurt_crew", f, 0, start, watch, lotID);
    std::printf("INFANTRY_BEACHHEAD_FIT: name=hurt_crew crew_unfit=%d orders_hurt=%d healed=%u order=%u\n",
                unfit, before, healed, watch.order);
    std::fflush(stdout);
    require(ordered && watch.order >= healed, "hurt_crew: no crew was sent once the Troopers were healed");
}

/// The abandoned line says why: a crew killed on its way ends its mission as crew_killed (the runner
/// reads each member's fate from the line).
void crewKilled() {
    Fixture f("crew_killed", true);
    auto* lot = f.addZone(f.enemy, target, 0);
    const Uint32 lotID = lot->getObjectID();
    const Uint32 start = f.cycle();
    Watch watch;
    const bool sent = f.until(30, [&] { observe(f, lot, lotID, watch); return f.bot->beachheadMission_.active; });
    require(sent, "crew_killed: no crew was sent");
    const auto crew = f.bot->beachheadMission_.crew;
    f.until(5, [&] { observe(f, lot, lotID, watch); return false; });
    for(const Uint32 id : crew)
        if(auto* unit = id == NONE_ID ? nullptr : f.object(id)) unit->handleDamage(100000, NONE_ID, f.enemy);
    const bool ended = f.until(10, [&] { observe(f, lot, lotID, watch); return !f.bot->beachheadMission_.active; });
    report("crew_killed", f, 0, start, watch, lotID);
    require(ended && f.bot->beachheadCounts_.abandoned == 1 && f.bot->beachheadCounts_.captured == 0,
            "crew_killed: the mission of a killed crew did not end as abandoned");
}

/// Campaigns never: the same switch reads off for a campaign controller.
void campaignGate() {
    Fixture f("campaign_gate", true);
    require(f.bot->infantryBeachheadEnabled(), "campaign_gate: the switch is off in a custom city game");
    const auto saved = f.bot->gameMode;
    f.bot->gameMode = QuantBot::GameMode::Campaign;
    const bool campaign = f.bot->infantryBeachheadEnabled();
    f.bot->gameMode = saved;
    require(!campaign, "campaign_gate: the switch acts for a campaign controller");
    std::printf("INFANTRY_BEACHHEAD_RESULT: name=campaign_gate custom=1 campaign=%d\n", int(campaign));
}
} // namespace InfantryBeachheadProbe

int runInfantryBeachheadProbe() {
    using namespace InfantryBeachheadProbe;
    settings.general.playerName = "Beachhead observer";
    require(ModManager::instance().setActiveMod("dunecity"), "Normal bundled Dune City content missing");
    modOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    probeConfig = getQuantBotConfig();
    struct Restore { QuantBotConfig value; ~Restore() { getQuantBotConfig() = value; } } restore{probeConfig};
    int failures = 0, cases = 0;
    auto check = [&](const char* name, const std::function<void()>& test) {
        ++cases;
        const Uint32 began = SDL_GetTicks();
        try {
            test();
            std::printf("INFANTRY_BEACHHEAD_CASE: name=%s pass=1 wall_ms=%lld\n", name, (long long)(SDL_GetTicks() - began));
        } catch(const std::exception& error) {
            ++failures;
            currentGame = nullptr;
            std::printf("INFANTRY_BEACHHEAD_FAIL: name=%s pass=0 wall_ms=%lld reason=%s\n", name,
                        (long long)(SDL_GetTicks() - began), error.what());
        }
        std::fflush(stdout);
    };
    check("on_house", [] { captureAndBuild("on_house", 0); });
    check("on_garrison", [] { captureAndBuild("on_garrison", 2); });
    check("off", switchOff);
    check("guarded", guarded);
    check("connected", connected);
    check("way_under_fire", wayUnderFire);
    check("hurt_crew", hurtCrew);
    check("crew_killed", crewKilled);
    check("campaign_gate", campaignGate);
    if(failures == 0) std::printf("INFANTRY_BEACHHEAD_PASS: cases=%d\n", cases);
    std::fflush(stdout);
    require(failures == 0, std::to_string(failures) + " infantry beachhead probe cases failed");
    return MENU_QUIT_DEFAULT;
}
