// Real-engine probe for the modern RTS controls (docs/rts-controls.md).
// Included only by tests/units/run-rts-controls-probe.py; never linked into the game.
//
// Real units on a real map, real commands through Command::executeCommand and real game
// cycles through Game::updateGameState, so "arrived", "never moved" and "produced" are
// measured, not assumed:
//   1. an attack-move column fights an enemy standing on its route, then arrives in Area Guard;
//   2. a holding launcher being shot never leaves its tile and still fires back;
//   3. a three-waypoint Shift queue is walked in order;
//   4. repeat production builds three units with nobody touching the factory, pauses at the
//      unit limit without being cancelled, and resumes when room frees up;
//   5. queue, HOLD and repeat flags survive a save and load;
//   6. a SAVEGAMEVERSION 9854 save (committed fixture) loads with empty queues and no repeat;
//   7. a rendered frame shows the queued waypoint lines and a hotkey tooltip (smoke screenshot);
//   8. the Attack button and the A key on a spice bloom fire at it from weapon range, for every
//      firing unit type alone and as one group (formation moves off and on): nobody drives onto it.
//   9. Guard (E), Area Guard (X) and Stop (S, Shift+S with WASD) key presses reach the
//      units; a rebound or unbound key stops answering; both unit panels' tooltips agree.
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Command.h>
#include <ScreenBorder.h>
#include <GameInterface.h>
#include <FileClasses/LoadSavePNG.h>
#include <GUI/ObjectInterfaces/MultiUnitInterface.h>
#include <GUI/ObjectInterfaces/UnitInterface.h>
#include <mod/ModManager.h>
#include <structures/BuilderBase.h>
#include <units/Devastator.h>
#include <units/UnitBase.h>
#include <units/UnitOrderQueue.h>
#include <FormationOrders.h>
#include <algorithm>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

void rtsRequire(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("RTS_CONTROLS_PROBE_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

std::unique_ptr<Game> rtsLoad(const std::string& path) {
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    game->initGame(GameInitSettings(path));
    game->initializeGameLoop();
    return game;
}

bool rtsHasColor(const std::vector<Uint32>& pixels, int width, const SDL_Rect& area, Uint8 r, Uint8 g, Uint8 b) {
    for(int y = area.y; y < area.y + area.h; ++y)
        for(int x = area.x; x < area.x + area.w; ++x) {
            const Uint32 p = pixels[y*width + x];
            if(((p >> 16) & 0xff) == r && ((p >> 8) & 0xff) == g && (p & 0xff) == b) return true;
        }
    return false;
}

} // namespace

int runRtsControlsProbe() {
    const std::string out = std::getenv("RTS_PROBE_OUT");
    const std::string smoke = std::getenv("RTS_PROBE_SMOKE") ? std::getenv("RTS_PROBE_SMOKE") : out;
    rtsRequire(ModManager::instance().setActiveMod("vanilla"), "Missing vanilla mod");
    settings.general.playerName = "Legacy";

    // ---- 6. The 9854 fixture loads with empty queues and no repeating items -----------------
    {
        auto legacy = rtsLoad(RTS_FIXTURE_PATH);
        rtsRequire(legacy->getLoadedSavegameVersion() == 9854, "The fixture is not a 9854 save");
        for(const UnitBase* unit : unitList)
            rtsRequire(unit->getOrderQueue().empty(), "A 9854 unit loaded with queued orders");
        auto* factory = dynamic_cast<BuilderBase*>(legacy->getObjectManager().getObject(5));
        rtsRequire(factory != nullptr && factory->repeatItems.empty() && factory->getProductionQueueSize() == 2,
                   "The 9854 factory lost its queue or gained repeat items");
        auto* launcher = dynamic_cast<UnitBase*>(legacy->getObjectManager().getObject(9));
        rtsRequire(launcher != nullptr && launcher->getAttackMode() == AREAGUARD, "The 9854 launcher changed mode");
        std::vector<Coord> before;
        for(Uint32 id : {6u, 7u, 8u}) {
            auto* mover = dynamic_cast<UnitBase*>(legacy->getObjectManager().getObject(id));
            rtsRequire(mover != nullptr, "A 9854 mover is missing");
            before.push_back(mover->getLocation());
        }
        for(int i = 0; i < 300; ++i) legacy->updateGameState();
        int moved = 0;
        for(size_t i = 0; i < 3; ++i) {
            auto* mover = dynamic_cast<UnitBase*>(legacy->getObjectManager().getObject(6 + i));
            if(mover != nullptr && mover->getLocation() != before[i]) ++moved;
        }
        rtsRequire(moved > 0, "The 9854 movers did not continue their saved moves");
        const std::string resaved = out + "/legacy-resaved.dls";
        rtsRequire(legacy->saveGame(resaved), "Could not re-save the 9854 fixture");
        legacy.reset(); currentGame = nullptr;
        auto again = rtsLoad(resaved);
        rtsRequire(again->getLoadedSavegameVersion() == SAVEGAMEVERSION, "The re-saved fixture is not current");
        again.reset(); currentGame = nullptr;
        SDL_Log("RTS_CONTROLS_LEGACY_PASS: 9854 save loaded, %d movers continued, re-saved as %d", moved, SAVEGAMEVERSION);
    }

    // ---- Fixture match --------------------------------------------------------------------
    settings.general.playerName = "Controls tester";
    std::ifstream map(PROBE_MAP_PATH);
    const std::string mapData((std::istreambuf_iterator<char>(map)), {});
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    GameInitSettings init("rts.ini", mapData, "RTS controls", true, settings.gameOptions);
    init.randomSeed = 71;
    GameInitSettings::HouseInfo humans(HOUSE_ATREIDES, 1);
    humans.addPlayerInfo({"Controls tester", "HumanPlayer"});
    init.addHouseInfo(humans);
    GameInitSettings::HouseInfo enemies(HOUSE_HARKONNEN, 2);
    enemies.addPlayerInfo({"Enemy", "HumanPlayer"});
    init.addHouseInfo(enemies);
    game->initGame(init);
    game->initializeGameLoop();
    House* owner = game->getHouse(HOUSE_ATREIDES);
    House* enemy = game->getHouse(HOUSE_HARKONNEN);
    const Player* tester = game->getPlayerByName("Controls tester");
    rtsRequire(owner && enemy && tester, "Fixture houses missing");
    const Uint8 pid = tester->getPlayerID();
    owner->maxUnits = 0;

    const int W = 32, H = 22;
    Coord O = Coord::Invalid();
    for(int y = 2; y + H < currentGameMap->getSizeY() - 2 && O.isInvalid(); ++y)
        for(int x = 2; x + W < currentGameMap->getSizeX() - 2 && O.isInvalid(); ++x) {
            bool clear = true;
            for(int dy = 0; dy < H && clear; ++dy) for(int dx = 0; dx < W && clear; ++dx)
                if(currentGameMap->getTile(x+dx, y+dy)->hasAnObject()) clear = false;
            if(clear) O = Coord(x, y);
        }
    rtsRequire(O.isValid(), "No free area for the controls fixture");
    for(int dy = 0; dy < H; ++dy) for(int dx = 0; dx < W; ++dx) {
        auto* tile = currentGameMap->getTile(O.x+dx, O.y+dy);
        tile->setType(Terrain_Sand);
        tile->setExplored(owner->getHouseID(), game->getGameCycleCount());
    }
    auto spawn = [&](House* house, int item, Coord at) {
        auto* unit = house->createUnit(item, true);
        rtsRequire(unit != nullptr, "Unit creation failed");
        unit->deploy(O + at);
        unit->setVisible(owner->getTeamID(), true);
        unit->setVisible(enemy->getTeamID(), true);
        return unit->getObjectID();
    };
    auto unitOf = [&](Uint32 id) { return dynamic_cast<UnitBase*>(game->getObjectManager().getObject(id)); };
    auto step = [&](int cycles) { for(int i = 0; i < cycles; ++i) game->updateGameState(); };
    auto retire = [&](Uint32 id) { if(auto* u = unitOf(id)) u->setHealth(0); step(2); };
    using UnitOrderPolicy::tileDistance;

    // ---- 1. Attack-move column ------------------------------------------------------------
    {
        const Coord goal = O + Coord(26, 6);
        std::vector<Uint32> column = {spawn(owner, Unit_Tank, Coord(1,5)), spawn(owner, Unit_Tank, Coord(1,6)),
                                      spawn(owner, Unit_Tank, Coord(1,7))};
        const Uint32 foe = spawn(enemy, Unit_Trike, Coord(13, 6));
        unitOf(foe)->doSetAttackMode(GUARD);
        for(Uint32 id : column) {
            unitOf(id)->doSetAttackMode(GUARD);
            Command(pid, CMD_UNIT_ATTACKMOVE, id, goal.x, goal.y, 0).executeCommand();
            rtsRequire(unitOf(id)->isAttackMoving(), "A column tank did not start an attack-move");
        }
        bool targeted = false, hitOnRoute = false, foeDeadOnRoute = false;
        int cycles = 0;
        for(; cycles < 6000; ++cycles) {
            step(1);
            bool walking = false;
            for(Uint32 id : column) {
                const UnitBase* tank = unitOf(id);
                rtsRequire(tank != nullptr, "A column tank died");
                walking = walking || !tank->getOrderQueue().empty();
                if(tank->getTarget() != nullptr && tank->getTarget()->getObjectID() == foe) targeted = true;
            }
            const ObjectBase* target = game->getObjectManager().getObject(foe);
            if(walking && (target == nullptr || target->getHealth() < target->getMaxHealth())) hitOnRoute = true;
            if(walking && target == nullptr) foeDeadOnRoute = true;
            if(!walking && target == nullptr) break;
        }
        SDL_Log("RTS_CONTROLS_DIAG: attack-move cycles=%d targeted=%d hit=%d killed=%d", cycles,
                int(targeted), int(hitOnRoute), int(foeDeadOnRoute));
        rtsRequire(targeted && hitOnRoute && foeDeadOnRoute, "The column did not fight the enemy on its route");
        for(Uint32 id : column) {
            const UnitBase* tank = unitOf(id);
            SDL_Log("RTS_CONTROLS_DIAG: column tank %u at (%d,%d) goal (%d,%d) mode=%d", id,
                    tank->getLocation().x, tank->getLocation().y, goal.x, goal.y, int(tank->getAttackMode()));
            rtsRequire(tank->getOrderQueue().empty() && tank->getAttackMode() == AREAGUARD
                       && tileDistance(tank->getLocation(), goal) <= UnitOrderPolicy::kArrivalRadiusTiles,
                       "A column tank did not arrive at the goal in Area Guard");
        }
        for(Uint32 id : column) retire(id);
        SDL_Log("RTS_CONTROLS_ATTACKMOVE_PASS: three tanks fought the trike on route and arrived in Area Guard after %d cycles", cycles);
    }

    // ---- 1b. Group position orders take formation slots (Game::issuePositionOrder) ---------
    {
        const Coord goal = O + Coord(22, 15);
        const Coord waypoint = O + Coord(26, 18);
        std::vector<Uint32> ids = {spawn(owner, Unit_Tank, Coord(2,14)), spawn(owner, Unit_Tank, Coord(2,15)),
                                   spawn(owner, Unit_Tank, Coord(2,16)), spawn(owner, Unit_Tank, Coord(3,15))};
        std::vector<UnitBase*> units;
        std::vector<const UnitBase*> members;
        for(Uint32 id : ids) { units.push_back(unitOf(id)); members.push_back(unitOf(id)); }
        const bool formationSetting = settings.general.formationMoves;
        auto fronts = [&](size_t queueSize) {
            std::vector<std::vector<Coord>> legs(queueSize);
            for(int i = 0; i < 30; ++i) {
                bool ready = true;
                for(Uint32 id : ids) ready = ready && unitOf(id)->getOrderQueue().size() == queueSize;
                if(ready) break;
                step(1);
            }
            for(Uint32 id : ids) {
                const UnitOrderQueue& queue = unitOf(id)->getOrderQueue();
                rtsRequire(queue.size() == queueSize, "A group order did not reach every unit's queue");
                size_t leg = 0;
                for(const UnitOrder& order : queue) legs[leg++].push_back(order.pos);
            }
            return legs;
        };
        auto distinct = [](std::vector<Coord> tiles) {
            std::sort(tiles.begin(), tiles.end(), [](const Coord& a, const Coord& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
            return std::adjacent_find(tiles.begin(), tiles.end()) == tiles.end();
        };

        settings.general.formationMoves = true;
        const FormationPlanner::Plan plan = FormationOrders::planGroup(members, goal,
            FormationPlanner::shapeFromId(settings.general.formationShape));
        rtsRequire(plan.formation, "Four tanks did not form a formation plan");
        rtsRequire(game->issuePositionOrder(Game::PositionOrder::AttackMove, units, goal, false) != nullptr,
                   "The group attack-move was not issued");
        rtsRequire(game->issuePositionOrder(Game::PositionOrder::Move, units, waypoint, true) != nullptr,
                   "The queued group waypoint was not issued");
        const auto legs = fronts(2);
        rtsRequire(distinct(legs[0]) && distinct(legs[1]), "Group orders sent two tanks to the same tile");
        for(size_t i = 0; i < ids.size(); ++i)
            rtsRequire(legs[0][i] == plan.slotFor(ids[i]), "An attack-move destination is not the unit's formation slot");
        rtsRequire(unitOf(ids[0])->getOrderQueue().front().type == UnitOrderType::AttackMove,
                   "The group attack-move is not at the front of the queue");

        settings.general.formationMoves = false;
        rtsRequire(game->issuePositionOrder(Game::PositionOrder::AttackMove, units, goal, false) != nullptr,
                   "The plain group attack-move was not issued");
        const auto plainLegs = fronts(1);
        for(const Coord& tile : plainLegs[0]) rtsRequire(tile == goal, "With formations off a unit did not get the clicked tile");
        settings.general.formationMoves = formationSetting;
        for(Uint32 id : ids) retire(id);
        SDL_Log("RTS_CONTROLS_FORMATION_ORDERS_PASS: group attack-move and queued waypoint use distinct formation slots; off keeps the clicked tile");
    }

    // ---- 2. Holding launcher under fire ---------------------------------------------------
    {
        const Uint32 launcherID = spawn(owner, Unit_Launcher, Coord(4, 12));
        Command(pid, CMD_UNIT_SETMODE, launcherID, HOLD).executeCommand();
        const Coord start = unitOf(launcherID)->getLocation();
        const Uint32 attacker = spawn(enemy, Unit_Tank, Coord(11, 12));
        unitOf(attacker)->doAttackObject(unitOf(launcherID), true);
        bool shot = false, fired = false;
        for(int i = 0; i < 900; ++i) {
            step(1);
            UnitBase* launcher = unitOf(launcherID);
            rtsRequire(launcher != nullptr, "The holding launcher died");
            rtsRequire(launcher->getLocation() == start && launcher->getAttackMode() == HOLD,
                       "The holding launcher moved or left HOLD");
            rtsRequire(launcher->getDestination().isInvalid() || launcher->getDestination() == start,
                       "The holding launcher was given somewhere to go");
            if(launcher->getHealth() < launcher->getMaxHealth()) {
                shot = true;
                launcher->setHealth(launcher->getMaxHealth());   // keep the measurement going
            }
            const ObjectBase* tank = game->getObjectManager().getObject(attacker);
            if(tank == nullptr || tank->getHealth() < tank->getMaxHealth()) fired = true;
            if(tank != nullptr) const_cast<ObjectBase*>(tank)->setHealth(tank->getMaxHealth());
        }
        rtsRequire(shot, "The holding launcher was never shot");
        rtsRequire(fired, "The holding launcher never fired back");
        retire(attacker); retire(launcherID);
        SDL_Log("RTS_CONTROLS_HOLD_PASS: the launcher stayed on its tile in HOLD for 900 cycles under fire and hit back");
    }

    // ---- 8. Attack cursor on a spice bloom --------------------------------------------------
    // 1.0.834-1.0.848 turned a ground click of the Attack cursor into an attack-move, so the
    // units drove onto the bloom instead of shooting it. Real input path: the panel's Attack
    // button or the A key, then a left click on the bloom tile.
    {
        rtsRequire(pLocalHouse == owner && pLocalPlayer == tester, "The tester is not the local player");
        const std::vector<int> kinds = {Unit_Tank, Unit_SiegeTank, Unit_Launcher, Unit_SonicTank, Unit_Devastator,
                                        Unit_Deviator, Unit_Soldier, Unit_Trooper, Unit_Trike, Unit_RaiderTrike,
                                        Unit_Quad, Unit_Ornithopter};
        const Coord bloomAt = O + Coord(19, 8);
        auto resetFixture = [&] {
            for(int dy = 0; dy < H; ++dy) for(int dx = 0; dx < W; ++dx) currentGameMap->getTile(O.x+dx, O.y+dy)->setType(Terrain_Sand);
        };
        enum class Route { Button, Key };
        auto attackClick = [&](const std::vector<Uint32>& selection, Route route) {
            game->unselectAll(game->selectedList);
            game->selectedList.clear();
            for(Uint32 id : selection) { game->selectedList.insert(id); unitOf(id)->setSelected(true); }
            game->selectionChanged();
            game->setCursorMode(Game::CursorMode_Normal);
            if(route == Route::Button) {
                game->pInterface->updateObjectInterface();
                ObjectInterface* panel = game->pInterface->pObjectContainer;
                if(auto* one = dynamic_cast<UnitInterface*>(panel)) one->attackButton.pOnClick();
                else if(auto* many = dynamic_cast<MultiUnitInterface*>(panel)) many->attackButton.pOnClick();
                else rtsRequire(false, "No unit panel with an Attack button");
            } else {
                SDL_KeyboardEvent key{};
                key.type = SDL_KEYDOWN;
                key.keysym.sym = SDLK_a;
                game->handleKeyInput(key);
            }
            rtsRequire(game->currentCursorMode == Game::CursorMode_Attack, "The Attack cursor did not open");
            rtsRequire(game->handleSelectedObjectsAttackClick(bloomAt.x, bloomAt.y), "The click on the bloom was not accepted");
            rtsRequire(game->currentCursorMode == Game::CursorMode_Normal, "The Attack cursor stayed open after the click");
            game->unselectAll(game->selectedList);
            game->selectedList.clear();
        };
        // A shot at a bloom ends the order (UnitBase::attack, as in Dune Legacy). Sonic waves never
        // set a bloom off (Map::damage), and Launcher and Deviator rockets scatter (Bullet.cpp), so
        // their one shot may miss the tile: those must fire from range; the rest set it off.
        auto setsOffBloom = [](int item) { return item != Unit_SonicTank && item != Unit_Launcher && item != Unit_Deviator; };
        // One Attack click on the bloom by 'ids' plus 'bystanders' (units that cannot fire).
        // Every firing unit takes the order as fire at the bloom's position (never an
        // attack-move), fires only from within weapon range, and no ground unit enters the
        // bloom tile; the bloom goes off when one of them can set it off; bystanders get no
        // order. Alone, the unit must also fire. In a group the case ends when the bloom goes
        // off: units still closing in then fire at the bare ground, as their order says, and
        // are not measured further.
        auto runCase = [&](const std::vector<Uint32>& ids, const std::vector<Uint32>& bystanders, Route route,
                           const std::string& label) {
            const bool alone = ids.size() == 1;
            std::vector<Coord> start;
            std::vector<int> items;
            for(Uint32 id : ids) { start.push_back(unitOf(id)->getLocation()); items.push_back(unitOf(id)->getItemID()); }
            std::vector<Uint32> selection = ids;
            selection.insert(selection.end(), bystanders.begin(), bystanders.end());
            attackClick(selection, route);
            const bool anyTrigger = std::any_of(items.begin(), items.end(), setsOffBloom);
            std::vector<Sint32> lastTimer(ids.size(), 0);
            std::vector<int> fired(ids.size(), 0);
            std::vector<bool> ordered(ids.size(), false);
            int cycles = 0, bloomGoneAt = -1;
            for(; cycles < 6000; ++cycles) {
                step(1);
                const bool bloomLeft = currentGameMap->getTile(bloomAt)->isSpiceBloom();
                if(!bloomLeft && bloomGoneAt < 0) bloomGoneAt = cycles;
                for(Uint32 id : selection)
                    rtsRequire(unitOf(id) == nullptr || !unitOf(id)->isAttackMoving(),
                               label + ": the Attack click on the bloom became an attack-move");
                // A Harvester may go harvesting by itself, but never on the bloom's account.
                for(Uint32 id : bystanders)
                    rtsRequire(!bloomLeft || (unitOf(id)->attackPos.isInvalid() && unitOf(id)->getDestination() != bloomAt),
                               label + ": a unit that cannot fire was sent to the bloom");
                bool allFired = true;
                for(size_t i = 0; i < ids.size(); ++i) {
                    const UnitBase* unit = unitOf(ids[i]);
                    rtsRequire(unit != nullptr, fmt::sprintf("%s: unit %d died at cycle %d", label, items[i], cycles));
                    if(unit->attackPos == bloomAt) ordered[i] = true;
                    const int range = unit->getWeaponRange();
                    const FixPoint distance = blockDistance(unit->getLocation(), bloomAt);
                    if(unit->isAGroundUnit()) {
                        rtsRequire(unit->getLocation() != bloomAt && !(unit->isMoving() && unit->nextSpot == bloomAt),
                                   fmt::sprintf("%s: unit %d drove onto the bloom", label, items[i]));
                    }
                    if(unit->primaryWeaponTimer > lastTimer[i]) {
                        rtsRequire(distance <= range, fmt::sprintf("%s: unit %d fired from %d tiles, beyond its range %d",
                                   label, items[i], distance.lround(), range));
                        ++fired[i];
                    }
                    lastTimer[i] = unit->primaryWeaponTimer;
                    allFired = allFired && fired[i] > 0;
                }
                if(alone ? allFired && (!anyTrigger || bloomGoneAt >= 0) : bloomGoneAt >= 0) break;
            }
            for(size_t i = 0; i < ids.size(); ++i) {
                const UnitBase* unit = unitOf(ids[i]);
                SDL_Log("RTS_CONTROLS_DIAG: %s item=%d start=(%d,%d) at=(%d,%d) bloom=(%d,%d) range=%d fired=%d cycles=%d bloomGone=%d",
                        label.c_str(), items[i], start[i].x, start[i].y, unit->getLocation().x, unit->getLocation().y,
                        bloomAt.x, bloomAt.y, unit->getWeaponRange(), fired[i], cycles, bloomGoneAt);
                rtsRequire(ordered[i], fmt::sprintf("%s: unit %d was not ordered to fire at the bloom", label, items[i]));
            }
            rtsRequire(!alone || fired[0] > 0, label + ": the unit never fired at the bloom");
            rtsRequire(!anyTrigger || bloomGoneAt >= 0, label + ": the bloom was never set off");
            rtsRequire(bloomGoneAt < 0 || std::any_of(fired.begin(), fired.end(), [](int n) { return n > 0; }),
                       label + ": the bloom went off without a shot");
            for(Uint32 id : selection) retire(id);
            // Let rockets in flight land before the next case lays a fresh bloom.
            for(int i = 0; i < 1000 && !bulletList.empty(); ++i) step(1);
            rtsRequire(bulletList.empty(), label + ": bullets still in flight after 1000 cycles");
            resetFixture();
        };
        auto routeName = [](Route route) { return route == Route::Button ? "button" : "A key"; };
        const bool formations = settings.general.formationMoves;
        int cases = 0;
        settings.general.formationMoves = false;
        for(int item : kinds) {
            for(Route route : {Route::Button, Route::Key}) {
                resetFixture();
                currentGameMap->getTile(bloomAt)->setType(Terrain_SpiceBloom);
                const Uint32 id = spawn(owner, item, Coord(4, 8));
                unitOf(id)->doSetAttackMode(GUARD);
                runCase({id}, {}, route, fmt::sprintf("single %d %s", item, routeName(route)));
                ++cases;
            }
        }
        // One group of every firing ground type (the Ornithopter would set the bloom off before
        // the rest move), with a Harvester and an MCV selected too, in rows either side of the
        // bloom's row (the sonic tank alone in it: its wave hits everything on the line).
        for(bool formation : {false, true}) {
            for(Route route : {Route::Button, Route::Key}) {
                settings.general.formationMoves = formation;
                resetFixture();
                currentGameMap->getTile(bloomAt)->setType(Terrain_SpiceBloom);
                std::vector<Uint32> group;
                int above = 0, below = 0;
                for(int item : kinds) {
                    if(item == Unit_Ornithopter) continue;
                    Coord at(4, 8);
                    if(item != Unit_SonicTank) at = (above <= below) ? Coord(3 + above % 3, 6 - above++ / 3 * 2)
                                                                     : Coord(3 + below % 3, 10 + below++ / 3 * 2);
                    group.push_back(spawn(owner, item, at));
                    unitOf(group.back())->doSetAttackMode(GUARD);
                }
                const std::vector<Uint32> bystanders = {spawn(owner, Unit_Harvester, Coord(1, 1)), spawn(owner, Unit_MCV, Coord(1, 20))};
                runCase(group, bystanders, route, fmt::sprintf("group formation=%d %s", int(formation), routeName(route)));
                ++cases;
            }
        }
        settings.general.formationMoves = formations;
        SDL_Log("RTS_CONTROLS_BLOOM_PASS: %d Attack-cursor clicks on a spice bloom (button and A key, %zu unit types alone, "
                "one ground group with formation moves off and on) fired from weapon range; nobody drove onto the bloom", cases, kinds.size());
    }

    // ---- 3. Three-waypoint Shift queue ----------------------------------------------------
    {
        const Uint32 id = spawn(owner, Unit_Tank, Coord(2, 17));
        const Coord w1 = O + Coord(10, 17), w2 = O + Coord(10, 20), w3 = O + Coord(17, 19);
        Command(pid, CMD_UNIT_MOVE2POS, id, w1.x, w1.y, 1).executeCommand();
        Command(pid, CMD_UNIT_QUEUEORDER, id, static_cast<Uint32>(UnitOrderType::Move), w2.x, w2.y).executeCommand();
        Command(pid, CMD_UNIT_QUEUEORDER, id, static_cast<Uint32>(UnitOrderType::Move), w3.x, w3.y).executeCommand();
        rtsRequire(unitOf(id)->getOrderQueue().size() == 3, "The Shift queue does not hold three waypoints");
        std::vector<int> visits;
        for(int i = 0; i < 5000 && !(visits.size() == 3 && unitOf(id)->getOrderQueue().empty()); ++i) {
            step(1);
            const Coord at = unitOf(id)->getLocation();
            const Coord points[] = {w1, w2, w3};
            for(int k = 0; k < 3; ++k)
                if(at == points[k] && (visits.empty() || visits.back() != k + 1)) visits.push_back(k + 1);
        }
        rtsRequire(visits == std::vector<int>({1, 2, 3}), "The waypoints were not reached in order");
        rtsRequire(unitOf(id)->getOrderQueue().empty() && unitOf(id)->getLocation() == w3,
                   "The queue did not finish at the last waypoint");
        retire(id);
        SDL_Log("RTS_CONTROLS_QUEUE_PASS: three Shift-queued waypoints reached in order 1,2,3");
    }

    // ---- 4. Repeat production -------------------------------------------------------------
    Uint32 factoryID = NONE_ID, repeated = ItemID_Invalid;
    {
        auto rules = game->gameInitSettings.getGameOptions();
        rules.instantBuild = true;
        game->gameInitSettings.setGameOptions(rules);
        owner->placeStructure(NONE_ID, Structure_WindTrap, O.x + 20, O.y + 14, true, true);
        owner->placeStructure(NONE_ID, Structure_Radar, O.x + 23, O.y + 14, true, true);
        auto* factory = dynamic_cast<BuilderBase*>(owner->placeStructure(NONE_ID, Structure_HeavyFactory, O.x + 26, O.y + 14, true, true));
        rtsRequire(factory != nullptr, "Heavy factory placement failed");
        factoryID = factory->getObjectID();
        factory->updateBuildList();
        for(const BuildItem& item : factory->getBuildList())
            if(repeated == ItemID_Invalid && factory->supportsRepeat(item.itemID)) repeated = item.itemID;
        rtsRequire(repeated != ItemID_Invalid, "The heavy factory offers nothing to repeat");
        owner->returnCredits(FixPoint(50000), FixPoint(50000));
        const int before = owner->getNumItems(repeated);
        Command(pid, CMD_BUILDER_SETREPEAT, factoryID, repeated, 1).executeCommand();
        int cycles = 0;
        for(; cycles < 6000 && owner->getNumItems(repeated) < before + 3; ++cycles) step(1);
        rtsRequire(owner->getNumItems(repeated) >= before + 3, "Repeat production did not build three units unattended");
        rtsRequire(factory->isRepeating(repeated) && factory->getProductionQueueSize() >= 1, "Repeat stopped by itself");

        owner->maxUnits = 1;   // the ground unit limit is now reached
        // A copy that was already paid for still rolls out (existing engine rule: the limit
        // stops production progress, not delivery); after that nothing more may appear.
        step(150);
        const int atLimit = owner->getNumItems(repeated);
        step(600);
        rtsRequire(owner->getNumItems(repeated) == atLimit, "Production ignored the unit limit");
        rtsRequire(factory->isRepeating(repeated) && factory->getProductionQueueSize() >= 1,
                   "The unit limit cancelled the repeated item instead of pausing it");
        owner->maxUnits = 0;
        int resume = 0;
        for(; resume < 3000 && owner->getNumItems(repeated) == atLimit; ++resume) step(1);
        rtsRequire(owner->getNumItems(repeated) > atLimit, "Repeat production did not resume after the limit freed up");
        rules.instantBuild = false;
        game->gameInitSettings.setGameOptions(rules);
        SDL_Log("RTS_CONTROLS_REPEAT_PASS: item %u built %d times unattended in %d cycles, paused at the unit limit, resumed after %d cycles",
                repeated, atLimit - before, cycles, resume);
    }

    // ---- 9. Guard, Area Guard and Stop keys, rebinding and the panel tooltips ----------------
    // Real key events through Game::handleKeyInput, the command stream and game cycles.
    {
        const Uint32 tank = spawn(owner, Unit_Tank, Coord(4, 18));
        const Uint32 quad = spawn(owner, Unit_Quad, Coord(6, 18));
        const auto savedHotkeys = settings.hotkeys;
        const bool savedWasd = settings.general.wasdCamera;
        settings.hotkeys = Hotkeys::Bindings::defaults();
        settings.general.wasdCamera = false;
        auto select = [&](const std::vector<Uint32>& ids) {
            game->unselectAll(game->selectedList);
            game->selectedList.clear();
            for(Uint32 id : ids) { game->selectedList.insert(id); unitOf(id)->setSelected(true); }
            game->selectionChanged();
            game->pInterface->updateObjectInterface();
        };
        auto press = [&](SDL_Keycode sym, Uint16 mod) {
            SDL_KeyboardEvent key{};
            key.type = SDL_KEYDOWN;
            key.keysym.sym = sym;
            key.keysym.mod = mod;
            game->handleKeyInput(key);
            step(4);
        };
        auto inMode = [&](ATTACKMODE mode) {
            return unitOf(tank)->getAttackMode() == mode && unitOf(quad)->getAttackMode() == mode;
        };
        auto startsWith = [](const std::string& text, const std::string& prefix) { return text.rfind(prefix, 0) == 0; };

        // Whether held W/A/S/D scroll the map: the rule Game::doInput applies to the key state.
        auto scrolls = [&](Uint16 mod) { return Hotkeys::wasdScrolls(settings.general.wasdCamera, mod); };

        // WASD camera off (the default): the classic keys, with Guard on E and Area Guard on X.
        select({tank, quad});
        rtsRequire(!scrolls(KMOD_NONE), "W/A/S/D would scroll the map although the WASD camera is off");
        press(SDLK_e, KMOD_NONE);
        rtsRequire(inMode(GUARD), "E did not put the selection in Guard");
        press(SDLK_x, KMOD_NONE);
        rtsRequire(inMode(AREAGUARD), "X did not put the selection in Area Guard");
        press(SDLK_s, KMOD_NONE);
        rtsRequire(inMode(STOP), "S did not stop the selection");
        press(SDLK_e, KMOD_LCTRL);
        rtsRequire(inMode(STOP), "Ctrl+E ran Guard");
        press(SDLK_a, KMOD_NONE);
        rtsRequire(game->currentCursorMode == Game::CursorMode_Attack, "A did not open the Attack cursor");
        game->setCursorMode(Game::CursorMode_Normal);
        press(SDLK_m, KMOD_NONE);
        rtsRequire(game->currentCursorMode == Game::CursorMode_Move, "M did not open the Move cursor");
        game->setCursorMode(Game::CursorMode_Normal);
        press(SDLK_q, KMOD_NONE);
        rtsRequire(game->currentCursorMode == Game::CursorMode_Patrol, "Q did not open the Patrol cursor");
        game->setCursorMode(Game::CursorMode_Normal);
        press(SDLK_h, KMOD_NONE);
        rtsRequire(inMode(HOLD), "H did not put the selection on Hold");
        press(SDLK_e, KMOD_NONE);

        // WASD camera on: W, A, S and D scroll and issue no order; their commands take Shift.
        settings.general.wasdCamera = true;
        rtsRequire(scrolls(KMOD_NONE) && !scrolls(KMOD_LSHIFT) && !scrolls(KMOD_LCTRL),
                   "With the WASD camera on, plain W/A/S/D do not scroll or a Shift/Ctrl chord does");
        press(SDLK_x, KMOD_NONE);
        rtsRequire(inMode(AREAGUARD), "With WASD, X did not run Area Guard");
        press(SDLK_e, KMOD_NONE);
        rtsRequire(inMode(GUARD), "With WASD, E did not run Guard");
        for(const SDL_Keycode cameraKey : {SDLK_w, SDLK_a, SDLK_s, SDLK_d}) {
            press(cameraKey, KMOD_NONE);
            rtsRequire(inMode(GUARD) && game->currentCursorMode == Game::CursorMode_Normal,
                       "With the WASD camera, a plain W, A, S or D issued a command");
        }
        press(SDLK_a, KMOD_LSHIFT);
        rtsRequire(game->currentCursorMode == Game::CursorMode_Attack, "With the WASD camera, Shift+A did not open the Attack cursor");
        game->setCursorMode(Game::CursorMode_Normal);
        press(SDLK_q, KMOD_NONE);
        rtsRequire(game->currentCursorMode == Game::CursorMode_Patrol, "With the WASD camera, plain Q did not open the Patrol cursor");
        game->setCursorMode(Game::CursorMode_Normal);
        press(SDLK_s, KMOD_LSHIFT);
        rtsRequire(inMode(STOP), "With the WASD camera, Shift+S did not stop the selection");
        select({tank});         // a single unit first, so the group panel below is built anew
        select({tank, quad});
        auto* many = dynamic_cast<MultiUnitInterface*>(game->pInterface->pObjectContainer);
        rtsRequire(many && startsWith(many->stopButton.getTooltipText(), "Stop (Shift+S)")
                   && startsWith(many->attackButton.getTooltipText(), "Attack Move (Shift+A)")
                   && startsWith(many->guardButton.getTooltipText(), "Guard (E)"),
                   "The group tooltips do not show Shift+S, Shift+A and plain E with the WASD camera");
        settings.general.wasdCamera = false;

        // Both panels name the keys the handler uses.
        select({tank});
        auto* one = dynamic_cast<UnitInterface*>(game->pInterface->pObjectContainer);
        rtsRequire(one && startsWith(one->guardButton.getTooltipText(), "Guard (E)")
                   && startsWith(one->areaGuardButton.getTooltipText(), "Area Guard (X)")
                   && startsWith(one->stopButton.getTooltipText(), "Stop (S)")
                   && startsWith(one->attackButton.getTooltipText(), "Attack Move (A)")
                   && startsWith(one->moveButton.getTooltipText(), "Move (M)"),
                   "The unit panel tooltips do not name Guard E, Area Guard X, Stop S, Attack Move A and Move M");
        select({tank, quad});
        many = dynamic_cast<MultiUnitInterface*>(game->pInterface->pObjectContainer);
        rtsRequire(many && startsWith(many->guardButton.getTooltipText(), "Guard (E)")
                   && startsWith(many->areaGuardButton.getTooltipText(), "Area Guard (X)")
                   && startsWith(many->stopButton.getTooltipText(), "Stop (S)"),
                   "The group panel tooltips do not name Guard E, Area Guard X and Stop S");

        // The other mode buttons and the panel commands have keys too, on the letters the
        // classic shortcuts leave free, and their tooltips name them.
        press(SDLK_b, KMOD_NONE);
        rtsRequire(inMode(AMBUSH), "B did not put the selection in Ambush");
        press(SDLK_n, KMOD_NONE);
        rtsRequire(inMode(HUNT), "N did not put the selection in Hunt");
        press(SDLK_k, KMOD_NONE);
        rtsRequire(inMode(RETREAT), "K did not put the selection in Retreat");
        if(!ModManager::instance().isTornieFamilyContentActive()) {
            press(SDLK_j, KMOD_NONE);
            rtsRequire(inMode(RETREAT), "J ran the Tornie-only Sabotage mode in the base game");
        }
        press(SDLK_l, KMOD_NONE);
        rtsRequire(game->currentCursorMode != Game::CursorMode_Heal, "L opened the Heal cursor for units that cannot heal");
        press(SDLK_y, KMOD_NONE);
        press(SDLK_DELETE, KMOD_NONE);
        rtsRequire(unitOf(tank) && unitOf(quad) && inMode(RETREAT), "Deploy or Self-destruct keys acted on a tank and a quad");
        const bool savedPaths = settings.general.showMovementPaths;
        press(SDLK_v, KMOD_NONE);
        rtsRequire(settings.general.showMovementPaths != savedPaths, "V did not toggle the movement paths");
        press(SDLK_v, KMOD_NONE);
        rtsRequire(settings.general.showMovementPaths == savedPaths, "A second V did not restore the movement paths");
        rtsRequire(startsWith(many->ambushButton.getTooltipText(), "Ambush (B)")
                   && startsWith(many->huntButton.getTooltipText(), "Hunt (N)")
                   && startsWith(many->retreatButton.getTooltipText(), "Retreat (K)")
                   && many->deployButton.getTooltipText().find("(Y)") != std::string::npos
                   && many->destructButton.getTooltipText().find("(Delete)") != std::string::npos
                   && many->movementPathsButton.getTooltipText().find("(V)") != std::string::npos,
                   "The group panel tooltips do not name the Ambush, Hunt, Retreat, Deploy, Self-destruct and Paths keys");
        select({tank});
        one = dynamic_cast<UnitInterface*>(game->pInterface->pObjectContainer);
        rtsRequire(one && startsWith(one->ambushButton.getTooltipText(), "Ambush (B)")
                   && startsWith(one->huntButton.getTooltipText(), "Hunt (N)")
                   && startsWith(one->retreatButton.getTooltipText(), "Retreat (K)"),
                   "The unit panel tooltips do not name the Ambush, Hunt and Retreat keys");
        select({tank, quad});
        press(SDLK_s, KMOD_NONE);
        rtsRequire(inMode(STOP), "S did not stop the selection after the mode keys");

        // Self-destruct: Delete starts the fuse of a selected Devastator, exactly once.
        {
            const Uint32 devastator = spawn(owner, Unit_Devastator, Coord(11, 18));
            select({devastator});
            auto* fused = dynamic_cast<Devastator*>(unitOf(devastator));
            rtsRequire(fused && fused->devastateTimer == 0, "The fixture Devastator already has a fuse");
            press(SDLK_DELETE, KMOD_LSHIFT);
            rtsRequire(fused->devastateTimer == 0, "Shift+Delete started the self-destruct");
            press(SDLK_DELETE, KMOD_NONE);
            rtsRequire(fused->devastateTimer > 0, "Delete did not start the Devastator's self-destruct");
            // Out of the way of the units above before it goes off.
            select({tank, quad});
            fused->devastateTimer = 0;
            retire(devastator);
            rtsRequire(unitOf(tank) && unitOf(quad), "The fixture Devastator took the tank or the quad with it");
        }

        // Rebound Guard answers only to its new key; an unbound Stop answers to nothing.
        rtsRequire(Hotkeys::assign(settings.hotkeys, Hotkeys::Action::Guard, Hotkeys::Binding{SDLK_i, 0}).outcome
                   == Hotkeys::AssignOutcome::Assigned, "Guard could not move to I");
        press(SDLK_e, KMOD_NONE);
        rtsRequire(inMode(STOP) && game->selectedList.size() == 2, "E still acted after Guard moved to I");
        press(SDLK_i, KMOD_NONE);
        rtsRequire(inMode(GUARD), "I did not run the rebound Guard");
        Hotkeys::assign(settings.hotkeys, Hotkeys::Action::Stop, Hotkeys::Binding{});
        press(SDLK_s, KMOD_NONE);
        rtsRequire(inMode(GUARD), "S still stopped units after Stop was unbound");
        select({tank});
        one = dynamic_cast<UnitInterface*>(game->pInterface->pObjectContainer);
        rtsRequire(one && startsWith(one->guardButton.getTooltipText(), "Guard (I)")
                   && startsWith(one->stopButton.getTooltipText(), "Stop (unbound)"),
                   "Tooltips do not follow the rebound and unbound keys");

        settings.hotkeys = savedHotkeys;
        settings.general.wasdCamera = savedWasd;
        game->unselectAll(game->selectedList);
        game->selectedList.clear();
        game->selectionChanged();
        retire(tank);
        retire(quad);
        SDL_Log("RTS_CONTROLS_HOTKEYS_PASS: classic A Attack, S Stop, M Move, Q Patrol, H Hold with E Guard and X Area Guard"
                " through the key handler; with the WASD camera W/A/S/D scroll, issue nothing and Shift+A/Shift+S command;"
                " B Ambush, N Hunt, K Retreat, V paths, Delete self-destruct; Sabotage and Heal inert without their content;"
                " rebound Guard ignores E; unbound Stop ignores S; unit and group tooltips agree");
    }

    // Empty-selection right drags through the real SDL/Game input path, headless.
    {
        SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
        const auto savedCenter = screenborder->getCurrentCenter();
        const bool savedOrders = settings.general.leftClickOrders;
        const bool savedInvert = settings.general.invertRightDragPan;
        const Uint32 tank = spawn(owner, Unit_Tank, Coord(4, 18));
        auto select = [&](Uint32 id) {
            game->unselectAll(game->selectedList); game->selectedList.clear();
            if(id != NONE_ID) {
                game->selectedList.insert(id);
                game->getObjectManager().getObject(id)->setSelected(true);
            }
            game->selectionChanged(); game->pInterface->updateObjectInterface();
        };
        auto send = [&](Uint32 type, Coord pointer) {
            SDL_Event event{}; event.type = type;
            if(type == SDL_MOUSEMOTION) {
                event.motion.x = pointer.x; event.motion.y = pointer.y;
                event.motion.state = SDL_BUTTON_RMASK;
            } else {
                event.button.button = SDL_BUTTON_RIGHT;
                event.button.x = pointer.x; event.button.y = pointer.y;
            }
            rtsRequire(SDL_PushEvent(&event) == 1, "Right-drag input rejected");
            game->doInput();
        };
        const auto& area = screenborder->getScreenRect();
        const Coord pointer(area.x + area.w/2, area.y + area.h/2);
        const Coord end = pointer + Coord(24, -18);
        auto centerMap = [&]() {
            screenborder->setNewScreenCenter(Coord(currentGameMap->getSizeX()*TILESIZE/2,
                                                    currentGameMap->getSizeY()*TILESIZE/2));
        };
        auto moveCommands = [&]() {
            int count = 0;
            for(const auto& [cycle, slot] : game->cmdManager.timeslot)
                for(const auto& command : slot) if(command.getCommandID() == CMD_UNIT_MOVE2POS) ++count;
            return count;
        };
        settings.general.leftClickOrders = false;
        // Prime the hover position: button events do not update drawnMouseX/Y;
        // otherwise the fixture's old (0,0) pointer can edge-scroll before motion.
        send(SDL_MOUSEMOTION, pointer);
        select(NONE_ID); centerMap();
        const auto center = screenborder->getCurrentCenter();
        const int before = moveCommands();
        send(SDL_MOUSEBUTTONDOWN, pointer);
        send(SDL_MOUSEMOTION, pointer + Coord(4, 4));
        rtsRequire(!screenborder->isMousePanning() && screenborder->getCurrentCenter() == center,
                   "Sub-threshold right click panned");
        send(SDL_MOUSEBUTTONUP, pointer + Coord(4, 4));
        rtsRequire(!screenborder->isRightDragArmed() && moveCommands() == before,
                   "Ordinary empty right click retained drag or issued an order");
        for(bool invert : {false, true}) {
            settings.general.invertRightDragPan = invert;
            centerMap();
            const Coord delta(screenborder->screen2worldX(end.x) - screenborder->screen2worldX(pointer.x),
                              screenborder->screen2worldY(end.y) - screenborder->screen2worldY(pointer.y));
            send(SDL_MOUSEBUTTONDOWN, pointer); send(SDL_MOUSEMOTION, end);
            rtsRequire(screenborder->isMousePanning() && screenborder->getCurrentCenter() ==
                       (invert ? center + delta : center - delta), "Right drag did not track expected zoom pixels/direction");
            send(SDL_MOUSEBUTTONUP, end);
            rtsRequire(!screenborder->isRightDragArmed() && moveCommands() == before, "Right drag issued a unit command or stuck");
        }
        // A unit's right-drag remains an immediate move order, not a camera grab.
        select(tank); centerMap();
        send(SDL_MOUSEBUTTONDOWN, pointer); send(SDL_MOUSEMOTION, end); send(SDL_MOUSEBUTTONUP, end);
        rtsRequire(screenborder->getCurrentCenter() == center && !screenborder->isRightDragArmed()
                   && moveCommands() == before + 1, "Selected-unit right order became a pan");
        select(factoryID); centerMap();
        send(SDL_MOUSEBUTTONDOWN, pointer); send(SDL_MOUSEMOTION, end); send(SDL_MOUSEBUTTONUP, end);
        rtsRequire(screenborder->getCurrentCenter() == center && !screenborder->isRightDragArmed(),
                   "Selected-building right drag panned");
        // Left-click-order cancellation must not arm a drag after clearing selection.
        settings.general.leftClickOrders = true; select(tank);
        send(SDL_MOUSEBUTTONDOWN, pointer); send(SDL_MOUSEMOTION, end); send(SDL_MOUSEBUTTONUP, end);
        rtsRequire(game->selectedList.empty() && screenborder->getCurrentCenter() == center,
                   "Selection-clearing right press armed pan");
        game->setCursorMode(Game::CursorMode_Placing);
        send(SDL_MOUSEBUTTONDOWN, pointer); send(SDL_MOUSEMOTION, end); send(SDL_MOUSEBUTTONUP, end);
        rtsRequire(game->currentCursorMode == Game::CursorMode_Normal && screenborder->getCurrentCenter() == center,
                   "Placement cancellation turned into pan");
        const Coord sidebar(area.x + area.w + 10, area.y + area.h - 30);
        send(SDL_MOUSEBUTTONDOWN, sidebar); send(SDL_MOUSEMOTION, end); send(SDL_MOUSEBUTTONUP, end);
        rtsRequire(!screenborder->isRightDragArmed() && screenborder->getCurrentCenter() == center,
                   "Sidebar press armed map pan");
        settings.general.leftClickOrders = savedOrders;
        settings.general.invertRightDragPan = savedInvert;
        select(NONE_ID); retire(tank);
        screenborder->setNewScreenCenter(savedCenter);
        SDL_Log("RTS_CONTROLS_RIGHTDRAG_PASS: threshold, grab/invert pixels, unit/building/placement/sidebar gating, selection cancel");
    }

    // ---- 5. Save round trip: queue, patrol, HOLD and repeat flags --------------------------
    const Uint32 queued = spawn(owner, Unit_Tank, Coord(2, 2));
    const Uint32 patroller = spawn(owner, Unit_Tank, Coord(2, 9));
    const Uint32 holder = spawn(owner, Unit_Launcher, Coord(6, 3));
    Command(pid, CMD_UNIT_MOVE2POS, queued, O.x + 12, O.y + 2, 1).executeCommand();
    Command(pid, CMD_UNIT_QUEUEORDER, queued, static_cast<Uint32>(UnitOrderType::Move), O.x + 14, O.y + 8).executeCommand();
    Command(pid, CMD_UNIT_ATTACKMOVE, queued, O.x + 22, O.y + 3, 1).executeCommand();
    Command(pid, CMD_UNIT_PATROL, patroller, O.x + 12, O.y + 11, 0).executeCommand();
    Command(pid, CMD_UNIT_PATROL, patroller, O.x + 18, O.y + 8, 1).executeCommand();
    Command(pid, CMD_UNIT_SETMODE, holder, HOLD).executeCommand();
    step(20);
    const UnitOrderQueue savedQueue = unitOf(queued)->getOrderQueue();
    const UnitOrderQueue savedPatrol = unitOf(patroller)->getOrderQueue();
    rtsRequire(savedQueue.size() == 3 && savedPatrol.size() == 3 && savedPatrol.hasPatrol(), "Round-trip fixture orders missing");
    const std::string path = out + "/rts-controls-roundtrip.dls";
    rtsRequire(game->saveGame(path), "Could not save the round-trip fixture");
    game.reset(); currentGame = nullptr;
    game = rtsLoad(path);
    rtsRequire(unitOf(queued) && unitOf(queued)->getOrderQueue() == savedQueue, "The order queue changed across save and load");
    rtsRequire(unitOf(patroller) && unitOf(patroller)->getOrderQueue() == savedPatrol, "The patrol route changed across save and load");
    rtsRequire(unitOf(holder) && unitOf(holder)->getAttackMode() == HOLD, "HOLD was lost across save and load");
    auto* factory = dynamic_cast<BuilderBase*>(game->getObjectManager().getObject(factoryID));
    rtsRequire(factory && factory->isRepeating(repeated), "The repeat flag was lost across save and load");
    step(60);
    SDL_Log("RTS_CONTROLS_SAVE_PASS: queue, patrol route, HOLD and repeat flag restored");

    // ---- 7. Smoke frame: waypoint lines and a hotkey tooltip -------------------------------
    {
        game->unselectAll(game->selectedList);
        game->selectedList = {queued, patroller};
        for(Uint32 id : game->selectedList) unitOf(id)->setSelected(true);
        game->selectionChanged();
        screenborder->setNewScreenCenter(Coord((O.x + 12) * TILESIZE, (O.y + 6) * TILESIZE));
        game->pInterface->updateObjectInterface();
        auto* panel = dynamic_cast<MultiUnitInterface*>(game->pInterface->pObjectContainer);
        rtsRequire(panel != nullptr, "No group panel for the smoke frame");
        rtsRequire(panel->attackButton.getTooltipText().rfind("Attack Move (A)", 0) == 0
                   && panel->patrolButton.getTooltipText().rfind("Patrol (Q)", 0) == 0
                   && panel->holdButton.getTooltipText().rfind("Hold (H)", 0) == 0,
                   "Unit command tooltips do not name their hotkeys");
        auto capture = [&](const std::string& name, bool tooltip) {
            panel->patrolButton.bHover = tooltip;
            panel->patrolButton.tooltipLastMouseMotion = SDL_GetTicks() - 2000;
            drawnMouseX = getRendererWidth() - 180;
            drawnMouseY = getRendererHeight() / 2;
            game->drawScreen();
            int w, h; SDL_GetRendererOutputSize(renderer, &w, &h);
            sdl2::surface_ptr image{SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888)};
            rtsRequire(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, image->pixels, image->pitch) == 0,
                       "Frame capture failed");
            // SavePNG writes the surface bytes as RGBA, so hand it that layout.
            sdl2::surface_ptr png{SDL_ConvertSurfaceFormat(image.get(), SDL_PIXELFORMAT_ABGR8888, 0)};
            rtsRequire(png != nullptr, "Frame conversion failed");
            SavePNG(png.get(), (out + "/" + name).c_str());
            SavePNG(png.get(), (smoke + "/" + name).c_str());
            SDL_RenderPresent(renderer);
            const auto* data = static_cast<const Uint32*>(image->pixels);
            return std::make_pair(std::vector<Uint32>(data, data + w*h), w);
        };
        const auto frame = capture("rts-controls-waypoints.png", false);
        const SDL_Rect field{0, game->topBarPos.h, game->sideBarPos.x, getRendererHeight() - game->topBarPos.h};
        rtsRequire(rtsHasColor(frame.first, frame.second, field, 90, 220, 90), "No green move waypoint line on screen");
        rtsRequire(rtsHasColor(frame.first, frame.second, field, 235, 70, 60), "No red attack-move waypoint line on screen");
        rtsRequire(rtsHasColor(frame.first, frame.second, field, 90, 150, 255), "No blue patrol waypoint line on screen");
        capture("rts-controls-tooltip.png", true);
        SDL_Log("RTS_CONTROLS_SMOKE_PASS: waypoint lines (move, attack-move, patrol) and Patrol (Q) tooltip captured in %s", smoke.c_str());
    }
    game.reset(); currentGame = nullptr;
    SDL_Log("RTS_CONTROLS_PROBE_PASS: attack-move, HOLD, Shift queue, repeat production, save round trip, 9854 load, smoke frame");
    return -1;
}
