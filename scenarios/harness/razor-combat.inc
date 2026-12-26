// The Mega Drive hack's movement times and weapons, measured on live units (Razor's own list of what was wrong, 26.12.2026).
#include <Bullet.h>
#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <mod/ModManager.h>
#include <units/GroundUnit.h>
#include <units/RazorMovement.h>
#include <units/TankBase.h>
#include <sand.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace RazorCombatProbe {

inline void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("RAZOR_COMBAT_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

/// A 64x64 rock field without any player who gives orders, or with an AI \a partner on the player's house.
inline std::unique_ptr<Game> field(const char* partner = nullptr) {
    std::string map = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTimeOut=0\nTechLevel=9\n[MAP]\nSizeX=64\nSizeY=64\n";
    for(int row = 0; row < 64; ++row) map += fmt::sprintf("%03d=", row) + std::string(64, '%') + "\n";
    map += "[Player1]\nCredits=5000\nQuota=0\n[Player2]\nCredits=5000\nQuota=0\n[UNITS]\n"
           "ID001=Player1,MCV,256,0,64,Area Guard\nID002=Player2,MCV,256,4095,64,Area Guard\n";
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

    // Every ground unit crosses rock, sand and dunes in the hack's own time.
    for(const TERRAINTYPE terrain : {Terrain_Sand, Terrain_Dunes, Terrain_Rock}) {
        // The whole field: units would drive around slow ground.
        for(int y = 0; y < 64; ++y) for(int x = 0; x < 64; ++x) currentGameMap->getTile(x, y)->setType(terrain);
        for(const auto& entry : RazorMovementRomData::kUnits) {
            if(entry.item == Unit_Infantry || entry.item == Unit_Troopers) continue;    // squads; they walk as single men
            auto* unit = place(*game, HOUSE_ATREIDES, entry.item, Coord(4, 11));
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
            require(times.size() >= 10, resolveItemName(entry.item) + " did not drive its lane");
            std::sort(times.begin(), times.end());
            const double frames = times[times.size()/2]*GAMESPEED_DEFAULT*60/1000.0;
            const int expected = RazorMovement::tileFrames(entry.item, terrain, false, false);
            SDL_Log("RAZOR_SPEED: terrain=%d unit=%s frames=%.2f rom=%d", terrain, resolveItemName(entry.item).c_str(), frames, expected);
            require(std::abs(frames - expected) < 1.0, resolveItemName(entry.item) + " does not move at the hack's speed: "
                    + std::to_string(frames) + " frames a tile instead of " + std::to_string(expected));
            clear();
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
    SDL_Log("RAZOR_COMBAT: passed");

    game.reset();
    currentGame = nullptr;
    pLocalHouse = nullptr;
    pLocalPlayer = nullptr;
    resetHouseVisualHouseMapping();
}

} // namespace RazorCombatProbe
