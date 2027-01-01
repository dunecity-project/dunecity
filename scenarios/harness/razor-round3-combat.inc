#include <units/InfantryBase.h>
#include <structures/RepairYard.h>

namespace RazorRound3CombatProbe {
inline void check() {
    using RazorCombatProbe::require;
    using RazorCombatProbe::place;
    auto game = RazorCombatProbe::field();
    const auto step = [&](int cycles) { for(int i = 0; i < cycles; ++i) game->updateGameState(); };
    require(game->usesRazorUnitRules(), "Round3 combat must run under Mega Drive rules");
    for(int y = 1; y < 63; ++y) for(int x = 1; x < 63; ++x)
        currentGameMap->getTile(x, y)->setType(Terrain_Sand);

    // C1/C2: a human worm waits even with nearby food and after taking damage;
    // its explicit meal completes one nine-frame animation, with no second meal.
    auto* worm = Sandworm::createPalaceWorm(game->getHouse(HOUSE_ATREIDES));    // a map's own worms are nobody's
    require(worm && !worm->getOwner()->isAI(), "No human worm");
    worm->deploy({12, 12});
    auto* prey = place(*game, HOUSE_HARKONNEN, Unit_Quad, {13, 12});
    place(*game, HOUSE_ATREIDES, Unit_Quad, {12, 13});
    worm->doSetAttackMode(GUARD);
    require(worm->findTargetForTeam(worm->getOwner()->getTeamID()) == nullptr,
            "Human worm acquired food without an order");
    worm->handleDamage(1, prey->getObjectID(), prey->getOwner());
    step(90);
    require(!worm->isEating() && worm->getKills() == 0, "Human worm retaliated autonomously");
    worm->doAttackObject(prey, true);
    for(int i = 0; i < 500 && !worm->isEating(); ++i) step(1);
    require(worm->isEating(), "Ordered worm did not begin its meal");
    step(100);
    require(!worm->isEating() && worm->getKills() == 1, "Worm repeated or failed its eating animation");
    step(100);
    require(!worm->isEating() && worm->getKills() == 1, "Worm started a second meal without an order");

    // C6: actual shell and rocket impacts remove one spice density step.
    auto* gunner = place(*game, HOUSE_ATREIDES, Unit_Tank, {18, 18});
    Coord impact(20*TILESIZE + TILESIZE/2, 18*TILESIZE + TILESIZE/2);
    auto* spice = currentGameMap->getTile(20, 18);
    for(int projectile : {Bullet_ShellMedium, Bullet_Rocket}) {
        spice->setSpice(RANDOMTHICKSPICEMIN * 6);
        (new Bullet(gunner->getObjectID(), &impact, &impact, projectile, 20, false, nullptr))->destroy();
        require(spice->isSpice() && !spice->isThickSpice(), "Impact did not thin thick spice");
        (new Bullet(gunner->getObjectID(), &impact, &impact, projectile, 20, false, nullptr))->destroy();
        require(!spice->isSpice(), "Impact did not remove thin spice");
    }

    // The shot that clears a tile thins the thick spice beside it, so sand never lies next to thick spice.
    for(int y = 15; y <= 21; ++y) for(int x = 17; x <= 23; ++x) currentGameMap->getTile(x, y)->setSpice(RANDOMTHICKSPICEMIN * 6);
    for(int shot = 0; shot < 2; ++shot)
        (new Bullet(gunner->getObjectID(), &impact, &impact, Bullet_ShellMedium, 20, false, nullptr))->destroy();
    for(const Coord& beside : {Coord(19, 18), Coord(21, 18), Coord(20, 17), Coord(20, 19)})
        require(currentGameMap->getTile(beside)->isSpice() && !currentGameMap->getTile(beside)->isThickSpice(),
                "Thick spice is left standing beside a hole a shot made");
    require(!spice->isSpice() && currentGameMap->getTile(22, 18)->isThickSpice() && currentGameMap->getTile(21, 17)->isThickSpice(),
            "A shot cleared more spice than it should");
    for(int y = 15; y <= 21; ++y) for(int x = 17; x <= 23; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);

    // A tank shell that misses leaves a crater, as a rocket does; a slab it hits leaves bare rock.
    {
        auto* ground = currentGameMap->getTile(20, 18);
        for(const TERRAINTYPE terrain : {Terrain_Sand, Terrain_Rock, Terrain_Slab}) {
            for(int y = 17; y <= 19; ++y) for(int x = 19; x <= 21; ++x) currentGameMap->getTile(x, y)->setType(terrain == Terrain_Sand ? terrain : Terrain_Rock);
            for(int projectile : {Bullet_ShellMedium, Bullet_ShellLarge, Bullet_ShellTurret, Bullet_Rocket}) {
                ground->setType(terrain);
                ground->damage.clear();
                (new Bullet(gunner->getObjectID(), &impact, &impact, projectile, 60, false, nullptr))->destroy();
                if(terrain == Terrain_Slab) {
                    require(ground->getType() == Terrain_Rock && ground->damage.empty()
                            && ground->getDestroyedStructureTile() == DestroyedStructure_None, "A lost slab left a crater");
                } else {
                    require(ground->damage.size() == 1, "A shell or rocket left no crater in open ground");
                }
            }
        }
        for(int y = 17; y <= 19; ++y) for(int x = 19; x <= 21; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
        ground->damage.clear();
    }

    // Spice shot away inside a thick field: the thick tiles two steps from the hole get an edge towards the thin ring
    // around it, whether the map's own metatiles or the edge tiles draw the field.
    for(const bool authored : {false, true}) {
        for(int y = 15; y <= 25; ++y) for(int x = 15; x <= 25; ++x) {
            currentGameMap->getTile(x, y)->setType(Terrain_ThickSpice);
            if(authored) currentGameMap->setMegaDriveMetatile(x, y, 1, Terrain_ThickSpice);
        }
        auto* hole = currentGameMap->getTile(20, 20);
        auto* ring = currentGameMap->getTile(21, 20);
        auto* outer = currentGameMap->getTile(22, 20);
        auto* far = currentGameMap->getTile(23, 20);
        const int whole = outer->getTerrainTile();
        hole->setType(Terrain_Sand);
        require(ring->getTerrainTile() < Tile::TerrainTile_ThickSpice, "Thick spice beside a hole is not drawn thin");
        require(outer->getTerrainTile() == whole - 8 && far->getTerrainTile() == whole, "Thick spice has no edge towards the thin ring around a hole");
        require(outer->getDrawnMegaDriveMetatile() < 0 && far->getDrawnMegaDriveMetatile() == (authored ? 1 : -1),
                "The map's own tiles hide the new edge of a spice field");
    }
    for(int y = 15; y <= 25; ++y) for(int x = 15; x <= 25; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
    currentGameMap->megaDriveMetatiles.clear();

    // C7: corpses are actual map records, one for each member of a squad. Razor's Soldier and Trooper are whole squads.
    for(int item : {Unit_Soldier, Unit_Trooper, Unit_GasInfantry}) {
        auto* infantry = place(*game, HOUSE_ATREIDES, item, {24, 24});
        auto* tile = currentGameMap->getTile(24, 24);
        const auto before = tile->getDeadUnits().size();
        infantry->destroy();
        require(tile->getDeadUnits().size() == before + 3,
                "Infantry corpse count differs from squad membership");
    }

    // A Saboteur's charge goes off however he dies, shot or run over, and leaves no body.
    for(const bool runOver : {false, true}) {
        auto* saboteur = place(*game, HOUSE_HARKONNEN, Unit_Saboteur, {26, 24});
        UnitBase* tank = runOver ? place(*game, HOUSE_ATREIDES, Unit_Tank, {26, 24}) : nullptr;
        const auto* tile = currentGameMap->getTile(26, 24);
        const auto bodies = tile->getDeadUnits().size();
        const auto blasts = game->getExplosionList().size();
        saboteur->destroy();
        require(game->getExplosionList().size() == blasts + 1, "A killed Saboteur did not blow up");
        require(tile->getDeadUnits().size() == bodies, "A Saboteur that blew up left a body");
        if(tank) { tank->setVisible(VIS_ALL, false); tank->destroy(); }
    }

    // C8: Fedaykin capture a fully healthy building and leave no standing unit.
    game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_WindTrap, 30, 30, true, true);
    auto* building = currentGameMap->getTile(30, 30)->getGroundObject();
    require(building, "Missing capture fixture");
    building->setHealth(building->getMaxHealth());
    require(building->getHealth() == building->getMaxHealth(), "Capture fixture is not full health");
    auto* fedaykin = place(*game, HOUSE_ATREIDES, Unit_GasInfantry, {29, 30});
    const auto fedaykinID = fedaykin->getObjectID();
    fedaykin->doMove2Object(building);
    for(int i = 0; i < 1500 && game->getObjectManager().getObject(fedaykinID); ++i) step(1);
    building = currentGameMap->getTile(30, 30)->getGroundObject();
    require(building && building->getOwner() == game->getHouse(HOUSE_ATREIDES), "Fedaykin failed full-health capture");
    require(!game->getObjectManager().getObject(fedaykinID), "Capturing Fedaykin remained standing");

    // Infantry sent into a building, by the Capture order or a click in the Sabotage stance, does not shoot at it.
    for(const bool stance : {false, true}) {
        auto* goal = dynamic_cast<StructureBase*>(game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_WindTrap, 30, 40, true, true));
        require(goal != nullptr, "Missing sabotage fixture");
        auto* soldier = dynamic_cast<InfantryBase*>(place(*game, HOUSE_ATREIDES, Unit_Soldier, {24, 40}));
        const auto soldierID = soldier->getObjectID();
        if(stance) {
            soldier->doSetAttackMode(SABOTAGE);
            soldier->doAttackObject(goal, true);
        } else {
            soldier->doCaptureStructure(goal);
        }
        bool fired = false;
        for(int i = 0; i < 2000 && game->getObjectManager().getObject(soldierID); ++i) {
            step(1);
            for(const Bullet* bullet : bulletList) fired |= bullet->shooterID == soldierID;
        }
        require(!game->getObjectManager().getObject(soldierID), "Infantry never entered the building it was sent into");
        require(!fired, "Infantry shot at the building it was to enter");
        if(auto* left = currentGameMap->getTile(30, 40)->getGroundObject()) left->destroy();
        step(50);
    }

    // C12/C13: all direct conversion paths honor ROM immunity; ordinary victims
    // retain Sega's 120 seconds, one-second movement cost and 50-second damage cost.
    for(int item : {Unit_Sandworm, Unit_TameSandworm, Unit_Deviator, Unit_ChemicalSiegeTank}) {
        UnitBase* immune = item == Unit_Sandworm ? Sandworm::createPalaceWorm(game->getHouse(HOUSE_ATREIDES))
                                                 : game->getHouse(HOUSE_ATREIDES)->createUnit(item);
        immune->deploy({36, 36});
        immune->doSetAttackMode(STOP);
        immune->deviate(game->getHouse(HOUSE_HARKONNEN));
        require(immune->getOwner() == game->getHouse(HOUSE_ATREIDES) && !RazorMissionRules::gasCanConvert(*immune),
                "ROM gas-immune unit converted");
        immune->setVisible(VIS_ALL, false);
        immune->destroy();
    }
    auto* victim = place(*game, HOUSE_ATREIDES, Unit_Tank, {38, 38});
    require(RazorMissionRules::gasChance(*victim)
            == FixPoint(game->megaDriveRules().gasOnHuman[HOUSE_ATREIDES])/256,
            "Human gas probability did not use the ROM table");
    victim->deviate(game->getHouse(HOUSE_HARKONNEN));
    require(victim->getDeviationTimeRemaining() == MILLI2CYCLES(120000), "Sega deviation duration is not 120 seconds");
    victim->doMove2Pos(39, 38, true);
    require(victim->getDeviationTimeRemaining() == MILLI2CYCLES(120000) - MILLI2CYCLES(1000), "Move did not wear deviation off by one second");
    victim->handleDamage(1, gunner->getObjectID(), gunner->getOwner());
    require(victim->getDeviationTimeRemaining() == MILLI2CYCLES(120000) - MILLI2CYCLES(1000) - MILLI2CYCLES(50000), "Damage did not wear deviation off by 50 seconds");
    step(10);
    require(victim->getDeviationTimeRemaining() == MILLI2CYCLES(120000) - MILLI2CYCLES(1000) - MILLI2CYCLES(50000) - 10, "Natural deviation wear-off is not real time");
    victim->quitDeviation();

    // C14: the human Repair command actually enters a yard and heals infantry.
    game->getHouse(HOUSE_ATREIDES)->placeStructure(NONE_ID, Structure_RepairYard, 45, 45, true, true);
    auto* patient = place(*game, HOUSE_ATREIDES, Unit_Soldier, {44, 45});
    const auto patientID = patient->getObjectID();
    patient->setHealth(patient->getMaxHealth()/3);
    const auto hurt = patient->getHealth();
    patient->doRepair();
    for(int i = 0; i < 2000; ++i) {
        step(1);
        auto* healed = dynamic_cast<UnitBase*>(game->getObjectManager().getObject(patientID));
        require(healed != nullptr, "Infantry repair destroyed its patient");
        if(healed->getHealth() > hurt) break;
    }
    require(patient->getHealth() > hurt, "Repair Yard did not heal an infantryman");

    // C4/C5: every ground unit class (vehicles, Pitbull, infantry, Saboteur, sandworms) wobbles on
    // dunes, large craters and rubble (destroyed structures and pre-placed ROM rubble metatile 33).
    {
        auto wobbled = [&](int item, auto setup) {
            for(int x = 10; x <= 14; ++x) {
                Tile* tile = currentGameMap->getTile(x, 50);
                tile->setType(Terrain_Sand);
                tile->setDestroyedStructureTile(DestroyedStructure_None);
                tile->clearTerrain();
                currentGameMap->setMegaDriveMetatile(x, 50, -1, Terrain_Sand);
            }
            setup();
            UnitBase* unit = place(*game, HOUSE_ATREIDES, item, {10, 50});
            unit->doMove2Pos(13, 50, true);
            bool sawWobble = false;
            for(int c = 0; c < 400; ++c) {
                step(1);
                if(unit->isMoving() && (unit->bumpyOffsetX != 0 || unit->bumpyOffsetY != 0)) sawWobble = true;
                if(unit->getLocation() == Coord(13, 50) && !unit->isMoving()) break;
            }
            unit->setVisible(VIS_ALL, false);
            unit->destroy();
            step(2);
            return sawWobble;
        };
        auto setDunes = [&]() {
            for(int x = 10; x <= 13; ++x) currentGameMap->getTile(x, 50)->setType(Terrain_Dunes);
        };
        auto setCrater = [&]() {
            for(int x = 10; x <= 13; ++x)
                currentGameMap->getTile(x, 50)->addDamage(Tile::Terrain_SandDamage, Tile::SandDamage3, Coord(x * TILESIZE + TILESIZE / 2, 50 * TILESIZE + TILESIZE / 2));
        };
        auto setRubble = [&]() {
            for(int x = 10; x <= 13; ++x) {
                Tile* tile = currentGameMap->getTile(x, 50);
                tile->setType(Terrain_Rock);
                tile->setDestroyedStructureTile(Destroyed1x1Structure);
            }
        };
        auto setRomRubble = [&]() {
            for(int x = 10; x <= 13; ++x) {
                currentGameMap->getTile(x, 50)->setType(Terrain_Rock);
                currentGameMap->setMegaDriveMetatile(x, 50, 33, Terrain_Rock);
            }
        };
        auto setRock = [&]() {
            for(int x = 10; x <= 13; ++x) currentGameMap->getTile(x, 50)->setType(Terrain_Rock);
        };
        for(int item : {Unit_Tank, Unit_RocketTrike, Unit_Soldier, Unit_Trooper, Unit_GasInfantry, Unit_Saboteur, Unit_TameSandworm, Unit_Sandworm}) {
            require(wobbled(item, setDunes), resolveItemName(item) + " did not wobble on dunes");
            require(wobbled(item, setCrater), resolveItemName(item) + " did not wobble on large craters");
            if(!isSandwormUnit(item)) {
                require(wobbled(item, setRubble), resolveItemName(item) + " did not wobble on rubble");
            }
        }
        require(wobbled(Unit_Tank, setRomRubble), "Tank did not wobble on ROM rubble metatile 33");
        require(wobbled(Unit_RocketTrike, setRock), "Pitbull did not wobble on rock");
        require(!wobbled(Unit_Tank, setRock), "Tank wrongly wobbled on plain rock");
    }

    // C3: defenses alone are not a surviving base under either objective path.
    const std::vector<UnitBase*> units(unitList.begin(), unitList.end());
    for(auto* unit : units) if(unit->getOwner() == game->getHouse(HOUSE_HARKONNEN)) {
        unit->setVisible(VIS_ALL, false);
        unit->destroy();
    }
    game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_GunTurret, 52, 52, true, true);
    game->getHouse(HOUSE_HARKONNEN)->placeStructure(NONE_ID, Structure_RocketTurret, 54, 52, true, true);
    require(!game->getHouse(HOUSE_HARKONNEN)->isAlive(), "Turrets counted as surviving buildings");
    SDL_Log("RAZOR_ROUND3_COMBAT_PASS");
}
}
