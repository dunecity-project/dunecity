// The Mega Drive hack's movement times and weapons, measured on live units (Razor's own list of what was wrong, 26.12.2026).
#include <Bullet.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/GFXManager.h>
#include <FileClasses/INIFile.h>
#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <FileClasses/LoadSavePNG.h>
#include <misc/DrawingRectHelper.h>
#include <misc/RazorMissionsCampaign.h>
#include <misc/RazorMissionRules.h>
#include <misc/ZoomSteps.h>
#include <Menu/RandomSkirmishMenu.h>
#include <mod/ModManager.h>
#include <players/RazorAIPlayer.h>
#include <units/Frigate.h>
#include <units/GroundUnit.h>
#include <units/Harvester.h>
#include <units/RazorMovement.h>
#include <units/SandWorm.h>
#include <units/TankBase.h>
#include <sand.h>
#include <structures/ConstructionYard.h>
#include <structures/Palace.h>
#include <structures/Refinery.h>
#include <structures/StarPort.h>
#include <structures/TurretBase.h>
#include <units/Trooper.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace RazorCombatProbe {

inline void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("RAZOR_COMBAT_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

/// A 64x64 rock field without any player who gives orders, or with an AI \a partner on the player's house, or with
/// \a fremen on the player's side.
inline std::unique_ptr<Game> field(const char* partner = nullptr, bool fremen = false) {
    std::string map = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTimeOut=0\nTechLevel=9\n[MAP]\nSizeX=64\nSizeY=64\n";
    for(int row = 0; row < 64; ++row) map += fmt::sprintf("%03d=", row) + std::string(64, '%') + "\n";
    map += "[Player1]\nCredits=5000\nQuota=0\n[Player2]\nCredits=5000\nQuota=0\n";
    map += "[UNITS]\n"
           "ID001=Player1,MCV,256,0,64,Area Guard\nID002=Player2,MCV,256,4095,64,Area Guard\n";
    if(fremen) {    // named houses: the numbered sections go to the houses in any order
        for(const auto& [section, house] : {std::pair<std::string, std::string>{"Player1", "Atreides"}, {"Player2", "Harkonnen"}})
            for(size_t at; (at = map.find(section)) != std::string::npos;) map.replace(at, section.size(), house);
        map += "[Fremen]\nCredits=0\nQuota=0\nMaxUnit=0\n";
    }
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar = false;
    options.startWithExploredMap = true;
    GameInitSettings init("razor-combat.ini", map, "Razor combat", true, options);
    init.randomSeed = 4242;
    GameInitSettings::HouseInfo human(HOUSE_ATREIDES, 1), enemy(HOUSE_HARKONNEN, 2);
    human.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
    if(partner != nullptr) human.addPlayerInfo({"Partner", partner});
    enemy.addPlayerInfo({"Enemy", HUMANPLAYERCLASS});
    init.addHouseInfo(human);
    init.addHouseInfo(enemy);
    if(fremen) {
        GameInitSettings::HouseInfo ally(HOUSE_FREMEN, 1);
        ally.addPlayerInfo({"Fremen", HUMANPLAYERCLASS});
        init.addHouseInfo(ally);
    }
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    game->bReplay = true;
    game->initGame(init);
    game->bReplay = false;
    game->initializeGameLoop();
    return game;
}

inline GroundUnit* place(Game& game, HOUSETYPE house, int item, Coord at) {
    auto* unit = dynamic_cast<GroundUnit*>(game.getHouse(house)->createUnit(item, true));
    require(unit != nullptr, "Could not create " + resolveItemName(item));
    unit->deploy(at);
    unit->doSetAttackMode(STOP);
    return unit;
}

inline void check() {
    auto game = field();
    const auto step = [&](int cycles) { for(int i = 0; i < cycles; ++i) game->updateGameState(); };

    // Every unit but the two that keep the houses alive, and then the soldiers who got out of them.
    const auto clear = [&] {
        for(int round = 0; round < 2; ++round) {
            const std::vector<UnitBase*> units(unitList.begin(), unitList.end());
            for(UnitBase* unit : units)
                if(unit->getLocation() != Coord(0, 0) && unit->getLocation() != Coord(63, 63)) unit->destroy();
            step(5);
        }
    };

    // Authored metatiles distinguish rock from partly sandy rock even though both import as '%'.
    currentGameMap->setMegaDriveMetatile(10, 10, 16, Terrain_Rock);  // partly rock
    require(!currentGameMap->okayToPlaceStructure(10, 10, 1, 1, false, nullptr), "Partly sandy rock accepted a building");
    game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_Slab1, 10, 10, false);
    require(!currentGameMap->getTile(10, 10)->isConcrete(), "Partly sandy rock accepted a slab");
    currentGameMap->setMegaDriveMetatile(10, 10, 124, Terrain_Rock); // entirely rock
    require(currentGameMap->okayToPlaceStructure(10, 10, 1, 1, false, nullptr), "Whole rock refused a building");
    currentGameMap->setMegaDriveMetatile(10, 10, 16, Terrain_Rock);
    game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_Slab1, 10, 10, true, true);
    require(currentGameMap->getTile(10, 10)->isConcrete() && currentGameMap->isBuildableRock(10, 10),
            "An authored slab on an edge did not survive");
    currentGameMap->getTile(10, 10)->setType(Terrain_Rock);
    currentGameMap->getTile(14, 10)->setType(Terrain_Sand);
    require(!currentGameMap->isBuildableRock(13, 10), "A generated partly sandy rock picture accepted construction");
    currentGameMap->getTile(14, 10)->setType(Terrain_Rock);

    // The ROM closes blooms to wheels and harvesters, not to tracks or feet.
    for(int y = 0; y < 64; ++y) for(int x = 0; x < 64; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
    const Coord bloom(12, 20);
    for(int item : {Unit_Quad, Unit_Harvester, Unit_Tank, Unit_Soldier}) {
        auto* unit = place(*game, HOUSE_ATREIDES, item, Coord(8, 20));
        currentGameMap->getTile(bloom)->setType(Terrain_SpiceBloom);
        const bool allowed = item == Unit_Tank || item == Unit_Soldier;
        require(unit->canPass(bloom.x, bloom.y) == allowed, resolveItemName(item) + " has the wrong bloom access");
        if(!allowed) {
            unit->doMove2Pos(Coord(20, 20), true);
            for(int cycle = 0; cycle < 1000 && unit->getX() < 20; ++cycle) {
                step(1);
                require(unit->getLocation() != bloom, resolveItemName(item) + " drove across a closed bloom");
            }
            require(unit->getX() == 20, resolveItemName(item) + " could not drive around a bloom");
            unit->doMove2Pos(bloom, true);
            step(1000);
            require(unit->getLocation() != bloom && blockDistance(unit->getLocation(), bloom) <= FixPt_SQRT2,
                    resolveItemName(item) + " did not approach a click on a closed bloom");
            currentGameMap->getTile(unit->getLocation())->setType(Terrain_SpiceBloom);
            const Coord escape(unit->getX() + 3, unit->getY());
            unit->doMove2Pos(escape, true);
            step(600);
            require(unit->getLocation() == escape, resolveItemName(item) + " could not leave a bloom underneath it");
        }
        clear();
    }
    Coord spice;
    require(!currentGameMap->findSpice(spice, bloom), "Harvester search selected an otherwise empty bloom field");
    for(int y = 8; y <= 32; ++y) currentGameMap->getTile(18, y)->setType(Terrain_Spice); // the search samples each ring
    require(currentGameMap->findSpice(spice, bloom) && spice.x == 18, "Harvester search did not pass over blooms to ordinary spice");
    SDL_Log("RAZOR_TERRAIN: whole-rock placement, authored foundations, bloom routing and spice search passed");

    // Both ends of a move can leave tracks. Use separate lanes so a heavy vehicle
    // cannot hide a light vehicle's mistake (or vice versa).
    int lane = 14;
    for(int item : {Unit_Trike, Unit_Quad, Unit_RocketTrike, Unit_Tank}) {
        for(int x = 5; x <= 9; ++x) currentGameMap->getTile(x, lane)->setType(Terrain_Sand);
        auto* vehicle = place(*game, HOUSE_ATREIDES, item, Coord(5, lane));
        vehicle->doMove2Pos(Coord(9, lane), true);
        step(240);
        require(vehicle->getLocation() == Coord(9, lane), "Track check did not reach the end of the lane");
        for(int x : {5, 9})
            require(currentGameMap->getTile(x, lane)->hasActiveTrack(game->getGameCycleCount()) == (item == Unit_Tank),
                    resolveItemName(item) + " left the wrong tracks on sand");
        clear();
        lane += 2;
    }

    // Every ground unit crosses rock, sand and dunes in the hack's own time.
    for(const TERRAINTYPE terrain : {Terrain_Sand, Terrain_Dunes, Terrain_Rock}) {
        // The whole field: units would drive around slow ground.
        for(int y = 0; y < 64; ++y) for(int x = 0; x < 64; ++x) currentGameMap->getTile(x, y)->setType(terrain);
        std::vector<int> items;
        for(const auto& entry : RazorMovementRomData::kUnits) items.push_back(entry.item);
        if(terrain != Terrain_Rock) items.push_back(Unit_TameSandworm);
        for(const int item : items) {
            if(item == Unit_Infantry || item == Unit_Troopers) continue;    // orders; a Soldier or Trooper walks out
            auto* unit = place(*game, HOUSE_ATREIDES, item, Coord(4, 11));
            unit->doMove2Pos(Coord(20, 11), true);
            // The middle one of its times for a tile, as a detour around something takes slower diagonal steps.
            std::vector<int> times;
            int lastX = unit->getX(), changed = 0;
            for(int cycle = 0; cycle < 3000 && unit->getX() < 18; ++cycle) {
                step(1);
                if(unit->getX() == lastX) continue;
                if(lastX > 5) times.push_back(cycle - changed);
                lastX = unit->getX();
                changed = cycle;
            }
            require(times.size() >= 10, resolveItemName(item) + " did not drive its lane");
            std::sort(times.begin(), times.end());
            const double frames = times[times.size()/2]*GAMESPEED_DEFAULT*60/1000.0;
            const int expected = isSandwormUnit(item) ? 35 : RazorMovement::tileFrames(item, terrain, false, false);
            SDL_Log("RAZOR_SPEED: terrain=%d unit=%s frames=%.2f rom=%d", terrain, resolveItemName(item).c_str(), frames, expected);
            require(std::abs(frames - expected) < 1.0, resolveItemName(item) + " does not move at the hack's speed: "
                    + std::to_string(frames) + " frames a tile instead of " + std::to_string(expected));
            clear();
        }
    }

    // Long-range units stop as soon as the target is in range, and while they drive to a distant building they take on
    // a tank that comes at them before it is close.
    for(const int item : {Unit_Launcher, Unit_EliteLauncher, Unit_SonicTrike}) {
        for(const bool ambushed : {false, true}) {
            auto* shooter = place(*game, HOUSE_ATREIDES, item, Coord(10, 30));
            auto* target = place(*game, HOUSE_HARKONNEN, ambushed ? Unit_Tank : Unit_MCV, Coord(ambushed ? 34 : 26, 30));
            StructureBase* building = ambushed
                ? game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_WindTrap, 40, 32, true, true) : nullptr;
            const Uint32 shooterID = shooter->getObjectID();
            if(ambushed) {
                shooter->doSetAttackMode(HUNT);
                shooter->doAttackObject(building, false);
                target->doMove2Pos(Coord(4, 30), true);
            } else {
                shooter->doAttackObject(target, true);
            }
            double first = -1, closest = 99;
            for(int cycle = 0, left = 300; cycle < 2500 && left > 0; ++cycle) {
                target->setHealth(target->getMaxHealth());
                shooter->setHealth(shooter->getMaxHealth());
                step(1);
                closest = std::min(closest, shooter->getWeaponDistanceTo(*target).toDouble());
                if(first < 0 && std::any_of(bulletList.begin(), bulletList.end(), [&](const Bullet* b) { return b->shooterID == shooterID; }))
                    first = closest;
                if(first >= 0) left = ambushed ? 0 : left - 1;
            }
            const int range = shooter->getWeaponRange();
            SDL_Log("RAZOR_RANGE: unit=%s ambushed=%d range=%d first=%.2f closest=%.2f", resolveItemName(item).c_str(), ambushed, range, first, closest);
            require(first > range - (ambushed ? 2.5 : 0.1) && (ambushed || closest > range - 0.1),
                    resolveItemName(item) + " drives closer than its weapon's range before it fires");
            if(building) building->destroy();
            clear();
            step(200);
        }
    }

    // What a unit fires at a target this many tiles to the east, and what the shell hits.
    const auto shot = [&](int item, int tiles, int between = NONE_ID) {
        auto* shooter = place(*game, HOUSE_ATREIDES, item, Coord(30, 30));
        auto* target = place(*game, HOUSE_HARKONNEN, Unit_MCV, Coord(30 + tiles, 30));
        StructureBase* building = between == static_cast<int>(NONE_ID) ? nullptr
            : game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, between, 32, 30, true, true);
        require(between == static_cast<int>(NONE_ID) || building != nullptr, "Could not place the building between them");
        const Uint32 shooterID = shooter->getObjectID(), targetID = target->getObjectID(), buildingID = building ? building->getObjectID() : NONE_ID;
        const FixPoint whole = building ? building->getHealth() : FixPoint(0);
        shooter->doAttackObject(target, true);
        int fired = -1;
        bool hit = false, buildingHit = false;
        for(int cycle = 0; cycle < 600 && !hit && !buildingHit; ++cycle) {
            step(1);
            for(const Bullet* bullet : bulletList)
                if(bullet->shooterID == shooterID) fired = bullet->getBulletID();
            const auto* now = game->getObjectManager().getObject(targetID);
            hit = now == nullptr || now->getHealth() < now->getMaxHealth();
            if(building) {
                const auto* house = game->getObjectManager().getObject(buildingID);
                buildingHit = house == nullptr || house->getHealth() < whole;
            }
        }
        struct Result { int fired; bool hit, buildingHit; } result{fired, hit, buildingHit};
        if(auto* object = game->getObjectManager().getObject(buildingID)) object->destroy();
        clear();
        step(200);
        return result;
    };
    for(const auto& [item, near, close, range] : {std::tuple{Unit_Trooper, 2, Bullet_ShellSmall, 4},
                                                  std::tuple{Unit_EliteSiegeTank, 5, Bullet_ShellLarge, 7}}) {
        const auto gun = shot(item, near), rocket = shot(item, range);
        SDL_Log("RAZOR_WEAPON: unit=%s near=%d far=%d", resolveItemName(item).c_str(), gun.fired, rocket.fired);
        require(gun.hit && gun.fired == close, resolveItemName(item) + " must fire its gun up close");
        require(rocket.hit && rocket.fired == Bullet_SmallRocket, resolveItemName(item) + " must fire mini-rockets at range");
    }
    const auto over = shot(Unit_SiegeTank, 4, Structure_WindTrap), wall = shot(Unit_SiegeTank, 4, Structure_Wall);
    SDL_Log("RAZOR_SHELL: building hit=%d/%d wall hit=%d/%d", over.hit, over.buildingHit, wall.hit, wall.buildingHit);
    require(over.hit && !over.buildingHit, "A shell must fly over a building");
    require(!wall.hit && wall.buildingHit, "A wall must stop a shell");

    // The Devastator is a tank: its hull stays as it is while the turret follows the enemy.
    auto* devastator = dynamic_cast<TankBase*>(place(*game, HOUSE_ATREIDES, Unit_Devastator, Coord(30, 40)));
    require(devastator != nullptr && devastator->isTurreted(), "The Devastator has no turret of its own");
    auto* enemy = place(*game, HOUSE_HARKONNEN, Unit_MCV, Coord(30, 37));
    devastator->setAngle(RIGHT);
    devastator->doAttackObject(enemy, true);
    for(int cycle = 0; cycle < 600 && enemy->getHealth() == enemy->getMaxHealth(); ++cycle) step(1);
    SDL_Log("RAZOR_TURRET: hull=%d turret=%d hit=%d", devastator->getAngle(), devastator->getTurretAngle(),
            enemy->getHealth() < enemy->getMaxHealth());
    require(enemy->getHealth() < enemy->getMaxHealth() && devastator->getAngle() == RIGHT && devastator->getTurretAngle() == UP,
            "The Devastator turned its hull instead of its turret");

    // It also shoots at what it drives past, and leaves tracks in the sand.
    clear();
    for(int y = 30; y < 50; ++y) for(int x = 0; x < 64; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
    auto* driver = place(*game, HOUSE_ATREIDES, Unit_Devastator, Coord(24, 40));
    enemy = place(*game, HOUSE_HARKONNEN, Unit_MCV, Coord(32, 37));
    driver->doSetAttackMode(GUARD);
    driver->doMove2Pos(Coord(44, 40), true);
    bool shotOnTheWay = false;
    for(int cycle = 0; cycle < 1200 && !shotOnTheWay; ++cycle) {
        step(1);
        shotOnTheWay = driver->isMoving() && enemy->getHealth() < enemy->getMaxHealth();
    }
    const auto* passed = currentGameMap->getTile(driver->getX() - 1, driver->getY());
    SDL_Log("RAZOR_DRIVE: shot=%d at=%d,%d tracks=%u", shotOnTheWay, driver->getX(), driver->getY(), passed->tracksCreationTime[RIGHT]);
    require(shotOnTheWay, "A tank on its way does not shoot at what it passes");
    require(passed->tracksCreationTime[RIGHT] != 0, "A tank leaves no tracks in the sand");
    // Damage in one minute (3600 frames) to a target that does not die, one tile inside the weapon's range, next to what
    // the running ROM did (R82 V25; the heavy rockets with the multipliers of 19.03.2026).
    clear();
    for(int y = 0; y < 64; ++y) for(int x = 0; x < 64; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Rock);
    struct Fire { int item, tiles; std::array<int, 4> rom; };
    constexpr std::array<int, 4> targets{Unit_Soldier, Unit_Tank, Unit_Trike, Unit_Harvester};
    static constexpr Fire kFire[] = {
        {Unit_Soldier, 3, {3360, 140, 560, 560}},                {Unit_Trooper, 6, {242, 1980, 990, 990}},
        {Unit_GasInfantry, 5, {26700, 1068, 4450, 4450}},        {Unit_EliteSiegeTank, 6, {814, 2200, 3300, 2200}},
        {Unit_Saboteur, 3, {8160, 340, 1360, 1360}},             {Unit_Launcher, 7, {1400, 1400, 1400, 2800}},
        {Unit_EliteLauncher, 7, {1400, 1400, 1400, 2800}},       {Unit_Tank, 4, {390, 1040, 1560, 1040}},
        {Unit_SiegeTank, 4, {924, 2520, 3780, 2520}},            {Unit_Devastator, 4, {1036, 2800, 4200, 2800}},
        {Unit_SonicTank, 5, {1728, 3936, 2784, 3936}},           {Unit_Trike, 3, {3480, 145, 580, 580}},
        {Unit_FlameTank, 4, {495, 1350, 2025, 1350}},            {Unit_Quad, 4, {5760, 240, 960, 960}},
        {Unit_RocketTrike, 6, {308, 2520, 1260, 1215}},          {Unit_ChemicalSiegeTank, 6, {2250, 6000, 9000, 6000}},
        {Unit_SonicTrike, 8, {4200, 4000, 4200, 4050}}};
    {
        // Combat planes fly half as fast again as in the ROM (0.057 and 0.0727), as the hack's author asked.
        constexpr int kTough = 30000;
        std::array<int, 4> own{};
        for(size_t t = 0; t < targets.size(); ++t)
            own[t] = std::exchange(game->objectData.data[targets[t]][HOUSE_HARKONNEN].hitpoints, kTough);
        struct Pair { Uint32 shooter, target; int volley; double damage = 0; int hits = 0; };
        std::vector<Pair> pairs;
        for(size_t row = 0; row < std::size(kFire); ++row)
            for(size_t t = 0; t < targets.size(); ++t) {
                const Coord at(3 + static_cast<int>(t)*16, 4 + static_cast<int>(row)*3);
                auto* shooter = place(*game, HOUSE_ATREIDES, kFire[row].item, at);
                auto* target = place(*game, HOUSE_HARKONNEN, targets[t], at + Coord(kFire[row].tiles, 0));
                shooter->setAngle(RIGHT);
                shooter->doAttackObject(target, true);
                target->doSetAttackMode(STOP);
                pairs.push_back({shooter->getObjectID(), target->getObjectID(), kFire[row].item == Unit_SonicTank ? 8 : shooter->firesTwice() ? 2 : 1});
            }
        for(int cycle = 0; cycle < 3750; ++cycle) {
            step(1);
            for(Pair& pair : pairs) {
                auto* shooter = game->getObjectManager().getObject(pair.shooter);
                auto* target = game->getObjectManager().getObject(pair.target);
                const size_t at = static_cast<size_t>(&pair - pairs.data());
                require(shooter != nullptr && target != nullptr, resolveItemName(kFire[at/targets.size()].item)
                        + (shooter == nullptr ? " died firing at " : " wiped out ") + resolveItemName(targets[at%targets.size()]));
                shooter->setHealth(shooter->getMaxHealth());    // targets fire back, and a badly hurt unit fires once
                const FixPoint lost = FixPoint(kTough) - target->getHealth();
                if(lost <= 0) continue;
                pair.damage += lost.toDouble();
                ++pair.hits;
                target->setHealth(kTough);
            }
        }
        int wrong = 0;
        for(size_t row = 0; row < std::size(kFire); ++row)
            for(size_t t = 0; t < targets.size(); ++t) {
                const Pair& pair = pairs[row*targets.size() + t];
                const double ratio = pair.damage/kFire[row].rom[t];
                // Five per cent, and one volley more or less at the end of the minute: the slowest gun fires six.
                const double romHits = pair.hits/ratio;
                const bool ok = std::abs(pair.hits - romHits) <= 0.05*romHits + pair.volley;
                wrong += !ok;
                SDL_Log("RAZOR_FIRE: unit=%s target=%s hits=%d damage=%.0f rom=%d ratio=%.2f%s", resolveItemName(kFire[row].item).c_str(),
                        resolveItemName(targets[t]).c_str(), pair.hits, pair.damage, kFire[row].rom[t], ratio, ok ? "" : " WRONG");
            }
        for(size_t t = 0; t < targets.size(); ++t) game->objectData.data[targets[t]][HOUSE_HARKONNEN].hitpoints = own[t];
        require(wrong == 0, std::to_string(wrong) + " units do not hit as hard as in the hack");
        clear();
        step(200);
    }

    // Aircraft: how fast they fly, buildings-only targeting (automatic and forced), and building raid damage (ROM: a shot every 240 frames).
    {
        constexpr int kTough = 30000;
        struct Raid { int item, rom; double speed; };
        for(const Raid& raid : {Raid{Unit_Ornithopter, 2250, 0.0855}, Raid{Unit_EliteOrnithopter, 2250, 0.10905}}) {
            const int own = std::exchange(game->objectData.data[Structure_WindTrap][HOUSE_HARKONNEN].hitpoints, kTough);
            auto* target = game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_WindTrap, 40, 32, true, true);
            require(target != nullptr, "No aircraft raid building target");
            target->setHealth(kTough);
            auto* plane = game->getHouse(HOUSE_ATREIDES)->createUnit(raid.item, true);
            plane->deploy(Coord(28, 32));
            plane->doAttackObject(target, true);
            double way = 0, damage = 0, mean = 0;
            int hits = 0;
            for(int cycle = 0; cycle < 3750; ++cycle) {
                const double x = plane->realX.toDouble(), y = plane->realY.toDouble();
                step(1);
                way += std::hypot(plane->realX.toDouble() - x, plane->realY.toDouble() - y);
                mean += std::hypot(plane->realX.toDouble() - target->realX.toDouble(), plane->realY.toDouble() - target->realY.toDouble());
                const FixPoint lost = FixPoint(kTough) - target->getHealth();
                if(lost > 0) { ++hits; damage += lost.toDouble(); target->setHealth(kTough); }
            }
            const double speed = way/3600/TILESIZE;
            SDL_Log("RAZOR_RAID: unit=%s target=WindTrap hits=%d damage=%.0f rom=%d tiles per frame=%.4f expected=%.4f mean distance=%.1f",
                    resolveItemName(raid.item).c_str(), hits, damage, raid.rom, speed, raid.speed, mean/3750/TILESIZE);
            target->destroy();
            game->objectData.data[Structure_WindTrap][HOUSE_HARKONNEN].hitpoints = own;
            require(std::abs(damage/raid.rom - 1) <= 0.1 && std::abs(speed/raid.speed - 1) < 0.03,
                    resolveItemName(raid.item) + " does not raid buildings as in the hack");
            clear();
        }
        // Combat planes reject ground units on both automatic targeting and forced attacks (object and ground pos).
        for(const int item : {Unit_Ornithopter, Unit_EliteOrnithopter}) {
            auto* enemyTank = place(*game, HOUSE_HARKONNEN, Unit_Tank, Coord(32, 32));
            auto* enemyInf = place(*game, HOUSE_HARKONNEN, Unit_Soldier, Coord(33, 32));
            auto* friendlyTank = place(*game, HOUSE_ATREIDES, Unit_Tank, Coord(31, 32));
            auto* building = game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_WindTrap, 42, 32, true, true);
            require(building != nullptr, "No building for buildings-only check");
            building->setHealth(building->getMaxHealth());
            auto* plane = game->getHouse(HOUSE_ATREIDES)->createUnit(item, true);
            plane->deploy(Coord(28, 32));
            require(!plane->canAttack(enemyTank) && !plane->canAttack(enemyInf) && plane->canAttack(building),
                    resolveItemName(item) + " canAttack did not restrict to buildings");
            plane->doAttackObject(enemyTank, true);
            require(!plane->hasATarget(), resolveItemName(item) + " accepted forced attack on enemy tank");
            plane->doAttackObject(friendlyTank, true);
            require(!plane->hasATarget(), resolveItemName(item) + " accepted forced attack on friendly tank");
            plane->doAttackPos(enemyTank->getX(), enemyTank->getY(), true);
            require(!plane->attackPos.isValid() && !plane->hasATarget(),
                    resolveItemName(item) + " accepted forced attack-pos on ground unit tile");
            step(300);
            require(enemyTank->getHealth() == enemyTank->getMaxHealth()
                    && friendlyTank->getHealth() == friendlyTank->getMaxHealth(),
                    resolveItemName(item) + " damaged a ground unit");
            plane->doSetAttackMode(HUNT);
            require(plane->findTargetForTeam(-1) == building,
                    resolveItemName(item) + " automatic targeting did not skip closer ground units for building");
            plane->doAttackPos(building->getX(), building->getY(), true);
            require(plane->getTarget() == building, resolveItemName(item) + " failed forced attack-pos on a building");
            for(int c = 0; c < 400 && building->getHealth() == building->getMaxHealth(); ++c) step(1);
            require(building->getHealth() < building->getMaxHealth()
                    && enemyTank->getHealth() == enemyTank->getMaxHealth(),
                    resolveItemName(item) + " failed to damage targeted building cleanly");
            building->destroy();
            clear();
        }
        for(int y = 30; y <= 35; ++y) for(int x = 38; x <= 45; ++x)
            currentGameMap->getTile(x, y)->setDestroyedStructureTile(DestroyedStructure_None);
    }

    // Defence against an aircraft on its attack runs: a minute each from twelve starting points, summed. The paths decide
    // which rocket meets the plane, so single minutes differ widely (ROM: the mean of 48 starting points, in twelve minutes).
    {
        constexpr int kTough = 30000;
        static constexpr double starts[][2] = {{10.98, 3.39}, {12.36, 6.19}, {6.23, -0.48}, {13.55, 2.09}, {9.75, -3.55}, {8.24, 5.83},
                                               {12.13, -4.77}, {7.68, -3.98}, {13.86, 5.21}, {8.41, 1.44}, {11.64, -6.20}, {6.63, -4.92}};
        struct Flak { int defender, plane, hits, spread; };
        const int ownWall = std::exchange(game->objectData.data[Structure_Wall][HOUSE_HARKONNEN].hitpoints, kTough);
        for(const Flak& flak : {Flak{Unit_Trooper, Unit_Ornithopter, 22, 15}, Flak{Unit_EliteSiegeTank, Unit_Ornithopter, 3, 5},
                                Flak{Unit_RocketTrike, Unit_Ornithopter, 23, 15}, Flak{Unit_SonicTrike, Unit_Ornithopter, 119, 45},
                                Flak{Unit_SonicTrike, Unit_EliteOrnithopter, 113, 45}}) {
            auto& target = game->objectData.data[flak.defender][HOUSE_HARKONNEN];
            auto& raider = game->objectData.data[flak.plane][HOUSE_ATREIDES];
            const int ownTarget = std::exchange(target.hitpoints, kTough), ownRaider = std::exchange(raider.hitpoints, kTough);
            int hits = 0;
            double damage = 0;
            for(const auto& start : starts) {
                auto* defender = place(*game, HOUSE_HARKONNEN, flak.defender, Coord(42, 34));
                auto* decoy = game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_Wall, 42, 33, true, true);
                require(decoy != nullptr, "No flak decoy structure");
                decoy->setHealth(kTough);
                auto* plane = game->getHouse(HOUSE_ATREIDES)->createUnit(flak.plane, true);
                plane->deploy(Coord(int(42.5 - start[0]), int(34.5 + start[1])));
                plane->doAttackObject(decoy, true);
                defender->doSetAttackMode(GUARD);
                for(int cycle = 0; cycle < 3750; ++cycle) {
                    step(1);
                    defender->setHealth(kTough);
                    decoy->setHealth(kTough);
                    const FixPoint lost = FixPoint(kTough) - plane->getHealth();
                    if(lost > 0) { ++hits; damage += lost.toDouble(); plane->setHealth(kTough); }
                }
                decoy->destroy();
                currentGameMap->getTile(42, 33)->setDestroyedStructureTile(DestroyedStructure_None);
                clear();
            }
            SDL_Log("RAZOR_FLAK: unit=%s plane=%s hits=%d rom=%d damage=%.0f", resolveItemName(flak.defender).c_str(),
                    resolveItemName(flak.plane).c_str(), hits, flak.hits, damage);
            require(std::abs(hits - flak.hits) <= flak.spread, resolveItemName(flak.defender) + " does not hit aircraft as in the hack");
            target.hitpoints = ownTarget;
            raider.hitpoints = ownRaider;
        }
        game->objectData.data[Structure_Wall][HOUSE_HARKONNEN].hitpoints = ownWall;
    }

    // Both turrets: a minute of fire at a tank four tiles away and at one next to them (ROM: 174 and 232 frames a shot).
    {
        constexpr int kTough = 30000;
        const int own = std::exchange(game->objectData.data[Unit_Tank][HOUSE_HARKONNEN].hitpoints, kTough);
        for(int x = 4; x < 12; x += 2) game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_WindTrap, x, 50, true, true);
        struct Post { int item, tiles, rom; };
        for(const Post& post : {Post{Structure_GunTurret, 4, 2069}, Post{Structure_RocketTurret, 6, 2328}, Post{Structure_RocketTurret, 2, 2069}}) {
            auto* turret = game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, post.item, 20, 30, true, true);
            require(turret != nullptr, "No turret");
            auto* target = place(*game, HOUSE_HARKONNEN, Unit_Tank, Coord(20 + post.tiles, 30));
            target->doSetAttackMode(STOP);
            double damage = 0;
            for(int cycle = 0; cycle < 3750; ++cycle) {
                step(1);
                turret->setHealth(turret->getMaxHealth());
                const FixPoint lost = FixPoint(kTough) - target->getHealth();
                if(lost > 0) { damage += lost.toDouble(); target->setHealth(kTough); }
            }
            SDL_Log("RAZOR_POST: unit=%s tiles=%d damage=%.0f rom=%d", resolveItemName(post.item).c_str(), post.tiles, damage, post.rom);
            require(std::abs(damage/post.rom - 1) < 0.08, resolveItemName(post.item) + " does not fire as in the hack");
            turret->destroy();
            clear();
        }
        game->objectData.data[Unit_Tank][HOUSE_HARKONNEN].hitpoints = own;
    }

    // Gas turns a computer's unit nearly every time and a player's one time in three; some units are immune (ROM 0x1D664).
    {
        const auto chance = [&](HOUSETYPE house, int item) {
            auto* unit = dynamic_cast<UnitBase*>(game->getHouse(house)->createUnit(item, true));
            unit->deploy(Coord(30, 30));
            const double value = RazorMissionRules::gasCanConvert(*unit) ? RazorMissionRules::gasChance(*unit).toDouble() : 0;
            clear();
            return value;
        };
        require(std::abs(chance(HOUSE_HARKONNEN, Unit_Tank) - 85.0/256) < 0.001, "Gas turns a player's tank too often or too seldom");
        for(const int item : {Unit_Carryall, Unit_Deviator, Unit_ChemicalSiegeTank})
            require(chance(HOUSE_HARKONNEN, item) == 0, "Gas turns a " + resolveItemName(item));
    }

    // A squad is one unit of 300 hit points that has its tile for itself, and an MCV leaves one of Rocket Troopers.
    const auto count = [&](HOUSETYPE house, int item) { return game->getHouse(house)->getNumItems(item); };
    for(const auto& [order, item] : {std::pair{Unit_Infantry, Unit_Soldier}, std::pair{Unit_Troopers, Unit_Trooper}})
        require(game->menPerOrder(order) == 1 && game->objectData.data[item][HOUSE_ATREIDES].hitpoints == 300,
                resolveItemName(order) + " is not one unit of 300 hit points");
    place(*game, HOUSE_ATREIDES, Unit_Soldier, Coord(30, 30));
    auto* second = place(*game, HOUSE_ATREIDES, Unit_Soldier, Coord(33, 30));
    second->doMove2Pos(Coord(30, 30), true);
    step(1500);
    SDL_Log("RAZOR_SQUAD: second squad at %d,%d", second->getX(), second->getY());
    require(second->getLocation() != Coord(30, 30) && !currentGameMap->getTile(30, 30)->infantryNotFull(),
            "Two squads share one tile");
    clear();
    // An Atreides Palace sends four Rocket Troopers squads with ten times their hit points; gas does nothing to them.
    // They belong to the Fremen on its side, whatever the unit limit of those, and else to the Atreides.
    const auto callSquads = [&](HOUSETYPE caller) {
        for(int y = 20; y < 40; ++y) for(int x = 20; x < 40; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
        House* atreides = game->getHouse(HOUSE_ATREIDES);
        auto* palace = dynamic_cast<Palace*>(atreides->placeStructure(NONE_ID, Structure_Palace, 50, 50, true, true));
        require(palace != nullptr, "No Palace");
        for(int cycle = 0; cycle <= palace->getMaxSpecialWeaponTimer() && !palace->isSpecialWeaponReady() && count(caller, Unit_Trooper) == 0; ++cycle) step(1);
        palace->doSpecialWeapon();
        int squads = 0;
        for(UnitBase* unit : unitList) {
            if(unit->getItemID() != Unit_Trooper) continue;
            squads += unit->getOwner()->getHouseID() == caller;
            require(unit->getHealth() == 3000 && !RazorMissionRules::gasCanConvert(*unit), "A Palace squad is not as in the hack");
            unit->handleDamage(100, NONE_ID, nullptr);
            require(unit->getHealth() == 2900, "A Palace squad does not lose hit points");
        }
        SDL_Log("RAZOR_PALACE: owner=%d squads=%d ready=%d", int(caller), squads, palace->isSpecialWeaponReady());
        require(squads == 4 && !palace->isSpecialWeaponReady(), "The Palace does not send four squads");
        for(const auto& [owned, worms] : {std::pair{0, 3}, std::pair{2, 2}, std::pair{4, 1}}) {
            while(count(HOUSE_ATREIDES, Unit_TameSandworm) < owned) place(*game, HOUSE_ATREIDES, Unit_TameSandworm, Coord(22 + 3*count(HOUSE_ATREIDES, Unit_TameSandworm), 22));
            require(Palace::wormsPerPalace(atreides) == worms, "The Palace sends the wrong number of worms");
        }
        palace->destroy();
        clear();
    };
    callSquads(HOUSE_ATREIDES);
    for(const int item : {Unit_MCV, Unit_Tank, Unit_Quad, Unit_Harvester}) {
        place(*game, HOUSE_HARKONNEN, item, Coord(30, 30))->destroy();
        step(5);
        const int men = count(HOUSE_HARKONNEN, Unit_Soldier), rockets = count(HOUSE_HARKONNEN, Unit_Trooper);
        SDL_Log("RAZOR_CREW: unit=%s infantry=%d troopers=%d", resolveItemName(item).c_str(), men, rockets);
        require(men == 0 && rockets == (item == Unit_MCV ? 1 : 0), resolveItemName(item) + " leaves the wrong survivors");
        clear();
    }

    // Three times the range against aircraft: Rocket Troopers on guard open fire on an Ornithopter far out of a tank's reach, not on a tank.
    {
        auto* guard = place(*game, HOUSE_ATREIDES, Unit_Trooper, Coord(20, 30));
        auto* tank = place(*game, HOUSE_HARKONNEN, Unit_Tank, Coord(32, 30));
        guard->doSetAttackMode(GUARD);
        step(400);
        require(tank->getHealth() == tank->getMaxHealth(), "Rocket Troopers fire at a tank 12 tiles away");
        auto* aircraft = game->getHouse(HOUSE_HARKONNEN)->createUnit(Unit_Ornithopter, true);
        aircraft->deploy(Coord(32, 34));
        const Uint32 aircraftID = aircraft->getObjectID(), guardID = guard->getObjectID();
        int fired = -1;
        for(int cycle = 0; cycle < 400 && fired < 0; ++cycle) {
            step(1);
            const auto* plane = game->getObjectManager().getObject(aircraftID);
            if(plane == nullptr) break;
            for(const Bullet* bullet : bulletList)
                if(bullet->shooterID == guardID) fired = blockDistance(guard->getLocation(), plane->getLocation()).lround();
        }
        SDL_Log("RAZOR_AIR: opened fire at %d tiles", fired);
        require(fired > 7, "Rocket Troopers wait until an aircraft is as near as a tank");
        clear();
    }

    // A full Harvester brings 1000 credits; it takes on 5 every 25 frames. An item takes half a second per BuildTime.
    {
        for(int x = 28; x < 34; ++x) for(int y = 28; y < 34; ++y) {
            currentGameMap->getTile(x, y)->setType(Terrain_Spice);
            currentGameMap->getTile(x, y)->setSpice(5000);
        }
        auto* harvester = dynamic_cast<Harvester*>(place(*game, HOUSE_ATREIDES, Unit_Harvester, Coord(30, 30)));
        harvester->doSetAttackMode(HARVEST);
        step(200);
        const double before = harvester->getAmountOfSpice().toDouble();
        step(1000);
        const double rate = (harvester->getAmountOfSpice().toDouble() - before)/1000;
        SDL_Log("RAZOR_HARVEST: capacity=%d spice per cycle=%.3f build cycles of 10=%d", harvester->getSpiceCapacity(), rate, game->productionCycles(10));
        require(harvester->getSpiceCapacity() == 1000 && std::abs(rate - 0.192) < 0.02 && game->productionCycles(10) == 312,
                "Harvesting or production does not take the hack's time");
    }

    // The Frigate brakes towards the Starport and leaves a little slower than it came (ROM: 28 tiles in 405 frames).
    {
        auto* port = dynamic_cast<StarPort*>(game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_StarPort, 25, 30, true, true));
        require(port != nullptr, "No Starport");
        auto* frigate = dynamic_cast<Frigate*>(game->getHouse(HOUSE_ATREIDES)->createUnit(Unit_Frigate));
        frigate->deploy(Coord(27 + 28, 31));
        frigate->setTarget(port);
        frigate->setDestination(port->getClosestPoint(frigate->getLocation()));
        frigate->setAngle(LEFT);
        const Uint32 id = frigate->getObjectID();
        int landing = 0;
        while(landing < 1500 && !frigate->droppedOffCargo) { step(1); ++landing; }
        step(100);
        require(game->getObjectManager().getObject(id) != nullptr, "The Frigate is gone at once");
        const double x = frigate->realX.toDouble(), y = frigate->realY.toDouble();
        step(50);
        const double speed = std::hypot(frigate->realX.toDouble() - x, frigate->realY.toDouble() - y)/48/TILESIZE;
        SDL_Log("RAZOR_FRIGATE: landing frames=%.0f rom=405 leaving tiles per frame=%.4f rom=0.1240", landing*0.96, speed);
        require(std::abs(landing*0.96/405 - 1) < 0.08 && std::abs(speed/0.124 - 1) < 0.05, "The Frigate does not fly as in the hack");
        step(1000);
        port->destroy();
        clear();
    }

    // Guard rails: Mega Drive / Razor units stay still when idle (no fidgeting), factory footprints
    // match the ROM (3x2 Light, 2x2 Hi-Tech), build tree removes Slab1/duplicate Barracks/WOR,
    // slabs place under standing units, units don't auto-attack enemy walls, and construction
    // animation progresses forward 0 -> 1 -> completed without blinking back.
    {
        require(getStructureSize(Structure_LightFactory) == Coord(3, 2)
                && getStructureSize(Structure_HighTechFactory) == Coord(2, 2),
                "Razor factory footprints do not match the ROM (3x2 Light, 2x2 Hi-Tech)");
        require(!game->objectData.data[Structure_Slab1][HOUSE_ATREIDES].enabled
                && !game->objectData.data[Structure_WOR][HOUSE_ATREIDES].enabled
                && game->objectData.data[Structure_Barracks][HOUSE_ATREIDES].enabled
                && game->objectData.data[Structure_WOR][HOUSE_HARKONNEN].enabled
                && !game->objectData.data[Structure_Barracks][HOUSE_HARKONNEN].enabled,
                "Razor build tree must disable Slab1 and split WOR (H/S) vs Barracks (A/O/F)");

        auto* tank = dynamic_cast<TankBase*>(place(*game, HOUSE_ATREIDES, Unit_Tank, Coord(20, 20)));
        auto* trooper = place(*game, HOUSE_ATREIDES, Unit_Trooper, Coord(20, 24));
        require(tank != nullptr && trooper != nullptr, "Could not place idle test units");
        tank->setAngle(RIGHT);
        tank->setTurretAngle(RIGHT);
        tank->doSetAttackMode(AREAGUARD);
        trooper->setAngle(RIGHT);
        trooper->doSetAttackMode(AREAGUARD);
        for(int cycle = 0; cycle < 1500; ++cycle) {
            step(1);
            require(tank->getAngle() == RIGHT && tank->getTurretAngle() == RIGHT && trooper->getAngle() == RIGHT,
                    "Mega Drive / Razor unit fidgeted while idle");
        }

        // Slabs can be placed directly underneath standing units (within build range).
        for(int dy = -1; dy < 3; ++dy) for(int dx = -2; dx < 4; ++dx) {
            currentGameMap->getTile(20 + dx, 20 + dy)->setType(Terrain_Rock);
            currentGameMap->setMegaDriveMetatile(20 + dx, 20 + dy, 124, Terrain_Rock);
        }
        auto* anchor = game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_WindTrap, 18, 20, true, true);
        require(anchor != nullptr, "Could not place build-range anchor for slab test");
        require(!currentGameMap->okayToPlaceStructure(20, 20, 2, 2, false, game->getHouse(HOUSE_ATREIDES), false),
                "Normal building should still be blocked by a standing unit");
        require(currentGameMap->okayToPlaceStructure(20, 20, 2, 2, false, game->getHouse(HOUSE_ATREIDES), true),
                "Slab4 rejected placement under a standing unit");
        game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_Slab4, 20, 20, false, true);
        require(currentGameMap->getTile(20, 20)->isConcrete(), "Slab4 failed to lay concrete under standing unit");
        anchor->destroy();

        // Units do not auto-attack enemy walls.
        auto* wall = game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_Wall, 22, 20, true, true);
        require(wall != nullptr, "Could not place enemy wall");
        const FixPoint wallHP = wall->getHealth();
        step(250);
        require(wall->getHealth() == wallHP, "Unit auto-attacked an enemy wall");
        wall->destroy();

        // Construction animation plays forward cleanly (0 -> 1 -> firstAnimFrame, never flickering back to 0).
        auto* windtrap = game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_WindTrap, 26, 20, true, true);
        require(windtrap != nullptr, "Could not place construction animation test WindTrap");
        windtrap->setJustPlaced();
        bool saw0 = false, saw1 = false, sawCompleted = false;
        for(int cycle = 0; cycle < 160; ++cycle) {
            const int f = windtrap->getCurAnimFrame();
            if(f == 0) {
                require(!saw1 && !sawCompleted, "Construction animation flickered back to frame 0");
                saw0 = true;
            } else if(f == 1) {
                require(!sawCompleted, "Construction animation flickered back to frame 1");
                saw1 = true;
            } else if(f >= 2) {
                sawCompleted = true;
            }
            step(1);
        }
        require(saw0 && saw1 && sawCompleted, "Construction animation did not advance smoothly 0 -> 1 -> completed");
        windtrap->destroy();

        // Smoke_John: Refinery construction animation also plays forward cleanly even when Carryall
        // books the pad immediately (startAnimate() must not cancel justPlacedTimer).
        auto* refTest = dynamic_cast<Refinery*>(game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_Refinery, 26, 20, true, true));
        require(refTest != nullptr, "Could not place construction animation test Refinery");
        refTest->setJustPlaced();
        refTest->startAnimate();
        bool rSaw0 = false, rSaw1 = false, rSawDone = false;
        for(int cycle = 0; cycle < 160; ++cycle) {
            const int f = refTest->getCurAnimFrame();
            if(f == 0) {
                require(!rSaw1 && !rSawDone, "Refinery construction animation flickered back to frame 0");
                rSaw0 = true;
            } else if(f == 1) {
                require(!rSawDone, "Refinery construction animation flickered back to frame 1");
                rSaw1 = true;
            } else if(f >= 2) {
                rSawDone = true;
            }
            step(1);
        }
        require(rSaw0 && rSaw1 && rSawDone, "Refinery construction animation was cut short by startAnimate()");
        refTest->destroy();

        // #3 Hold vs Guard: HOLD never chases out-of-range enemies and shoots in-range ones without moving.
        {
            auto* holder = place(*game, HOUSE_ATREIDES, Unit_Tank, Coord(20, 26));
            auto* farEnemy = place(*game, HOUSE_HARKONNEN, Unit_Trike, Coord(27, 26));
            holder->doSetAttackMode(HOLD);
            step(150);
            require(holder->getLocation() == Coord(20, 26), "HOLD unit chased an out-of-range enemy");
            farEnemy->destroy();
            step(5);
            auto* nearEnemy = place(*game, HOUSE_HARKONNEN, Unit_Trike, Coord(23, 26));
            for(int cycle = 0; cycle < 300 && nearEnemy->getHealth() == nearEnemy->getMaxHealth(); ++cycle) step(1);
            require(holder->getLocation() == Coord(20, 26) && nearEnemy->getHealth() < nearEnemy->getMaxHealth(),
                    "HOLD unit failed to shoot in-range enemy while holding position");
            nearEnemy->destroy();
            holder->destroy();
            step(5);
        }

        // #5 Force-attack anything (C&C style): concrete slabs, friendly units, and enemy walls.
        {
            currentGameMap->getTile(22, 20)->setType(Terrain_Slab);
            auto* shooter = place(*game, HOUSE_ATREIDES, Unit_Tank, Coord(20, 20));
            shooter->doAttackPos(22, 20, true);
            for(int cycle = 0; cycle < 400 && currentGameMap->getTile(22, 20)->isConcrete(); ++cycle) step(1);
            require(!currentGameMap->getTile(22, 20)->isConcrete(), "Force-attacking a concrete slab did not destroy it");

            auto* ally = place(*game, HOUSE_ATREIDES, Unit_Trike, Coord(22, 22));
            shooter->doAttackObject(ally, true);
            for(int cycle = 0; cycle < 400 && ally->getHealth() == ally->getMaxHealth(); ++cycle) step(1);
            require(ally->getHealth() < ally->getMaxHealth(), "Force-attacking a friendly unit did not damage it");
            ally->destroy();

            auto* forceWall = game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_Wall, 21, 20, true, true);
            const auto shooterHP = shooter->getHealth();
            require(forceWall != nullptr, "Could not place force-attack wall");
            shooter->doAttackObject(forceWall, true);
            for(int cycle = 0; cycle < 400 && forceWall->getHealth() == forceWall->getMaxHealth(); ++cycle) step(1);
            require(forceWall->getHealth() < forceWall->getMaxHealth(), "Force-attacking an enemy wall did not damage it");
            require(shooter->getHealth() == shooterHP, "A point-blank hit on a wall damaged the shooter");
            forceWall->destroy();
            require(currentGameMap->getTile(21, 20)->getDestroyedStructureTile() == DestroyedStructure_Wall,
                    "A destroyed Razor wall left no wall debris");
            shooter->destroy();
            step(5);
        }

        // #7 Build menu order follows ObjectData.ini configItemOrder.
        {
            auto* cy = dynamic_cast<ConstructionYard*>(game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_ConstructionYard, 10, 10, true, true));
            require(cy != nullptr, "Could not place CY for build-order test");
            cy->updateBuildList();
            const auto& cfg = game->objectData.configItemOrder;
            int prevPos = -1;
            for(const auto& item : cy->getBuildList()) {
                auto it = std::find(cfg.begin(), cfg.end(), static_cast<int>(item.itemID));
                if(it != cfg.end()) {
                    const int pos = static_cast<int>(it - cfg.begin());
                    require(pos > prevPos, "Mega Drive build menu order did not match ObjectData.ini order");
                    prevPos = pos;
                }
            }
            cy->destroy();
        }

        // #10, #12, #14 & Razor Crashes_Planes: house-colored corpses/wrecks, turret fire flash, deviated tank turret recolor.
        {
            const int savedStyle = settings.video.graphicsStyle;
            settings.video.graphicsStyle = GRAPHICS_STYLE_MEGADRIVE;
            if(pGFXManager != nullptr) {
                require(pGFXManager->getZoomedObjPic(ObjPic_DeadInfantry, HOUSE_ATREIDES, 0)
                        != pGFXManager->getZoomedObjPic(ObjPic_DeadInfantry, HOUSE_HARKONNEN, 0),
                        "Mega Drive dead_infantry is not recolored per house");
                require(pGFXManager->getZoomedObjPic(ObjPic_DeadAirUnit, HOUSE_ATREIDES, 0)
                        != pGFXManager->getZoomedObjPic(ObjPic_DeadAirUnit, HOUSE_HARKONNEN, 0),
                        "Mega Drive dead_air_unit is not recolored per house");
                require(pGFXManager->getZoomedObjPic(ObjPic_DeadEliteAirUnit, HOUSE_ATREIDES, 0)
                        != pGFXManager->getZoomedObjPic(ObjPic_DeadEliteAirUnit, HOUSE_HARKONNEN, 0),
                        "Mega Drive dead_orka is not recolored per house");
            }
            // Elite Ornithopter (Orka) wreck emits DeadUnit_EliteOrnithopter.
            auto* orka = game->getHouse(HOUSE_ATREIDES)->createUnit(Unit_EliteOrnithopter, true);
            orka->deploy(Coord(15, 15));
            orka->destroy();
            bool sawOrkaWreck = false;
            for(const auto& du : currentGameMap->getTile(15, 15)->getDeadUnits()) {
                if(du.type == DeadUnit_EliteOrnithopter) sawOrkaWreck = true;
            }
            require(sawOrkaWreck, "Destroyed Orka did not leave DeadUnit_EliteOrnithopter wreck");

            // Deviated tank turret switches to deviator house's graphic.
            auto* devTank = dynamic_cast<TankBase*>(place(*game, HOUSE_ATREIDES, Unit_Tank, Coord(15, 18)));
            require(devTank != nullptr, "Could not place tank for deviation recolor test");
            SDL_Texture* origTurret = devTank->getTurretGraphic()[0];
            devTank->deviate(game->getHouse(HOUSE_HARKONNEN));
            require(devTank->getTurretGraphic()[0] != origTurret,
                    "Deviated tank turret graphic did not switch to new house palette");
            devTank->destroy();

            // GunTurret & RocketTurret trigger firing muzzle flash when shooting.
            for(int tid : {Structure_GunTurret, Structure_RocketTurret}) {
                auto* t = dynamic_cast<TurretBase*>(game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, tid, 15, 22, true, true));
                require(t != nullptr, "Could not place turret for firing flash test");
                auto* dummy = place(*game, HOUSE_HARKONNEN, Unit_MCV, Coord(19, 22));
                t->doAttackObject(dummy);
                for(int cycle = 0; cycle < 200 && t->getFireFlashStartMs() == 0; ++cycle) step(1);
                require(t->getFireFlashStartMs() > 0, resolveItemName(tid) + " did not trigger firing animation flash");
                t->destroy();
                dummy->destroy();
                step(5);
            }
            settings.video.graphicsStyle = savedStyle;
        }
        clear();
    }

    // Guard rail: playable Sandworm eats 3 enemy units and disappears after the 3rd (surviving meals 1 & 2).
    {
        for(int y = 20; y < 40; ++y) for(int x = 20; x < 40; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
        auto* worm = dynamic_cast<Sandworm*>(place(*game, HOUSE_ATREIDES, Unit_TameSandworm, Coord(28, 30)));
        require(worm != nullptr, "Could not place playable sandworm");
        const Uint32 wormID = worm->getObjectID();
        for(int meal = 1; meal <= 3; ++meal) {
            auto* prey = place(*game, HOUSE_HARKONNEN, Unit_Trike, Coord(30, 30));
            const Uint32 preyID = prey->getObjectID();
            auto* liveWorm = dynamic_cast<Sandworm*>(game->getObjectManager().getObject(wormID));
            require(liveWorm != nullptr, "Playable sandworm vanished prematurely before meal " + std::to_string(meal));
            liveWorm->doAttackObject(prey, true);
            for(int cycle = 0; cycle < 900 && game->getObjectManager().getObject(preyID) != nullptr; ++cycle) step(1);
            require(game->getObjectManager().getObject(preyID) == nullptr,
                    "Playable sandworm failed to eat meal " + std::to_string(meal));
            step(140);
            if(meal < 3) {
                require(game->getObjectManager().getObject(wormID) != nullptr,
                        "Playable sandworm died after meal " + std::to_string(meal) + " instead of surviving to 3 meals");
            } else {
                require(game->getObjectManager().getObject(wormID) == nullptr,
                        "Playable sandworm did not disappear after its 3rd meal");
            }
        }
        clear();
    }

    // Guard rail: human-owned friendly worms reveal fog of war, while AI-allied Fremen worms do not;
    // and in Mega Drive and High Res styles both wild and friendly worms render as the static Sega
    // sand mound (sprite 213) without Dune Legacy's shimmer trail.
    {
        for(int y = 20; y < 40; ++y) for(int x = 20; x < 40; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
        auto* humanWorm = dynamic_cast<Sandworm*>(place(*game, HOUSE_ATREIDES, Unit_TameSandworm, Coord(30, 30)));
        auto* wildWorm = dynamic_cast<Sandworm*>(place(*game, HOUSE_HARKONNEN, Unit_Sandworm, Coord(34, 30)));
        require(humanWorm != nullptr && wildWorm != nullptr && humanWorm->revealsMap() && !wildWorm->revealsMap(),
                "Human-owned friendly worm did not reveal map tiles or wild worm did");
        const int savedStyle = settings.video.graphicsStyle;
        for(const int style : {GRAPHICS_STYLE_MEGADRIVE, GRAPHICS_STYLE_HIGHRES}) {
            settings.video.graphicsStyle = style;
            require(humanWorm->usesSegaMoundDisplay() && wildWorm->usesSegaMoundDisplay(),
                    "Razor sandworms did not use the Sega mound display in Mega Drive / High Res style");
        }
        settings.video.graphicsStyle = GRAPHICS_STYLE_CLASSIC;
        require(!humanWorm->usesSegaMoundDisplay() && !wildWorm->usesSegaMoundDisplay(),
                "Razor sandworms tried to use the 10-row mound display in Classic style");
        settings.video.graphicsStyle = savedStyle;
        clear();
    }

    // The same Palace with Fremen on its side, who have nothing else on the map: the match goes on when their squads are gone.
    game.reset();
    game = field(nullptr, true);
    {
        // Verify AI-allied Fremen worm does not reveal map tiles for Atreides (matching Sega ROM 0x12d7e).
        for(int y = 20; y < 40; ++y) for(int x = 20; x < 40; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
        game->getHouse(HOUSE_FREMEN)->restoreObserverAI(true);
        auto* alliedWorm = dynamic_cast<Sandworm*>(place(*game, HOUSE_FREMEN, Unit_TameSandworm, Coord(30, 30)));
        require(alliedWorm != nullptr && !alliedWorm->revealsMap(),
                "AI-allied Fremen worm revealed map tiles");
        alliedWorm->destroy();
        step(5);
        game->getHouse(HOUSE_FREMEN)->restoreObserverAI(false);
    }
    callSquads(HOUSE_FREMEN);
    require(count(HOUSE_FREMEN, Unit_Trooper) == 0 && !game->finished, "The match ends with the Palace squads");

    // End-to-end evals on real Razor campaign maps:
    // #15 (2x2 slabs), #16/#17 (Russian [BRIEFING.ru] Name & sentence case), #19 (AI starting Harvesters per Refinery),
    // #20 (allied AI shared unit limits), #21 (Sega AI teams), #22 (AI MCV rebuild), #23 (scripted AI base building).
    game.reset();
    currentGame = nullptr;
    pLocalHouse = nullptr;
    pLocalPlayer = nullptr;
    resetHouseVisualHouseMapping();
    {
        auto startCampaign = [&](HOUSETYPE chosen, int mission, int overrideLimit = -1) {
            auto opts = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
            opts.maximumNumberOfUnitsOverride = overrideLimit;
            GameInitSettings init = GameInitSettings::razorMissionsCampaign(chosen, mission, false, opts, 0);
            init.randomSeed = 777 + mission;
            for(int h = 0; h < NUM_HOUSES; ++h) {
                if(!isHouseAvailable(static_cast<HOUSETYPE>(h))) continue;
                GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h), h == chosen ? 1 : 2);
                if(h == chosen) {
                    info.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
                } else {
                    info.addPlayerInfo({getHouseNameByNumber(static_cast<HOUSETYPE>(h)), "razorHard"});
                }
                init.addHouseInfo(info);
            }
            auto g = std::make_unique<Game>();
            currentGame = g.get();
            g->bReplay = true;
            g->initGame(init);
            g->bReplay = false;
            g->initializeGameLoop();
            return g;
        };

        // #16 & #17: Russian [BRIEFING.ru] Name and proper-noun sentence case on RAZOR_H01.INI.
        {
            INIFile h01(pFileManager->openCampaignFile("RAZOR_H01.INI").get());
            const std::string ruName = h01.getStringValue("BRIEFING.ru", "Name", "");
            const std::string ruText = h01.getStringValue("BRIEFING.ru", "Text", "");
            require(ruName == "Дом Харконненов, миссия 1", "RAZOR_H01 missing Russian Name=: " + ruName);
            require(ruText.find("Ментат Раднор") != std::string::npos, "RAZOR_H01 Russian text missing capitalized 'Ментат Раднор'");
        }

        // #19 (starting AI Harvesters per Refinery) & #23 (no unscripted campaign skirmish expansion) on RAZOR_H05.INI.
        {
            auto g = startCampaign(HOUSE_HARKONNEN, 5);
            const House* atreides = g->getHouse(HOUSE_ATREIDES);
            require(atreides != nullptr && atreides->getNumItems(Structure_Refinery) == 4,
                    "RAZOR_H05 expected 4 Atreides Refineries");
            require(atreides->getNumItems(Unit_Harvester) == 4,
                    "RAZOR_H05 Atreides AI did not start with 1 Harvester per Refinery (got "
                    + std::to_string(atreides->getNumItems(Unit_Harvester)) + ")");

            // Verify #23: with empty rebuildQueue in campaign mode, CY does not start unscripted skirmish expansion.
            const int startStructs = atreides->getNumStructures();
            for(int c = 0; c < 600; ++c) g->updateGameState();
            require(atreides->getNumStructures() <= startStructs,
                    "Campaign AI built unscripted skirmish structures beyond the mission file");

            // Verify #21: Sega AI teams — produced combat units form teams (3-5), launch into HUNT when full,
            // and retreat/regroup when < 3 survivors remain.
            RazorAIPlayer* ai = nullptr;
            for(const auto& p : atreides->getPlayerList()) {
                if(auto* r = dynamic_cast<RazorAIPlayer*>(p.get())) { ai = r; break; }
            }
            require(ai != nullptr, "RAZOR_H05 Atreides missing RazorAIPlayer");
            const_cast<House*>(atreides)->activateAI();
            std::vector<UnitBase*> waveTanks;
            for(int k = 0; k < 5; ++k) {
                auto* t = dynamic_cast<UnitBase*>(const_cast<House*>(atreides)->createUnit(Unit_Tank, false));
                require(t != nullptr, "Could not create Sega AI team test tank");
                t->deploy(Coord(4 + k * 2, 4));
                ai->onObjectWasBuilt(t);
                waveTanks.push_back(t);
            }
            require(ai->getCombatTeamCount() >= 1, "RazorAIPlayer did not assign built units to a combat team");
            for(int c = 0; c < 90; ++c) g->updateGameState();
            int hunting = 0;
            for(UnitBase* t : waveTanks) if(t->getAttackMode() == HUNT) ++hunting;
            require(hunting >= 3, "Full Sega AI team (3-5 units) did not launch into HUNT (hunting=" + std::to_string(hunting) + ")");
            // Reduce the attacking team to 2 survivors -> they must retreat/regroup out of HUNT!
            for(size_t k = 2; k < waveTanks.size(); ++k) waveTanks[k]->destroy();
            for(int c = 0; c < 90; ++c) g->updateGameState();
            int stillHunting = 0;
            for(size_t k = 0; k < 2; ++k) {
                if(waveTanks[k]->getAttackMode() == HUNT) ++stillHunting;
            }
            require(stillHunting == 0, "Depleted Sega AI team (< 3 survivors) did not retreat and regroup");
            g.reset();
            currentGame = nullptr;
        }

        // #20: Shared allied AI unit limits on RAZOR_H06.INI (Harkonnen player vs allied Atreides + Ordos AI).
        {
            auto g = startCampaign(HOUSE_HARKONNEN, 6, -1);
            House* atreides = g->getHouse(HOUSE_ATREIDES);
            House* ordos = g->getHouse(HOUSE_ORDOS);
            House* player = g->getHouse(HOUSE_HARKONNEN);
            require(atreides && ordos && player && atreides->isAI() && ordos->isAI()
                    && atreides->getTeamID() == ordos->getTeamID() && player->getTeamID() != ordos->getTeamID(),
                    "RAZOR_H06 allied AI setup mismatch");
            atreides->setMaxUnits(48);
            ordos->setMaxUnits(1);
            // Spawn 3 Ordos ground units: exceeds Ordos's individual MaxUnit=1, but fits inside shared 48+1=49!
            for(int k = 0; k < 3; ++k) {
                auto* u = ordos->createUnit(Unit_Tank, true);
                u->deploy(Coord(4 + k * 2, 4));
            }
            require(!ordos->isGroundUnitLimitReached(),
                    "Allied AI house hit its individual cap instead of sharing combined team cap");
            // Player cap stays independent of AI team pool.
            player->setMaxUnits(1);
            require(player->isGroundUnitLimitReached(), "Player unit limit was wrongly pooled with AI");
            g.reset();
            currentGame = nullptr;
        }

        // #22 & #23: Scripted AI base building & MCV deploy at exact planned cell on RAZOR_A04.INI.
        {
            auto g = startCampaign(HOUSE_ATREIDES, 4);
            House* fremen = g->getHouse(HOUSE_FREMEN);
            require(fremen != nullptr, "RAZOR_A04 missing Fremen house");
            RazorAIPlayer* fremenAI = nullptr;
            for(const auto& p : fremen->getPlayerList()) {
                if(auto* r = dynamic_cast<RazorAIPlayer*>(p.get())) { fremenAI = r; break; }
            }
            require(fremenAI != nullptr && fremenAI->getRebuildQueueSize() == 7,
                    "RAZOR_A04 Fremen AI did not load all 7 [PLANNED_STRUCTURES]");
            const Coord wantCY(145 % currentGameMap->getSizeX(), 145 / currentGameMap->getSizeX());
            bool cyDeployedAtScriptedSite = false;
            for(int c = 0; c < 1800 && !cyDeployedAtScriptedSite; ++c) {
                g->updateGameState();
                for(const StructureBase* s : structureList) {
                    if(s->getOwner() == fremen && s->getItemID() == Structure_ConstructionYard && s->getLocation() == wantCY) {
                        cyDeployedAtScriptedSite = true;
                        break;
                    }
                }
            }
            require(cyDeployedAtScriptedSite,
                    "RAZOR_A04 Fremen MCV did not deploy its Construction Yard at scripted cell 145");
            g.reset();
            currentGame = nullptr;
        }
    }

    SDL_Log("RAZOR_COMBAT: passed");

    game.reset();
    currentGame = nullptr;
    pLocalHouse = nullptr;
    pLocalPlayer = nullptr;
    resetHouseVisualHouseMapping();
}

/// In the Sega styles each tracked unit looks as in the 1993 game: the whole turret, in the middle of its hull, whatever
/// the mod (issue 178: the 1993 mod drew half a turret, and a Siege Tank without a Sega mod one beside its hull).
inline void tankArt(const std::string& out) {
    struct Look { int item; int hull; unsigned int top; };
    static constexpr Look looks[] = {{Unit_Tank, ObjPic_Tank_Base, ObjPic_Tank_Gun},
                                     {Unit_SiegeTank, ObjPic_Siegetank_Base, ObjPic_Siegetank_Gun},
                                     {Unit_Launcher, -1, ObjPic_Launcher_Gun}, {Unit_SonicTank, -1, ObjPic_Sonictank_Gun}};
    const int savedStyle = settings.video.graphicsStyle;
    std::vector<std::string> mods{"vanilla", "dunecity"};
    for(const auto& set : RazorMissionsCampaign::kSets)
        if(std::find(mods.begin(), mods.end(), set.mod) == mods.end()) mods.push_back(set.mod);
    std::string wrong;
    for(const auto& mod : mods) {
        require(RandomSkirmish::activateMod(mod), "Could not activate " + mod);
        for(const int style : {GRAPHICS_STYLE_MEGADRIVE, GRAPHICS_STYLE_SEGA_HIGHRES}) {
            settings.video.graphicsStyle = style;
            auto game = field();
            std::vector<std::pair<const Look*, TrackedUnit*>> units;
            for(int kind = 0; kind < 4; ++kind) for(int angle = 0; angle < NUM_ANGLES; ++angle)
                units.emplace_back(&looks[kind], dynamic_cast<TrackedUnit*>(
                    place(*game, HOUSE_ATREIDES, looks[kind].item, Coord(28 + angle, 28 + kind))));
            for(int cycle = 0; cycle < 30; ++cycle) game->updateGameState();
            for(size_t i = 0; i < units.size(); ++i) {
                units[i].second->setAngle(static_cast<int>(i) % NUM_ANGLES);
                if(auto* tank = dynamic_cast<TankBase*>(units[i].second)) tank->setTurretAngle(static_cast<int>(i) % NUM_ANGLES);
            }
            game->applyZoomStepView(ZoomSteps::stepForLevel(1));    // the sheets' own size
            screenborder->adjustScreenBorderToMapsize(64, 64);
            screenborder->setNewScreenCenter(Coord(32 * TILESIZE, 30 * TILESIZE));
            const std::string name = mod + (style == GRAPHICS_STYLE_MEGADRIVE ? "-sega" : "-sega-highres");
            game->drawScreen();
            auto shown = renderReadSurface(renderer);
            require(shown && SavePNG(shown.get(), (out + "/tanks-" + name + ".png").c_str()) == 0, name + " capture failed");

            const auto picture = [](const auto& draw) {
                SDL_SetRenderDrawColor(renderer, 255, 0, 255, 255);
                SDL_RenderClear(renderer);
                draw();
                return renderReadSurface(renderer);
            };
            for(size_t i = 0; i < units.size(); ++i) {
                const auto& [look, unit] = units[i];
                const int angle = static_cast<int>(i) % NUM_ANGLES;
                const int x = screenborder->world2screenX(unit->getRealX()), y = screenborder->world2screenY(unit->getRealY());
                // A frame is square in each of these sheets; further rows are the recoil.
                const auto part = [&](unsigned int id) {
                    SDL_Texture* sheet = pGFXManager->getZoomedObjPic(id, HOUSE_ATREIDES, currentZoomlevel);
                    int w = 0, h = 0;
                    SDL_QueryTexture(sheet, nullptr, nullptr, &w, &h);
                    const int rows = std::max(1, h / (w / NUM_ANGLES));
                    const SDL_Rect from = calcSpriteSourceRect(sheet, angle, NUM_ANGLES, 0, rows);
                    const SDL_Rect to = calcSpriteDrawingRect(sheet, x, y, NUM_ANGLES, rows, HAlign::Center, VAlign::Center);
                    SDL_RenderCopy(renderer, sheet, &from, &to);
                };
                const auto drawn = picture([&, u = unit] { u->blitToScreen(); });
                const auto right = picture([&, l = look] { if(l->hull >= 0) part(l->hull); part(l->top); });
                require(drawn && right, "Could not read the picture of a tank");
                int differ = 0, painted = 0;
                for(int row = 0; row < drawn->h; ++row) {
                    const auto* a = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(drawn->pixels) + row * drawn->pitch);
                    const auto* b = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(right->pixels) + row * right->pitch);
                    for(int column = 0; column < drawn->w; ++column) {
                        differ += a[column] != b[column];
                        painted += b[column] != b[0];
                    }
                }
                require(painted > 100 && screenborder->isTileInsideScreen(unit->getLocation()), name + " tanks are outside the view");
                if(differ) wrong += fmt::sprintf("\n%s %s facing %d: %d pixels", name, resolveItemName(look->item), angle, differ);
            }
            game.reset();
            currentGame = nullptr;
            pLocalHouse = nullptr;
            pLocalPlayer = nullptr;
            resetHouseVisualHouseMapping();
        }
    }
    settings.video.graphicsStyle = savedStyle;
    require(wrong.empty(), "Tanks are not drawn as in the 1993 game:" + wrong);
}

} // namespace RazorCombatProbe
