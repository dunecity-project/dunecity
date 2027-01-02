#include <algorithm>
#include <Bullet.h>
#include <structures/Palace.h>
#include <structures/Refinery.h>
#include <units/Saboteur.h>

// Razor's and Smoke_John's points of 1 January 2027.
namespace RazorRound4Probe {
using RazorCombatProbe::place;
using RazorCombatProbe::require;

/// Razor: selling a Refinery crashed once its harvester had driven out.
inline void checkRefinerySale() {
    auto game = RazorCombatProbe::field();
    auto* house = game->getHouse(HOUSE_ATREIDES);
    auto* refinery = dynamic_cast<Refinery*>(house->placeStructure(NONE_ID, Structure_Refinery, 20, 20, true, true));
    require(refinery != nullptr, "Could not place the Refinery to sell");
    for(int i = 0; i < 2000 && refinery->getContainedHarvester() != nullptr; ++i) game->updateGameState();
    auto* harvester = dynamic_cast<TrackedUnit*>(house->createUnit(Unit_Harvester, true));
    require(harvester && refinery->assignHarvester(harvester), "The Refinery did not take the harvester");
    require(refinery->getContainedHarvester() == harvester, "The Refinery does not hold its harvester");
    refinery->deployHarvester();
    require(refinery->getContainedHarvester() == nullptr, "A harvester that left is still inside its Refinery");
    const Uint32 id = refinery->getObjectID(), harvesterID = harvester->getObjectID();
    refinery->doSell();
    for(int i = 0; i < 50; ++i) game->updateGameState();
    require(game->getObjectManager().getObject(id) == nullptr && game->getObjectManager().getObject(harvesterID) != nullptr,
            "Selling the Refinery did not go cleanly");
}

inline void check() {
    checkRefinerySale();
    auto game = RazorCombatProbe::field();
    const auto step = [&](int cycles) { for(int i = 0; i < cycles; ++i) game->updateGameState(); };
    const auto remove = [](ObjectBase* object) { object->setVisible(VIS_ALL, false); object->destroy(); };
    auto* mine = game->getHouse(HOUSE_ATREIDES);
    auto* theirs = game->getHouse(HOUSE_HARKONNEN);
    auto& selection = game->getSelectedList();

    // One crater per tile: small, medium, large and no larger; dark on whole rock, light on sand, dunes and rock edges.
    {
        auto* gunner = place(*game, HOUSE_ATREIDES, Unit_Tank, {18, 18});
        auto* ground = currentGameMap->getTile(20, 18);
        Coord impact = Coord(20, 18)*TILESIZE + Coord(TILESIZE/2, TILESIZE/2);
        const auto shoot = [&](int shell) { (new Bullet(gunner->getObjectID(), &impact, &impact, shell, 20, false, nullptr))->destroy(); };
        for(const auto& [terrain, edge, dark] : {std::tuple{Terrain_Rock, false, true}, {Terrain_Rock, true, false},
                                                 {Terrain_Sand, false, false}, {Terrain_Dunes, false, false}}) {
            currentGameMap->setMegaDriveMetatile(20, 18, edge ? 16 : 124, Terrain_Rock);  // only rock reads it
            ground->setType(terrain);
            ground->damage.clear();
            int first = -1;
            for(const int expected : {0, 2, 4, 4}) {
                shoot(Bullet_ShellMedium);
                require(ground->damage.size() == 1, "A tile does not hold exactly one crater");
                const auto& crater = ground->damage.front();
                if(first < 0) first = crater.tile;
                require((first == 0 || first == 1) && crater.tile == first + expected, "A crater did not grow size by size");
                require(crater.damageType == (dark ? Tile::Terrain_RockDamage : Tile::Terrain_SandDamage), "A crater has the wrong shade");
            }
        }
        currentGameMap->setMegaDriveMetatile(20, 18, 124, Terrain_Rock);
        ground->setType(Terrain_Rock);
        ground->damage.clear();
        ground->setDestroyedStructureTile(DestroyedStructure_Wall);
        shoot(Bullet_Rocket);
        require(ground->damage.empty() && ground->getDestroyedStructureTile() == DestroyedStructure_None, "A shot did not clear a wall's rubble");
        remove(gunner);
    }

    // A box leaves harvesters and MCVs out when it holds combat units, and takes them when it holds nothing else.
    {
        auto* tank = place(*game, HOUSE_ATREIDES, Unit_Tank, {30, 10});
        auto* soldier = place(*game, HOUSE_ATREIDES, Unit_Soldier, {31, 10});
        auto* harvester = place(*game, HOUSE_ATREIDES, Unit_Harvester, {32, 10});
        auto* mcv = place(*game, HOUSE_ATREIDES, Unit_MCV, {33, 10});
        const auto box = [&](int x1, int x2, bool shift) { currentGameMap->selectObjects(mine, x1, 10, x2, 10, x1*TILESIZE, 10*TILESIZE, shift); };
        const auto chosen = [&](const ObjectBase* object) { return selection.count(object->getObjectID()) != 0 && object->isSelected(); };
        box(29, 34, false);
        require(chosen(tank) && chosen(soldier) && !chosen(harvester) && !chosen(mcv) && !harvester->isSelected() && selection.size() == 2,
                "A box round an army took its harvester or MCV");
        box(32, 33, false);
        require(chosen(harvester) && chosen(mcv), "A box round harvester and MCV did not take them");
        box(29, 34, true);
        require(chosen(tank) && chosen(harvester) && chosen(mcv), "A Shift box dropped what was selected before");
        box(40, 41, false);
        require(selection.empty(), "An empty box kept a selection");
        for(ObjectBase* unit : std::initializer_list<ObjectBase*>{tank, soldier, harvester, mcv}) remove(unit);
    }

    // The Death Hand lands where it is pointed.
    auto* palace = dynamic_cast<Palace*>(mine->placeStructure(NONE_ID, Structure_Palace, 4, 30, true, true));
    auto* launcher = dynamic_cast<Palace*>(theirs->placeStructure(NONE_ID, Structure_Palace, 56, 4, true, true));
    require(palace != nullptr && launcher != nullptr, "No Palace");
    for(const Coord aim : {Coord(40, 40), Coord(25, 50), Coord(50, 25)}) {
        launcher->specialWeaponTimer = 0;
        const auto before = bulletList.size();
        launcher->doLaunchDeathhand(aim.x, aim.y);
        require(bulletList.size() == before + 1 && bulletList.back()->destination/TILESIZE == aim, "The Death Hand strays from its target");
        Bullet* missile = bulletList.back();
        bulletList.remove(missile);
        delete missile;
    }
    remove(launcher);

    // A player's Saboteur waits at the Palace, or goes for the target the Palace was given; then the Sabotage order.
    {
        auto* silo = dynamic_cast<StructureBase*>(theirs->placeStructure(NONE_ID, Structure_Silo, 14, 30, true, true));
        auto* wall = dynamic_cast<StructureBase*>(theirs->placeStructure(NONE_ID, Structure_Wall, 20, 34, true, true));
        require(silo && wall && !wall->canBeCaptured(), "No sabotage targets");
        const auto newest = [&]() -> Saboteur* {
            Saboteur* found = nullptr;
            for(auto* unit : unitList) if(auto* saboteur = dynamic_cast<Saboteur*>(unit)) found = saboteur;
            return found;
        };
        const auto siloID = silo->getObjectID(), wallID = wall->getObjectID();
        require(palace->spawnSaboteur(), "No Saboteur");
        auto* saboteur = newest();
        const auto waitingID = saboteur->getObjectID();
        step(400);
        require(newest() == saboteur && saboteur->getObjectID() == waitingID && saboteur->getTarget() == nullptr && !saboteur->isMoving()
                && game->getObjectManager().getObject(siloID) != nullptr, "A player's Saboteur did not wait for orders");

        // The order works on a building that nobody can capture.
        selection.clear();
        selection.insert(waitingID);
        saboteur->setSelected(true);
        game->setCursorMode(Game::CursorMode_Capture);
        require(game->currentCursorMode == Game::CursorMode_Capture, "A Saboteur has no Sabotage order");
        require(game->handleSelectedObjectsCaptureClick(20, 34), "The Sabotage order refused a wall");
        for(int i = 0; i < 3000 && game->getObjectManager().getObject(wallID) != nullptr; ++i) step(1);
        require(game->getObjectManager().getObject(wallID) == nullptr && game->getObjectManager().getObject(waitingID) == nullptr,
                "The Sabotage order did not blow up its target");
        require(game->getObjectManager().getObject(siloID) != nullptr, "The Saboteur blew up something else");

        palace->setDestination(14, 30);
        require(palace->spawnSaboteur(), "No second Saboteur");
        require(newest()->getTarget() == silo, "A Saboteur did not take the Palace's target");
        for(int i = 0; i < 3000 && game->getObjectManager().getObject(siloID) != nullptr; ++i) step(1);
        require(game->getObjectManager().getObject(siloID) == nullptr, "The Palace's target still stands");

        palace->setDestination(12, 40);
        require(palace->spawnSaboteur(), "No third Saboteur");
        saboteur = newest();
        step(1500);
        require(blockDistance(saboteur->getLocation(), Coord(12, 40)) <= 1 && saboteur->getTarget() == nullptr, "A Saboteur did not walk to the rally point");
        remove(saboteur);
    }

    // A killed Saboteur's charge hurts both sides beside him, not at two tiles, and leaves a crater.
    {
        step(50);
        auto* friendly = place(*game, HOUSE_ATREIDES, Unit_SiegeTank, {50, 50});
        auto* far = place(*game, HOUSE_HARKONNEN, Unit_SiegeTank, {52, 50});
        auto* saboteur = place(*game, HOUSE_ATREIDES, Unit_Saboteur, {50, 50});
        currentGameMap->getTile(50, 50)->damage.clear();
        saboteur->destroy();
        require(friendly->getHealth() < friendly->getMaxHealth(), "A Saboteur's blast spares what stands on him");
        require(far->getHealth() == far->getMaxHealth(), "A Saboteur's blast reaches two tiles");
        require(currentGameMap->getTile(50, 50)->damage.size() == 1, "A Saboteur's blast left no crater");
        remove(far);
    }

    // Construction on the console: the scaffold for 90 video frames, then finished and scaffold by turns, five each.
    for(const int item : {Structure_WindTrap, Structure_Refinery, Structure_HeavyFactory, Structure_StarPort, Structure_Barracks,
                          Structure_ConstructionYard, Structure_Palace, Structure_GunTurret, Structure_RocketTurret, Structure_Silo}) {
        auto* building = dynamic_cast<StructureBase*>(mine->placeStructure(NONE_ID, item, 40, 30, true, true));
        require(building != nullptr, "Could not place " + resolveItemName(item));
        building->setJustPlaced();
        if(auto* refinery = dynamic_cast<Refinery*>(building)) refinery->startAnimate();
        std::string order;
        int scaffold = 0;
        for(int cycle = 0; cycle < 125*1000/(60*GAMESPEED_DEFAULT) + 2; ++cycle) {
            step(1);
            const char look = building->getCurAnimFrame() < 2 ? static_cast<char>('0' + building->getCurAnimFrame()) : 'F';
            if(order.empty() || order.back() != look) order += look;
            if(order.size() <= 2 && look != 'F') ++scaffold;
        }
        require(order == "01F1F1F1F", resolveItemName(item) + " is built in the wrong order: " + order);
        const int wanted = 90*1000/(60*GAMESPEED_DEFAULT);
        require(std::abs(scaffold - wanted) <= 2, resolveItemName(item) + "'s scaffold does not stand for a second and a half");
        remove(building);
    }
    SDL_Log("RAZOR_ROUND4_PASS");
}
}
