// Native mission provenance/knowledge assertions; included only by the campaign probe.
#include <Bullet.h>
#include <Explosion.h>
#include <players/QuantBotMissionAuthority.h>
#include <units/TankBase.h>
#include <units/Trooper.h>
#include <structures/Palace.h>
#include <units/SandWorm.h>
#include <ctime>
#include <CommandManager.h>
#include <CommandValidation.h>
#include <FormationOrders.h>
#include <Network/CommandList.h>
#include <units/Carryall.h>
#include <algorithm>
#include <array>
#include <tuple>

namespace MissionKnowledgeProbe {
using FogHonestProbe::World;
using FogHonestProbe::Fixture;
using FogHonestProbe::spawn;
using FogHonestProbe::require;
using Authority = QuantBotMissionAuthority;
using Mission = Authority::Mission;
using Contact = QuantBotKnowledge::Contact;
using TeamKnowledgeProbe::advance;
using TeamKnowledgeProbe::tileSeen;
using TeamKnowledgeProbe::place;
using TeamKnowledgeProbe::botFor;
using TeamKnowledgeProbe::contact;
using TeamKnowledgeProbe::frozen;
using TeamKnowledgeProbe::ledgerBytes;

template<class Predicate>
void until(Game& game, int milliseconds, Predicate done, const char* reason) {
    const Uint32 end = game.getGameCycleCount() + MILLI2CYCLES(milliseconds);
    while (!done() && game.getGameCycleCount() < end) game.updateGameState();
    require(done(), reason);
}


HumanPlayer& humanFor(House& owner) {
    for (const auto& player : owner.getPlayerList())
        if (auto* human = dynamic_cast<HumanPlayer*>(player.get())) return *human;
    throw std::runtime_error("Mission fixture needs its registered human controller");
}

GameInitSettings specializedInit(const char* mod, HOUSETYPE own, bool humanFirst, bool worm = false, bool botPartner = true) {
    require(!currentGame && ModManager::instance().setActiveMod(mod), "Specialized native mission fixture could not activate its content");
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar = true; options.startWithExploredMap = false;
    options.immortalHumanPlayer = true; options.researchLab = false; options.instantBuild = false;
    options.trooperAntiAir = true; options.trooperOrnithopterReach = true;
    options.fremenPalaceWorm = worm;
    auto map = TechProductionProbe::mapText(own);
    if (worm) {
        const std::string sand(40, '-');
        for (int y = 16; y < 46; ++y) {
            char row[16]; std::snprintf(row, sizeof(row), "%03d=", y);
            const auto start = map.find(row);
            require(start != std::string::npos, "Palace-worm fixture lost its authored terrain row");
            map.replace(start + 4 + 24, sand.size(), sand);
        }
    }
    GameInitSettings init("specialized-mission-knowledge.ini", map, true, options);
    init.randomSeed = 42; init.setMultiplePlayersPerHouse(true); init.setHouseID(own);
    GameInitSettings::HouseInfo enemySeat(own == HOUSE_HARKONNEN ? HOUSE_ATREIDES : HOUSE_HARKONNEN, 2), ownSeat(own, 1);
    enemySeat.addPlayerInfo({"Passive mission opponent", HUMANPLAYERCLASS});
    if (humanFirst) ownSeat.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
    ownSeat.addPlayerInfo({"Mission partner", botPartner ? "qBotHard" : HUMANPLAYERCLASS});
    if (!humanFirst) ownSeat.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
    init.addHouseInfo(enemySeat); init.addHouseInfo(ownSeat);
    return init;
}

struct NativeWorld : Fixture {
    House *own, *enemy;
    QuantBot* bot = nullptr;
    NativeWorld(const GameInitSettings& init, HOUSETYPE owner, bool pauseController = true) : Fixture(init) {
        own = game->getHouse(owner);
        enemy = game->getHouse(owner == HOUSE_HARKONNEN ? HOUSE_ATREIDES : HOUSE_HARKONNEN);
        require(own && enemy, "Native mission fixture lost its real roster");
        for (const auto& player : own->getPlayerList())
            if (auto* controller = dynamic_cast<QuantBot*>(player.get())) bot = controller;
        if (bot && pauseController) TeamKnowledgeProbe::configure(*bot, true);
    }
};

bool observes(const ObjectBase& object, int team) {
    return QuantBotKnowledge::currentlyObserves(object, *currentGameMap, team);
}

std::string authorityBytes(Game& game) {
    OMemoryStream out; out.open();
    game.getQuantBotMissionAuthority().save(out);
    return {out.getData(), out.getDataLength()};
}

void writeMission(OutputStream& out, const Mission* mission) {
    out.writeBool(mission != nullptr);
    if (!mission) return;
    out.writeSint32(mission->issuer); out.writeSint32(mission->owner);
    out.writeUint32(mission->target);
    out.writeSint32(mission->goal.x); out.writeSint32(mission->goal.y);
    out.writeSint32(mission->lastSeen.x); out.writeSint32(mission->lastSeen.y);
    out.writeUint32(mission->observed); out.writeUint32(mission->goalSince);
    out.writeUint32(mission->reconStep); out.writeBool(mission->exploring);
}

// Raw IDs are intentional: resolving ObjectPointer can itself discard a dead target ID.
std::string orderBytes(const UnitBase& actor) {
    OMemoryStream out; out.open();
    out.writeSint32(actor.getDestination().x); out.writeSint32(actor.getDestination().y);
    out.writeSint32(actor.getGuardPoint().x); out.writeSint32(actor.getGuardPoint().y);
    out.writeSint32(actor.attackPos.x); out.writeSint32(actor.attackPos.y);
    out.writeSint32(actor.huntTowardGoal.x); out.writeSint32(actor.huntTowardGoal.y);
    out.writeUint32(actor.target.getObjectID()); out.writeSint32(actor.getAttackMode());
    out.writeBool(actor.wasForced());
    actor.getOrderQueue().save(out);
    return {out.getData(), out.getDataLength()};
}

std::string legalState(Game& game, const UnitBase& actor) {
    OMemoryStream out; out.open();
    out.writeString(orderBytes(actor));
    out.writeSint32(actor.getX()); out.writeSint32(actor.getY());
    out.writeFixPoint(actor.getRealX()); out.writeFixPoint(actor.getRealY());
    writeMission(out, game.getQuantBotMissionAuthority().find(actor.getObjectID()));
    return {out.getData(), out.getDataLength()};
}

const Mission& claimed(Game& game, const ObjectBase& actor, const Player& issuer) {
    auto& authority = game.getQuantBotMissionAuthority();
    const auto* mission = authority.find(actor.getObjectID());
    require(mission && mission->issuer == issuer.getPlayerID()
        && mission->owner == actor.getOwner()->getHouseID() && authority.controls(game, actor),
        "Accepted native order did not retain its actual registered bot issuer");
    return *mission;
}

void unclaimed(Game& game, const ObjectBase& actor) {
    auto& authority = game.getQuantBotMissionAuthority();
    require(!authority.find(actor.getObjectID()) && !authority.controls(game, actor),
            "Human/UnknownIssuer mission was inferred from its house, role, lease or query");
}

void moveCommand(const Player& player, const UnitBase& actor, Coord at) {
    Command(player.getPlayerID(), CMD_UNIT_MOVE2POS, actor.getObjectID(), Uint32(at.x), Uint32(at.y), 1).executeCommand();
}

void completedBotMove(Game& game, QuantBot& bot, UnitBase& actor, Coord at) {
    const Coord start = actor.getLocation();
    const Uint32 id = actor.getObjectID();
    require(start.isValid() && start != at,
        "Bot rally requires a deployed actor and an actual displacement");
    const bool flying = actor.isAFlyingUnit();
    bot.doMove2Pos(&actor, at.x, at.y, !flying);
    until(game, 90000, [&] {
        require(game.getObjectManager().getObject(id) == &actor, "Native bot rally actor left the world");
        const Coord now = actor.getLocation();
        // Native aircraft arrive within two tiles; ground units reach the exact tile.
        const bool arrived = flying ? blockDistance(now, at) <= 2 : now == at;
        return now != start && !actor.wasForced() && arrived && (flying || !actor.isMoving());
    }, "Accepted bot rally did not complete its native movement");
    if (bot.honestEnemyKnowledgeActive()) claimed(game, actor, bot);
}

void queueMove(const Player& player, const UnitBase& actor, Coord at) {
    Command(player.getPlayerID(), CMD_UNIT_QUEUEORDER, actor.getObjectID(),
        Uint32(UnitOrderType::Move), Uint32(at.x), Uint32(at.y)).executeCommand();
}

void patrol(const Player& player, const UnitBase& actor, Coord at, bool queued) {
    Command(player.getPlayerID(), CMD_UNIT_PATROL, actor.getObjectID(),
        Uint32(at.x), Uint32(at.y), Uint32(queued)).executeCommand();
}

void queueOrigin(Game& game, const UnitBase& actor, int issuer, std::initializer_list<int> pending) {
    auto& authority = game.getQuantBotMissionAuthority();
    const auto found = authority.queuedIssuers.find(actor.getObjectID());
    require(found != authority.queuedIssuers.end() && found->second.active
        && found->second.owner == actor.getOwner()->getHouseID() && found->second.activeIssuer == issuer
        && found->second.pending == std::deque<int>(pending),
        "Native queue entries and dispatch issuers became misaligned");
    require(found->second.pending.size() + 1 == actor.getOrderQueue().size(),
            "Native queue/provenance lengths diverged");
}

// A complete simulation fingerprint, not a selected-house/position-only digest.
// Config metadata is not simulation state; every house/controller, object, map,
// projectile, queued command, knowledge body and observer continuation is included.
Uint64 completeDigest(Game& game) {
    GameStateDigest::Hasher hash;
    hash.mixUint64(ProbeDigest::deep(game));
    OMemoryStream out; out.open();
    currentGameMap->save(out);
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const auto* house = game.getHouse(h);
        out.writeBool(house != nullptr);
        if (house) house->save(out);
    }
    game.getObjectManager().save(out);
    out.writeUint32(Uint32(bulletList.size()));
    for (const auto* bullet : bulletList) bullet->save(out);
    out.writeUint32(Uint32(game.getExplosionList().size()));
    for (const auto* explosion : game.getExplosionList()) explosion->save(out);
    out.writeUint32(game.nextDeviationEpisodeID);
    game.getCommandManager().save(out);
    out.writeString(ledgerBytes(game));
    out.writeString(game.saveObserverRuntime());
    for (size_t i = 0; i < out.getDataLength(); ++i)
        hash.mixUint8(static_cast<unsigned char>(out.getData()[i]));
    return hash.value();
}

template<class T> std::string bytes(const T& value) {
    OMemoryStream out; out.open(); value.save(out);
    return {out.getData(), out.getDataLength()};
}

void execute(Game& game, const Command& command) {
    CommandManager pending;
    pending.addCommand(command, game.getGameCycleCount());
    pending.executeCommands(game.getGameCycleCount());
}

void commandAcceptanceAndIsolation() {
    World world(true, true);
    auto& game = *world.game;
    auto& human = humanFor(*world.own);
    const int team = world.own->getTeamID();
    auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
    auto* old = spawn(*world.own, Unit_Quad, Coord(10, 14));
    auto* hidden = place(*world.enemy, Structure_WindTrap, Coord(17, 16));
    auto* hiddenUnit = spawn(*world.enemy, Unit_Tank, Coord(18, 16));
    auto* visibleBuilding = place(*world.enemy, Structure_WindTrap, Coord(31, 31));
    const Uint8 botID = world.bot->getPlayerID();
    const Uint32 actorID = actor->getObjectID(), hiddenID = hidden->getObjectID();
    until(game, 2000, [&] { return observes(*world.tracked, team) && observes(*visibleBuilding, team); },
          "Command/query positive controls were never naturally observed");
    require(hidden->isVisible(team) && !observes(*hidden, team) && !observes(*hiddenUnit, team),
            "Hidden command controls need object-visible but naturally unexplored targets");
    execute(game, Command(human.getPlayerID(), CMD_UNIT_SETMODE, actorID, AREAGUARD));
    execute(game, Command(human.getPlayerID(), CMD_UNIT_ATTACKOBJECT, actorID, hiddenID));
    queueMove(human, *actor, Coord(14, 18));
    old->doSetAttackMode(AREAGUARD);
    old->doAttackObject(hidden, true); // A genuine unscoped, pre-provenance order.
    require(actor->target.getObjectID() == hiddenID && actor->getOrderQueue().size() == 2
        && old->target.getObjectID() == hiddenID, "Human/Unknown controls never held their hidden lock/queue");
    unclaimed(game, *actor); unclaimed(game, *old);

    const auto unchanged = [&](const UnitBase& unit, auto action, const ObjectBase* carrier = nullptr) {
        const auto native = bytes(unit), authority = authorityBytes(game);
        const auto orders = orderBytes(unit);
        const auto leases = world.bot->manualUnitOrders;
        const auto carrierState = carrier ? bytes(*carrier) : std::string{};
        action();
        require(bytes(unit) == native && orderBytes(unit) == orders && authorityBytes(game) == authority
            && world.bot->manualUnitOrders == leases && (!carrier || bytes(*carrier) == carrierState),
            "Rejected/read-only operation changed a lock, queue, Hold, formation, transport or provenance");
    };
    unchanged(*actor, [&] {
        unchanged(*old, [&] {
            Authority::IssuerScope query(game, botID);
            require(game.getQuantBotMissionAuthority().scopes(game, *old, team), "Prospective team query was not scoped");
            const auto* target = old->findClosestTargetForTeam(team);
            const auto* structure = old->findClosestTargetStructureForTeam(team);
            const auto* unit = old->findClosestTargetUnitForTeam(team);
            require(target && observes(*target, team) && structure == visibleBuilding && unit == world.tracked,
                    "Typed prospective searches selected nearer hidden objects or lost visible positive controls");
            const auto* local = old->findTargetForTeam(team);
            require(!local || observes(*local, team), "Virtual ranged query bypassed the team filter");
            world.bot->knownEnemyKnowledge();
        });
    });
    advance(game, 256);
    require(actor->target.getObjectID() == hiddenID && old->target.getObjectID() == hiddenID,
            "Native revalidation stripped human/Unknown hidden locks in the bot's house");
    unclaimed(game, *actor); unclaimed(game, *old);
    require(!world.bot->knownEnemyKnowledge().contacts.count(hiddenID)
        && !world.bot->knownEnemyKnowledge().contacts.count(hiddenUnit->getObjectID()),
        "A human lock or prospective query laundered hidden targets into observations");
    const auto rejectObjectOrders = [&] {
        for (const auto command : {CMD_UNIT_ATTACKOBJECT, CMD_UNIT_MOVE2OBJECT})
            unchanged(*actor, [&] { execute(game, Command(botID, command, actorID, hiddenID)); });
        for (const auto type : {UnitOrderType::AttackObject, UnitOrderType::MoveToObject})
            unchanged(*actor, [&] { execute(game, Command(botID, CMD_UNIT_QUEUEORDER, actorID, Uint32(type), hiddenID, 0)); });
        unclaimed(game, *actor);
    };
    rejectObjectOrders();
    unchanged(*actor, [&] {
        world.bot->doAttackObject(actor, actor, true);
        world.bot->doSetAttackMode(actor, static_cast<ATTACKMODE>(ATTACKMODE_MAX));
        execute(game, Command(botID, CMD_UNIT_MOVE2POS, actorID, 12, 12, 2));
        world.bot->doMove2Pos(world.tracked, 12, 12, true);
    });
    unclaimed(game, *world.tracked);
    execute(game, Command(human.getPlayerID(), CMD_UNIT_FORMATION_MOVE, actorID, 14, 18,
        FormationOrders::packParameter(FormationOrders::OrderKind::Move, 3, 19)));
    queueMove(human, *actor, Coord(16, 18));
    require(actor->isInFormation() && actor->getOrderQueue().size() == 2, "Human formation/queue positive control failed");
    rejectObjectOrders();
    execute(game, Command(human.getPlayerID(), CMD_UNIT_SETMODE, actorID, HOLD));
    require(actor->getAttackMode() == HOLD && actor->getOrderQueue().empty(), "Human Hold did not execute");
    rejectObjectOrders();
    auto* infantry = spawn(*world.own, Unit_Soldier, Coord(10, 22));
    moveCommand(human, *infantry, Coord(14, 22)); queueMove(human, *infantry, Coord(16, 22));
    unchanged(*infantry, [&] { execute(game, Command(botID, CMD_INFANTRY_CAPTURE, infantry->getObjectID(), hiddenID)); });
    unchanged(*infantry, [&] {
        execute(game, Command(botID, CMD_UNIT_QUEUEORDER, infantry->getObjectID(), Uint32(UnitOrderType::Capture), hiddenID, 0));
    });

    auto* carrier = dynamic_cast<Carryall*>(spawn(*world.own, Unit_Carryall, Coord(5, 20)));
    auto* passenger = dynamic_cast<GroundUnit*>(spawn(*world.own, Unit_Quad, Coord(10, 24)));
    require(carrier && passenger, "Transport control needs a native carryall and ground passenger");
    carrier->setOwned(true); carrier->setDropOfferer(false);
    execute(game, Command(human.getPlayerID(), CMD_UNIT_REQUESTCARRYALLDROP, passenger->getObjectID(), 14, 24));
    require(passenger->isAwaitingPickup() && passenger->getCarrier() == carrier && carrier->getTarget() == passenger,
            "Human carryall command never established both booking sides");
    for (const auto command : {CMD_UNIT_MOVE2OBJECT, CMD_UNIT_ATTACKOBJECT})
        unchanged(*passenger, [&] { execute(game, Command(botID, command, passenger->getObjectID(), hiddenID)); }, carrier);
    // The Human releases its service before a new bot input controls the carrier.
    moveCommand(human, *passenger, Coord(14, 24));
    require(!passenger->isAwaitingPickup() && carrier->getTarget() != passenger,
        "Actual Human movement did not release both sides of its transport booking");
    completedBotMove(game, *world.bot, *carrier, Coord(6, 20));
    world.bot->doMove2Pos(passenger, 14, 24, true);
    require(world.bot->doRequestCarryallDrop(passenger) && passenger->getCarrier() == carrier,
            "Accepted bot request never established a native transport continuation");
    claimed(game, *passenger, *world.bot);
    unchanged(*passenger, [&] { passenger->doMove2Object(hidden); }, carrier);
    execute(game, Command(botID, CMD_UNIT_ATTACKOBJECT, actorID, world.tracked->getObjectID()));
    require(actor->target.getObjectID() == world.tracked->getObjectID() && actor->getAttackMode() != HOLD
        && !actor->getOrderQueue().empty() && actor->getOrderQueue().front().type == UnitOrderType::AttackObject,
        "Visible bot attack did not replace Hold and establish its actual target/order");
    claimed(game, *actor, *world.bot);
    execute(game, Command(botID, CMD_UNIT_MOVE2OBJECT, actorID, world.tracked->getObjectID()));
    require(actor->target.getObjectID() == world.tracked->getObjectID()
        && !actor->getOrderQueue().empty() && actor->getOrderQueue().front().type == UnitOrderType::MoveToObject,
        "Visible bot follow did not establish its native order");
    claimed(game, *actor, *world.bot);
    world.bot->doMove2Object(passenger, world.tracked);
    require(!passenger->isAwaitingPickup() && !passenger->hasBookedCarrier() && carrier->getTarget() != passenger
        && passenger->target.getObjectID() == world.tracked->getObjectID(), "Visible bot follow did not replace both transport booking sides");
    claimed(game, *passenger, *world.bot);
    world.bot->doHuntToward(actor, 16, 18);
    require(claimed(game, *actor, *world.bot).goal == Coord(16, 18)
        && actor->getAttackMode() == HUNT, "Accepted Player helper did not establish its coordinate mission");
    moveCommand(*world.bot, *actor, Coord(18, 18));
    queueOrigin(game, *actor, botID, {});
    unchanged(*actor, [&] {
        execute(game, Command(human.getPlayerID(), CMD_UNIT_SETMODE, actorID, ATTACKMODE_MAX));
        execute(game, Command(human.getPlayerID(), CMD_UNIT_MOVE2POS, actorID, 20, 18, 2));
    });
    const Coord start = actor->getLocation();
    until(game, 12000, [&] { return UnitOrderPolicy::tileDistance(start, actor->getLocation()) >= 2; },
          "Accepted Player/Command movement made no native physical progress");
    execute(game, Command(human.getPlayerID(), CMD_UNIT_SETMODE, actorID, HOLD));
    require(actor->getAttackMode() == HOLD && actor->getOrderQueue().empty()
        && !game.getQuantBotMissionAuthority().queuedIssuers.count(actorID), "Human takeover retained bot orders/queue authority");
    unclaimed(game, *actor);
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=command_acceptance_isolation typed_queries=3 human_unknown_locks=1 rejected_queue_hold_formation_transport=1 visible_commands=1 player_progress=1 human_takeover=1");
}

void acquiredCombatAndSecondary() {
    World world(true, true);
    auto& game = *world.game;
    const int team = world.own->getTeamID();
    auto* shooter = spawn(*world.own, Unit_Quad, Coord(28, 29));
    world.bot->doSetAttackMode(shooter, HUNT);
    claimed(game, *shooter, *world.bot);
    const int health = world.tracked->getHealth().lround();
    until(game, 4000, [&] { return shooter->target.getObjectID() == world.tracked->getObjectID(); },
          "Native HUNT request never acquired the legitimately observed target");
    require(observes(*world.tracked, team), "Native HUNT acquired its target without current tile/object sight");
    until(game, 5000, [&] { return world.tracked->getHealth().lround() < health; },
          "Acquired native HUNT lock never caused real combat damage");
    const Uint32 seenID = world.tracked->getObjectID();
    const Contact seen = contact(world.bot->knownEnemyKnowledge(), seenID);
    Command(humanFor(*world.own).getPlayerID(), CMD_UNIT_SETMODE, shooter->getObjectID(), STOP).executeCommand();

    auto* tank = dynamic_cast<TankBase*>(spawn(*world.own, Unit_Tank, Coord(27, 30)));
    require(tank, "Secondary lock fixture did not create a real TankBase");
    auto* follow = place(*world.own, Structure_Silo, Coord(28, 30));
    world.bot->doMove2Object(tank, follow);
    until(game, 3000, [&] { return tank->closeTarget.getObjectID() == seenID; },
          "Native tank targeting never acquired its secondary closeTarget alongside a friendly follow lock");
    require(tank->target.getObjectID() == follow->getObjectID() && observes(*world.tracked, team),
            "Tank secondary calibration lost its independent primary/friendly target");
    world.bot->doSetAttackMode(tank, HOLD);
    TeamKnowledgeProbe::move(game, *world.scout, Coord(38, 30));
    TeamKnowledgeProbe::move(game, *world.tracked, Coord(18, 30));
    until(game, 12000, [&] { return !observes(*world.tracked, team); }, "Secondary loss-of-sight control remained visible");
    world.bot->knownEnemyKnowledge();
    require(!observes(*world.tracked, team) && seen.id == seenID, "Secondary stale-lock fixture regained sight");
    // Restore only the previously legitimate raw lock, as a held runtime/save can
    // contain it before its first update. Never set visibility or read hidden coordinates into orders.
    tank->closeTarget.pointTo(seenID);
    const Sint32 timer = tank->primaryWeaponTimer;
    game.updateGameState();
    require(tank->closeTarget.getObjectID() == NONE_ID
        && !(tank->primaryWeaponTimer > 0 && tank->primaryWeaponTimer > timer),
        "Real tank update retained/fired its held hidden secondary lock");
    claimed(game, *tank, *world.bot);
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=native_acquisition_combat_tank_secondary hunt_damage=1 secondary_acquired=1 hidden_secondary_released=1");
}

std::vector<std::string> hiddenContinuation(bool death) {
    World world(true, true);
    auto& game = *world.game;
    const int team = world.own->getTeamID();
    auto* held = spawn(*world.own, Unit_SiegeTank, Coord(1, 1));
    auto* takeover = spawn(*world.own, Unit_SiegeTank, Coord(1, 3));
    until(game, 2000, [&] { return observes(*world.tracked, team); }, "Held target was never naturally observed");
    world.bot->knownEnemyKnowledge();
    world.bot->doSetAttackMode(held, HUNT);
    world.bot->doAttackObject(held, world.tracked, true);
    const Uint32 id = world.tracked->getObjectID();
    require(held->target.getObjectID() == id && claimed(game, *held, *world.bot).target == id,
            "Accepted attack never established the legitimately seen held target");
    takeover->doSetAttackMode(AREAGUARD);
    takeover->doAttackObject(world.tracked, true);
    unclaimed(game, *takeover);
    TeamKnowledgeProbe::move(game, *world.scout, Coord(38, 30));
    until(game, 12000, [&] { return !observes(*world.tracked, team); }, "Held target never naturally fogged");
    const Contact remembered = contact(world.bot->knownEnemyKnowledge(), id);
    require(!remembered.current, "Held target contact was not frozen");
    TeamKnowledgeProbe::move(game, *world.tracked, Coord(18, 30));
    require(!observes(*world.tracked, team) && !tileSeen(Coord(18, 30), team)
        && takeover->target.getObjectID() == id && takeover->wasForced(), "Old forced raw-ID control lost its hidden lock");
    unclaimed(game, *takeover);
    world.tracked->setHealth(world.tracked->getMaxHealth() / 2);
    if (death) { world.tracked->destroy(); world.tracked = nullptr; }
    // Do not resolve ObjectPointer between hidden death and the real issuer change.
    require(takeover->target.getObjectID() == id, "Hidden death prematurely erased the old raw target ID");
    world.bot->doSetAttackMode(takeover, HUNT);
    claimed(game, *takeover, *world.bot);
    const std::array<Coord, 2> start{held->getLocation(), takeover->getLocation()};
    std::vector<std::string> tail;
    for (int frame = 0; frame < 256; ++frame) {
        game.updateGameState();
        for (const auto* actor : {held, takeover}) {
            const auto& mission = claimed(game, *actor, *world.bot);
            require(actor->target.getObjectID() == NONE_ID && mission.goal.isValid() && mission.goal != Coord(18, 30),
                    "Held/takeover hidden ID followed a live position/death instead of lawful coordinates");
        }
        require(claimed(game, *held, *world.bot).lastSeen == remembered.location,
                "Hidden movement/death replaced the held mission's last legitimate observation");
        if (!death) require(!observes(*world.tracked, team), "Live/dead comparison legitimately reacquired its target");
        frozen(world.bot->knownEnemyKnowledge(), remembered);
        tail.push_back(legalState(game, *held) + legalState(game, *takeover));
    }
    require(UnitOrderPolicy::tileDistance(start[0], held->getLocation()) > 0
        && UnitOrderPolicy::tileDistance(start[1], takeover->getLocation()) > 0,
        "Held fallback or accepted old-order takeover made no physical native progress");
    return tail;
}

void hiddenLiveDeathEquivalence() {
    const auto live = hiddenContinuation(false), dead = hiddenContinuation(true);
    require(!live.empty() && live == dead, "Hidden live/dead held and old-forced-takeover trajectories diverged");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=hidden_live_death_equivalence held_and_raw_id_takeover=1 compared_cycles=%zu both_moved=1", live.size());
}

void airLocks() {
    World world(true, true);
    auto& game = *world.game;
    const int team = world.own->getTeamID();
    const Uint32 seenID = world.tracked->getObjectID();
    const Contact seen = contact(world.bot->knownEnemyKnowledge(), seenID);
    auto* aircraft = spawn(*world.own, Unit_Ornithopter, Coord(29, 30));
    // A real autonomous sortie uses HUNT. HOLD releases the target when a
    // native fly-by briefly leaves weapon range, even with a forced attack.
    world.bot->doSetAttackMode(aircraft, HUNT);
    world.bot->doAttackObject(aircraft, world.tracked, true);
    claimed(game, *aircraft, *world.bot);
    require(aircraft->target.getObjectID() == seenID, "Accepted aircraft attack never held the observed target");
    const int health = world.tracked->getHealth().lround();
    until(game, 4000, [&] { return world.tracked->getHealth().lround() < health; },
          "Accepted aircraft lock never caused real native combat damage");
    // Remove the firing aircraft before the ground scout leaves; a pursuing
    // aircraft's own current sight would otherwise be legitimate reacquisition.
    aircraft->destroy(); aircraft = nullptr;
    TeamKnowledgeProbe::move(game, *world.scout, Coord(38, 30));
    TeamKnowledgeProbe::move(game, *world.tracked, Coord(18, 30));
    until(game, 12000, [&] { return !observes(*world.tracked, team); }, "Aircraft stale-lock control stayed visible");
    auto* resumed = spawn(*world.own, Unit_Ornithopter, Coord(8, 14));
    world.bot->doSetAttackMode(resumed, HOLD);
    claimed(game, *resumed, *world.bot);
    resumed->target.pointTo(seen.id); // Only the saved, legitimately observed ID, never hidden live data.
    const Sint32 timer = resumed->primaryWeaponTimer;
    game.updateGameState();
    require(resumed->target.getObjectID() == NONE_ID && resumed->getDestination().isValid()
        && resumed->getDestination() != Coord(18, 30)
        && !(resumed->primaryWeaponTimer > 0 && resumed->primaryWeaponTimer > timer),
        "Aircraft first native update followed/fired a held hidden ID instead of lawful coordinates/recon");
    claimed(game, *resumed, *world.bot);
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=aircraft_visible_damage_hidden_held_lock visible_damage=1 hidden_lock_released=1");
}

// Trooper's rapid anti-air path is a DuneCity rule, so it needs that real content
// rather than pretending vanilla's ordinary infantry search exercises it.
void rapidAntiAir() {
    NativeWorld world(specializedInit("dunecity", HOUSE_HARKONNEN, false), HOUSE_HARKONNEN);
    auto& game = world.game;
    auto* own = world.own;
    auto* enemy = world.enemy;
    auto* bot = world.bot;
    auto* trooper = dynamic_cast<Trooper*>(spawn(*own, Unit_Trooper, Coord(27, 30)));
    require(trooper && Trooper::antiAirRuleActive() && trooper->ornithopterReachActive(),
            "Rapid anti-air's actual production rule did not activate");
    bot->doSetAttackMode(trooper, HOLD);
    auto* hidden = spawn(*enemy, Unit_Ornithopter, Coord(24, 30));
    require(hidden->isVisible(own->getTeamID()) && !observes(*hidden, own->getTeamID())
        && trooper->isInWeaponRange(hidden) && trooper->targetsWithoutGroundSight(*hidden),
        "Rapid AA negative control did not exercise the native no-ground-sight exception in weapon range");
    require(trooper->ornithopterInRange() == nullptr, "Rapid AA's bounded search selected a hidden aircraft");
    for (int frame = 0; frame < 4; ++frame) {
        const Sint32 timer = trooper->primaryWeaponTimer;
        game->updateGameState();
        require(!observes(*hidden, own->getTeamID()) && trooper->target.getObjectID() == NONE_ID
            && !(trooper->primaryWeaponTimer > 0 && trooper->primaryWeaponTimer > timer),
            "Real rapid-AA update acquired or fired at the hidden aircraft");
    }
    hidden->destroy(); hidden = nullptr;
    auto* scout = spawn(*own, Unit_MCV, Coord(30, 30));
    (void)scout;
    auto* visible = spawn(*enemy, Unit_Ornithopter, Coord(30, 31));
    const Uint32 id = visible->getObjectID();
    bool acquired = false, fired = false;
    until(*game, 2000, [&] {
        acquired |= trooper->target.getObjectID() == id;
        fired |= trooper->primaryWeaponTimer > 0;
        return acquired && fired;
    }, "Legitimately seen rapid-AA positive control never acquired and fired a native rocket");
    require(claimed(*game, *trooper, *bot).target == id, "Rapid-AA autonomous acquisition lost its actual bot authority");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=rapid_aa_real_rule hidden_exception_rejected=1 visible_acquired=1 native_rocket_fired=1");
}

void emptyEnemyHuntProgress() {
    World world(true, true);
    auto& game = *world.game;
    std::vector<Uint32> remove;
    game.getObjectManager().forEachObject([&](Uint32 id, const ObjectBase* object) {
        if (object->getOwner() == world.enemy) remove.push_back(id);
    });
    for (const auto id : remove)
        if (auto* object = game.getObjectManager().getObject(id)) object->destroy();
    // Native building destruction can create Soldier survivors after the
    // original object list was collected. Remove those new units as a separate
    // fixture phase, rather than treating their legitimate acquisition as a leak.
    remove.clear();
    for (const auto* unit : unitList)
        if (unit->getOwner() == world.enemy) remove.push_back(unit->getObjectID());
    for (const auto id : remove)
        if (auto* object = game.getObjectManager().getObject(id)) object->destroy();
    bool enemiesRemain = false;
    game.getObjectManager().forEachObject([&](Uint32, const ObjectBase* object) {
        enemiesRemain |= object->getOwner() == world.enemy;
    });
    require(!enemiesRemain, "Empty-HUNT fixture retained native destruction survivors");
    world.tracked = nullptr;
    auto* hunter = spawn(*world.own, Unit_Quad, Coord(12, 18));
    require(currentGameMap->vehicleTerrainRegion(hunter->getLocation()) != 0,
            "Empty-HUNT progress fixture has no reachable vehicle component");
    // The fixture is the open 64x64 rock map, not a one-tile component.
    require(currentGameMap->vehicleTerrainRegion(Coord(50, 40))
        == currentGameMap->vehicleTerrainRegion(hunter->getLocation()), "Empty-HUNT map lacks a substantial reachable patrol area");
    world.bot->doSetAttackMode(hunter, HUNT);
    const Coord start = hunter->getLocation();
    std::set<std::pair<int, int>> goals;
    Uint32 firstStep = 0;
    until(game, 30000, [&] {
        const auto& mission = claimed(game, *hunter, *world.bot);
        require(hunter->target.getObjectID() == NONE_ID && mission.target == NONE_ID,
                "Empty enemy HUNT invented an object target");
        if (mission.exploring) {
            require(mission.goal.isValid() && currentGameMap->vehicleTerrainRegion(mission.goal)
                == currentGameMap->vehicleTerrainRegion(start), "Recon chose an unreachable/public-invalid coordinate");
            goals.emplace(mission.goal.x, mission.goal.y);
            if (!firstStep) firstStep = mission.reconStep;
        }
        return UnitOrderPolicy::tileDistance(start, hunter->getLocation()) >= 4
            && goals.size() >= 2 && mission.reconStep > firstStep;
    }, "Empty enemy HUNT failed bounded physical progress and reachable goal/cursor advancement");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=empty_enemy_hunt_reachable_progress bound_game_ms=30000 moved_tiles=%d distinct_goals=%zu",
            UnitOrderPolicy::tileDistance(start, hunter->getLocation()), goals.size());
}


void patrolInsertionAndRotation() {
    World world(true, true);
    auto& game = *world.game;
    auto& human = humanFor(*world.own);
    const int botID = world.bot->getPlayerID();
    auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 42));
    const Coord a(16, 42), b(20, 46), c(24, 42), anchor(10, 42);
    patrol(*world.bot, *actor, a, false);
    patrol(human, *actor, b, true);
    patrol(*world.bot, *actor, c, true);
    require(actor->getOrderQueue().size() == 4 && actor->getOrderQueue()[1].pos == b
        && actor->getOrderQueue()[2].pos == c && actor->getOrderQueue()[3].patrolAnchor,
        "Native patrol points were not inserted before their closing anchor");
    queueOrigin(game, *actor, botID, {Authority::UnknownIssuer, botID, botID});
    const auto orders = orderBytes(*actor), before = authorityBytes(game);
    patrol(human, *actor, actor->getLocation(), false); // Native startPatrol rejects a zero-length route.
    require(orderBytes(*actor) == orders && authorityBytes(game) == before,
            "Rejected zero-length patrol replaced active bot authority or its mixed queue");
    const std::array<Coord, 6> expected{a, b, c, anchor, a, b};
    size_t leg = 0;
    const Coord start = actor->getLocation();
    until(game, 90000, [&] {
        require(!actor->getOrderQueue().empty(), "Native patrol unexpectedly lost its rotating route");
        const Coord front = actor->getOrderQueue().front().pos;
        if (front != expected[leg]) {
            require(leg + 1 < expected.size() && front == expected[leg + 1], "Native patrol rotated out of clicked order");
            ++leg;
        }
        const int issuer = front == b ? Authority::UnknownIssuer : botID;
        const auto& queue = game.getQuantBotMissionAuthority().queuedIssuers.at(actor->getObjectID());
        require(queue.active && queue.activeIssuer == issuer && queue.pending.size() == 3,
                "Patrol rotation/insertion dispatched another leg's issuer");
        if (issuer == botID) claimed(game, *actor, *world.bot); else unclaimed(game, *actor);
        return leg == expected.size() - 1;
    }, "Mixed-issuer patrol failed a complete physical route and second human dispatch within its bound");
    require(UnitOrderPolicy::tileDistance(start, actor->getLocation()) >= 4,
            "Patrol provenance rotated without real unit progress");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=patrol_insert_rotate mixed_legs=4 observed_dispatches=6 rejected_zero_leg=1");
    auto* full = spawn(*world.own, Unit_MCV, Coord(10, 22));
    moveCommand(*world.bot, *full, Coord(16, 22));
    for (size_t i = 1; i < UnitOrderQueue::kMaxOrders; ++i)
        queueMove(i % 2 ? static_cast<const Player&>(human) : static_cast<const Player&>(*world.bot),
                  *full, Coord(20 + int(i), 22));
    require(full->getOrderQueue().size() == UnitOrderQueue::kMaxOrders, "Queue-boundary control never filled its native queue");
    const auto fullOrders = orderBytes(*full), fullAuthority = authorityBytes(game);
    queueMove(human, *full, Coord(50, 22)); patrol(human, *full, Coord(40, 25), true);
    require(orderBytes(*full) == fullOrders && authorityBytes(game) == fullAuthority,
            "Rejected full-queue push/insertion shifted issuers or claimed the actor");
    claimed(game, *full, *world.bot);
    auto* unknown = spawn(*world.own, Unit_Quad, Coord(10, 25));
    moveCommand(human, *unknown, Coord(16, 25));
    require(!game.getQuantBotMissionAuthority().queuedIssuers.count(unknown->getObjectID()), "Human front acquired bot provenance");
    queueMove(*world.bot, *unknown, Coord(20, 25));
    unclaimed(game, *unknown);
    const auto& pending = game.getQuantBotMissionAuthority().queuedIssuers.at(unknown->getObjectID());
    require(!pending.active && pending.pending == std::deque<int>{Authority::UnknownIssuer, botID},
            "Appending a bot order relabelled an already-running human/Unknown front");
    until(game, 20000, [&] { return !unknown->getOrderQueue().empty() && unknown->getOrderQueue().front().pos == Coord(20, 25); },
          "Unknown front did not complete before its genuine queued bot issuer");
    require(unknown->getX() >= 14 && unknown->getDestination() == Coord(20, 25), "Unknown-to-bot dispatch had no physical effect");
    claimed(game, *unknown, *world.bot); queueOrigin(game, *unknown, botID, {});
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=queue_boundaries rejected_full_pushes=2 unknown_front_preserved=1 actual_bot_dispatch=1");
}

void alliedRosterAndRelease() {
    TeamKnowledgeProbe::AlliedWorld world;
    auto& game = *world.game;
    const int team = world.own->getTeamID();
    auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
    auto* own = spawn(*world.own, Unit_MCV, Coord(14, 18));
    auto* allied = spawn(*world.ally, Unit_MCV, Coord(18, 18));
    auto* unseen = spawn(*world.enemy, Unit_Tank, Coord(60, 30));
    require(game.getHouse(HOUSE_ORDOS) == world.ally && world.ally->getTeamID() == team
        && world.enemy->getTeamID() != team && world.unrelated->getTeamID() != team,
        "Mission roster control did not retain public own/allied/enemy teams");
    require(!observes(*unseen, team),
            "Mission roster negative control is legitimately visible to an own/allied scout");
    {
        Authority::IssuerScope query(game, world.bot->getPlayerID());
        require(actor->allowsMissionTarget(*own, team), "Mission honesty filtered a legitimate own object");
        require(actor->allowsMissionTarget(*allied, team), "Mission honesty filtered a legitimate allied object");
        require(!actor->allowsMissionTarget(*unseen, team),
                "Public hostile-house roster was mistaken for legitimate enemy-object sight");
    }
    unclaimed(game, *actor);
    world.bot->doMove2Object(actor, own);
    require(actor->target.getObjectID() == own->getObjectID(), "Native own-object follow was unnecessarily filtered");
    world.bot->doMove2Object(actor, allied);
    require(actor->target.getObjectID() == allied->getObjectID(), "Native allied-object follow was unnecessarily filtered");
    claimed(game, *actor, *world.bot);
    const Coord from = actor->getLocation();
    until(game, 12000, [&] { return UnitOrderPolicy::tileDistance(from, actor->getLocation()) >= 2; },
          "Legitimate allied follow never moved the real unit");
    require(!world.bot->knownEnemyKnowledge().contacts.count(unseen->getObjectID()),
            "Public enemy house/team roster exposed a private enemy object");
    moveCommand(*world.bot, *actor, Coord(22, 18));
    queueMove(humanFor(*world.ally), *allied, Coord(24, 18)); // Independent allied human order, not actor authority.
    queueMove(*world.bot, *actor, Coord(26, 18));
    actor->deviate(world.enemy); // Native ownership conversion clears old current and queued missions.
    require(actor->getOwner() == world.enemy && actor->getOrderQueue().empty(), "Native unit conversion did not actually change owner/clear old orders");
    unclaimed(game, *actor);
    require(!game.getQuantBotMissionAuthority().queuedIssuers.count(actor->getObjectID()), "Conversion retained old queued authority");
    auto* doomed = spawn(*world.own, Unit_Quad, Coord(10, 24));
    const Uint32 deadID = doomed->getObjectID();
    moveCommand(*world.bot, *doomed, Coord(16, 24)); queueMove(*world.bot, *doomed, Coord(20, 24));
    claimed(game, *doomed, *world.bot);
    doomed->destroy(); doomed = nullptr;
    require(!game.getObjectManager().getObject(deadID) && !game.getQuantBotMissionAuthority().find(deadID)
        && !game.getQuantBotMissionAuthority().queuedIssuers.count(deadID), "Native death retained current/queued mission authority");

    // Keep the capture target outside the fixture's unrelated live tank combat.
    const Coord captureAt(40, 40);
    auto* silo = place(*world.enemy, Structure_Silo, captureAt);
    // Legacy CAPTURE can fire while approaching. Give its red-health target
    // enough HP to survive that real approach instead of a one-HP arrival stub.
    silo->setHealth(silo->getMaxHealth() / 5);
    require(silo->getHealthColor() == COLOR_RED, "Physical capture fixture is not within the native red-health threshold");
    auto* soldier = spawn(*world.own, Unit_Soldier, Coord(captureAt.x, captureAt.y - 2));
    // Ground sight comes from a real allied vehicle, not a vision bit write.
    spawn(*world.ally, Unit_MCV, Coord(captureAt.x - 2, captureAt.y));
    const Uint32 soldierID = soldier->getObjectID(), siloID = silo->getObjectID();
    until(game, 2000, [&] { return observes(*silo, team); }, "Native capture target was never observed legitimately");
    Command(world.bot->getPlayerID(), CMD_INFANTRY_CAPTURE, soldierID, siloID).executeCommand();
    require(soldier->getAttackMode() == CAPTURE && claimed(game, *soldier, *world.bot).target == siloID,
            "Actual bot capture Command did not establish the accepted capture mission");
    const Uint32 captureEnd = game.getGameCycleCount() + MILLI2CYCLES(12000);
    while (game.getObjectManager().getObject(soldierID) && game.getGameCycleCount() < captureEnd)
        game.updateGameState();
    require(!game.getObjectManager().getObject(soldierID), "Real infantry movement never completed the native capture");
    bool changedOwner = false;
    for (const auto* structure : structureList)
        changedOwner |= structure->getLocation() == captureAt && structure->getOwner() == world.own
            && structure->getItemID() == Structure_Silo && structure->getObjectID() != siloID;
    require(changedOwner && !game.getObjectManager().getObject(siloID)
        && !game.getQuantBotMissionAuthority().find(soldierID)
        && !game.getQuantBotMissionAuthority().queuedIssuers.count(soldierID),
        "Completed native capture failed its owner/old-object/current-and-queue authority release");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=allied_public_roster_capture_death legitimate_follow_moved=1 conversion_released=1 death_released=1 native_capture_completed=1");
}

void captureAtFire() {
    auto init = specializedInit("vanilla", HOUSE_HARKONNEN, false);
    auto options = init.getGameOptions(); options.immortalHumanPlayer = false; init.setGameOptions(options);
    NativeWorld world(init, HOUSE_HARKONNEN);
    auto& game = *world.game;
    const int team = world.own->getTeamID();

    // A real gas shot keeps its accepted issuer after an actual Human takeover of the gun.
    auto* prey = spawn(*world.enemy, Unit_Tank, Coord(42, 34));
    prey->doSetAttackMode(STOP);
    auto* scout = spawn(*world.own, Unit_MCV, Coord(43, 32));
    completedBotMove(game, *world.bot, *scout, Coord(43, 33));
    until(game, 20000, [&] { return observes(*prey, team); }, "Gas capture prey never entered legitimate native sight");
    for (int attempt = 0; attempt < 32 && prey->getOwner() != world.own; ++attempt) {
        // A failed native chance never reclaims the previous Human-stopped gun.
        auto* deviator = spawn(*world.own, Unit_Deviator, Coord(38 + attempt % 4, 31 + attempt / 4));
        world.bot->doAttackObject(deviator, prey, true);
        Bullet* shot = nullptr;
        until(game, 5000, [&] {
            for (auto* bullet : bulletList)
                if (bullet->getBulletID() == Bullet_DRocket && bullet->shooterID == deviator->getObjectID()) {
                    shot = bullet; return true;
                }
            return false;
        }, "Accepted bot Deviator attack never fired a native conversion rocket");
        require(shot->captureOrigin.bot && shot->captureOrigin.issuer == world.bot->getPlayerID(),
                "Native conversion shot did not snapshot its accepted at-fire controller");
        execute(game, Command(humanFor(*world.own).getPlayerID(), CMD_UNIT_SETMODE, deviator->getObjectID(), STOP));
        unclaimed(game, *deviator);
        until(game, 5000, [&] { return std::find(bulletList.begin(), bulletList.end(), shot) == bulletList.end(); },
              "Native gas rocket never completed its unchanged flight/impact");
    }
    require(prey->getOwner() == world.own, "Real gas eligibility/chance/impact never converted the native prey");
    claimed(game, *prey, *world.bot);
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=capture_at_fire actual_shot_and_conversion=1 human_takeover_before_impact=1");
}


struct Continuation {
    std::vector<Uint64> world;
    std::vector<std::string> missions;
    std::vector<std::tuple<Uint32, int, int>> animation;
};

Continuation continueSaved(Game& game, Uint32 queueID, Uint32 reconID, int botID) {
    auto* queue = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(queueID));
    auto* recon = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(reconID));
    require(queue && recon, "Continuation lost its native queued/recon actors");
    const Coord start = recon->getLocation();
    const Uint32 cursor = claimed(game, *recon, *game.getPlayerByID(Uint8(botID))).reconStep;
    Continuation tail;
    std::map<Uint32, int> initialAnimation;
    for (const auto* structure : structureList)
        initialAnimation.emplace(structure->getObjectID(), structure->curAnimFrame);
    bool animated = false, humanDispatched = false, botDispatched = false;
    for (int frame = 0; frame < 1600; ++frame) {
        game.updateGameState();
        for (const auto* structure : structureList) {
            tail.animation.emplace_back(structure->getObjectID(), structure->curAnimFrame, structure->lastVisibleFrame);
            animated |= structure->curAnimFrame != initialAnimation.at(structure->getObjectID());
        }
        const auto& mission = claimed(game, *recon, *game.getPlayerByID(Uint8(botID)));
        require(mission.goal.isValid() && mission.reconStep >= cursor && cursor > 0 && recon->target.getObjectID() == NONE_ID,
                "Continued recon lost its persisted goal/cursor or acquired an impossible target");
        if (!queue->getOrderQueue().empty()) {
            const Coord front = queue->getOrderQueue().front().pos;
            if (front == Coord(18, 18)) {
                unclaimed(game, *queue); humanDispatched = true;
                queueOrigin(game, *queue, Authority::UnknownIssuer, {botID, botID});
            }
            if (front == Coord(22, 18)) {
                claimed(game, *queue, *game.getPlayerByID(Uint8(botID))); botDispatched = true;
                require(queue->getOrderQueue().size() == 1 && queue->getDestination() == front,
                        "Invalid queued target removal shifted/skipped the following bot's native goal");
                queueOrigin(game, *queue, botID, {});
            }
        }
        tail.missions.push_back(legalState(game, *queue) + legalState(game, *recon) + authorityBytes(game));
        if (frame % 100 == 0 || frame == 1599) tail.world.push_back(completeDigest(game));
    }
    require(humanDispatched && botDispatched && UnitOrderPolicy::tileDistance(start, recon->getLocation()) >= 2,
            "Saved continuation never physically dispatched both issuers and advanced recon");
    require(animated, "Saved continuation never advanced a real structure animation");
    return tail;
}

void persistentMissionRoundtrip() {
    const std::string path = "mission-knowledge-roundtrip.dls";
    Uint32 queueID, reconID, heldID, cycle, dangerCycle;
    int botID, team;
    std::string authority, knowledge, runtime, orders, reconOrder, heldOrder;
    TeamKnowledgeProbe::Orders humanOrders;
    Contact mobile, building;
    Uint64 checkpoint = 0;
    Continuation live;
    {
        World world(true, true);
        auto& game = *world.game;
        team = world.own->getTeamID();
        auto* rocket = place(*world.enemy, Structure_RocketTurret, Coord(29, 31));
        auto* recon = spawn(*world.own, Unit_MCV, Coord(48, 5));
        world.bot->doSetAttackMode(recon, HUNT);
        reconID = recon->getObjectID();
        until(game, 2000, [&] { const auto* m = game.getQuantBotMissionAuthority().find(reconID); return m && m->exploring; },
              "Checkpoint never chose a persistent native recon goal/cursor");
        TeamKnowledgeProbe::refresh(game, *world.bot);
        mobile = contact(world.bot->knownEnemyKnowledge(), world.tracked->getObjectID());
        building = contact(world.bot->knownEnemyKnowledge(), rocket->getObjectID());
        require(mobile.current && building.current, "Checkpoint never legitimately observed its mobile/building");
        TeamKnowledgeProbe::move(game, *world.scout, Coord(38, 30));
        until(game, 90000, [&] { return !tileSeen(mobile.location, team) && !tileSeen(building.location, team); },
              "Checkpoint contacts never naturally fogged");
        world.tracked->setHealth(world.tracked->getMaxHealth() / 2);
        TeamKnowledgeProbe::move(game, *world.tracked, Coord(18, 30));
        TeamKnowledgeProbe::refresh(game, *world.bot);
        frozen(world.bot->knownEnemyKnowledge(), mobile); frozen(world.bot->knownEnemyKnowledge(), building);
        auto* queue = spawn(*world.own, Unit_Quad, Coord(10, 18));
        auto* held = spawn(*world.own, Unit_SiegeTank, Coord(1, 1));
        auto* visible = spawn(*world.enemy, Unit_Tank, Coord(11, 11));
        spawn(*world.own, Unit_MCV, Coord(9, 11));
        until(game, 2000, [&] { return observes(*visible, team); },
              "Held checkpoint scout never revealed the positive target through native vision");
        queueID = queue->getObjectID(); heldID = held->getObjectID(); botID = world.bot->getPlayerID();
        moveCommand(*world.bot, *queue, Coord(14, 18));
        queueMove(humanFor(*world.own), *queue, Coord(18, 18));
        Command(Uint8(botID), CMD_UNIT_QUEUEORDER, queueID, Uint32(UnitOrderType::AttackObject), NONE_ID, 0).executeCommand();
        queueMove(*world.bot, *queue, Coord(22, 18));
        world.bot->doSetAttackMode(held, AREAGUARD);
        require(observes(*visible, team), "Held checkpoint's positive target is not naturally seen");
        world.bot->doAttackObject(held, visible, true);
        claimed(game, *queue, *world.bot);
        queueOrigin(game, *queue, botID, {Authority::UnknownIssuer, botID, botID});
        const auto& reconMission = claimed(game, *recon, *world.bot);
        require(reconMission.exploring && reconMission.reconStep > 0, "Checkpoint lost its previously chosen public recon goal/cursor");
        const auto& heldMission = claimed(game, *held, *world.bot);
        require(held->target.getObjectID() == visible->getObjectID() && heldMission.target == visible->getObjectID()
            && heldMission.lastSeen == visible->getLocation(), "Checkpoint did not contain a genuinely held current target/observation");
        TeamKnowledgeProbe::expect(TeamKnowledgeProbe::coverage(*world.bot, Coord(18, 30)), 0, 0, 0);
        TeamKnowledgeProbe::expect(TeamKnowledgeProbe::coverage(*world.bot, mobile.location), 200, 100, 1);
        authority = authorityBytes(game); knowledge = ledgerBytes(game);
        orders = legalState(game, *queue); reconOrder = legalState(game, *recon); heldOrder = legalState(game, *held);
        humanOrders = TeamKnowledgeProbe::humanOrders();
        cycle = game.getGameCycleCount(); dangerCycle = world.bot->dangerUpdated;
        require(game.saveGame(path), "Real Game save failed for frozen contacts and current/queued/recon missions");
        runtime = game.saveObserverRuntime();
        checkpoint = completeDigest(game);
        require(authorityBytes(game) == authority && ledgerBytes(game) == knowledge
            && TeamKnowledgeProbe::humanOrders() == humanOrders, "Checkpoint capture mutated authority, frozen knowledge or human orders");
        live = continueSaved(game, queueID, reconID, botID);
    }
    for (const bool observer : {false, true}) {
        Fixture loaded{GameInitSettings(path)};
        auto& game = *loaded.game;
        require(game.getLoadedSavegameVersion() == SAVEGAMEVERSION && game.getGameCycleCount() == cycle
            && authorityBytes(game) == authority && ledgerBytes(game) == knowledge
            && TeamKnowledgeProbe::humanOrders() == humanOrders, "Native load changed saved version/cycle, contact fields, orders or authority");
        auto* bot = botFor(*game.getHouse(HOUSE_HARKONNEN));
        TeamKnowledgeProbe::configure(*bot, true);
        const auto* view = game.getQuantBotKnowledge().find(team);
        require(view, "Native load lost its frozen team ledger");
        frozen(*view, mobile); frozen(*view, building);
        const auto* hidden = game.getObjectManager().getObject(mobile.id);
        require(hidden && hidden->getLocation() != mobile.location && hidden->getHealth().lround() < mobile.health
            && !observes(*hidden, team), "Checkpoint lost its distinct hidden live position/HP control");
        for (const auto& [id, expected] : {std::pair{queueID, orders}, std::pair{reconID, reconOrder}, std::pair{heldID, heldOrder}}) {
            const auto* actor = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(id));
            require(actor && legalState(game, *actor) == expected, "Native load lost a held target, queued issuer or chosen recon state");
        }
        if (observer) {
            game.loadObserverRuntime(runtime);
            TeamKnowledgeProbe::expect(TeamKnowledgeProbe::coverage(*bot, Coord(18, 30)), 0, 0, 0);
            TeamKnowledgeProbe::expect(TeamKnowledgeProbe::coverage(*bot, mobile.location), 200, 100, 1);
            require(completeDigest(game) == checkpoint && bot->dangerKnowledgeHonest && bot->dangerUpdated == dangerCycle,
                    "Observer restore changed the complete world or exact honest cache epoch");
        }
        const auto tail = continueSaved(game, queueID, reconID, botID);
        require(tail.animation == live.animation, "Native/observer save-to-continue structure animation diverged at a frame");
        if (observer) require(tail.world == live.world && tail.missions == live.missions,
                              "Save-to-continue diverged from uninterrupted complete-world/mission evolution");
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=live_save_continuation tail_cycles=1600 complete_world_and_missions_equal=1 native_observer_animation_equal_and_advanced=1 frozen_contacts=1 mixed_invalid_queue_dispatch=1 recon_moved=1");
}

void earlierSavesLoadUnclaimed() {
    // The second fixture is the committed 9854 fixture natively resaved by schema-2 writer 8e6e7346c8.
    for (const auto& [key, version] : {
        std::pair{"BALANCE_MISSION_KNOWLEDGE_OLD_SAVE", Uint32(9854)},
        std::pair{"BALANCE_MISSION_KNOWLEDGE_SCHEMA2_SAVE", Uint32(9925)}}) {
        const char* path = std::getenv(key);
        require(path && *path, "Missing retained genuine earlier mission/order save fixture");
        Fixture old{GameInitSettings(path)};
        auto& game = *old.game;
        require(game.getLoadedSavegameVersion() == version && !unitList.empty() && !structureList.empty(),
                "Earlier-save control is not its genuine native world");
        require(game.getQuantBotMissionAuthority().empty(), "Earlier Game load invented current/queued authority");
        int orders = 0;
        for (const auto* actor : unitList) {
            unclaimed(game, *actor);
            orders += actor->target.getObjectID() != NONE_ID || !actor->getOrderQueue().empty()
                || (actor->getDestination().isValid() && actor->getDestination() != actor->getLocation());
        }
        if (version < 9925) require(orders > 0, "Pre-9925 legacy control contains no real existing orders");
        require(game.getQuantBotKnowledge().empty(), "Earlier save fabricated enemy knowledge from hidden native objects");
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=earlier_save_unclaimed version=%u units=%zu existing_orders=%d",
                game.getLoadedSavegameVersion(), unitList.size(), orders);
    }
}


void largeArmyPerformance() {
    constexpr int perSide = 160, cycles = 512, samples = 6;
    struct Sample { double cpuMs; Uint64 digest; };
    const auto measure = [&](bool fog, bool enabled, int sample) {
        World world(fog, enabled);
        auto& game = *world.game;
        for (int i = 0; i < perSide; ++i) {
            auto* own = spawn(*world.own, Unit_Tank, Coord(4 + i % 16, 14 + i / 16));
            spawn(*world.enemy, Unit_Tank, Coord(43 + i % 16, 37 + i / 16));
            world.bot->doSetAttackMode(own, AREAGUARD);
        }
        world.bot->setRole(AIRole::Fighter);
        for (int i = 0; i < 64; ++i) game.updateGameState();
        const size_t count = unitList.size();
        require(count == 323, "Large-army fixture did not retain its 323 native units");
        const Uint32 first = game.getGameCycleCount();
        const auto begin = std::clock();
        for (int i = 0; i < cycles; ++i) game.updateGameState();
        const double cpuMs = 1000.0 * double(std::clock() - begin) / CLOCKS_PER_SEC;
        require(game.getGameCycleCount() == first + cycles,
                "Large-army fixed-step performance window stopped advancing");
        const auto& authority = game.getQuantBotMissionAuthority();
        const auto* view = game.getQuantBotKnowledge().find(world.own->getTeamID());
        if (fog && enabled) {
            require(view && view->candidates >= perSide && authority.missions.size() >= perSide,
                    "Large-army measurement did not exercise honest observations and authenticated native missions");
        } else {
            require(game.getQuantBotKnowledge().empty() && authority.empty(),
                    "Large-army flag-OFF/fog-OFF measurement acquired new authority/knowledge");
        }
        if (!fog || !enabled) {
            const auto before = completeDigest(game);
            Authority::IssuerScope query(game, world.bot->getPlayerID());
            world.defender->findClosestTargetForTeam(world.own->getTeamID());
            world.defender->findClosestTargetStructureForTeam(world.own->getTeamID());
            world.defender->findClosestTargetUnitForTeam(world.own->getTeamID());
            world.defender->findTargetForTeam(world.own->getTeamID());
            require(completeDigest(game) == before, "Disabled prospective queries mutated the complete active-match world");
        }
        const Uint64 digest = completeDigest(game);
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=large_army_performance fog=%d flag=%d sample=%d units=%zu cycles=%d cpu_ms=%.3f digest=%llu",
            int(fog), int(enabled), sample, count, cycles, cpuMs, static_cast<unsigned long long>(digest));
        return Sample{cpuMs, digest};
    };
    const auto fogOff = measure(false, false, -1);
    const auto fogOffHonest = measure(false, true, -1);
    require(fogOff.digest == fogOffHonest.digest,
            "Large-army fog-OFF complete-world simulation diverged with honesty enabled");
    std::array<double, samples> off{}, on{}, ratios{};
    Uint64 offDigest = 0, onDigest = 0;
    for (int sample = 0; sample < samples; ++sample) {
        Sample legacy{}, honest{};
        if (sample & 1) { honest = measure(true, true, sample); legacy = measure(true, false, sample); }
        else { legacy = measure(true, false, sample); honest = measure(true, true, sample); }
        if (sample == 0) { offDigest = legacy.digest; onDigest = honest.digest; }
        require(legacy.digest == offDigest && honest.digest == onDigest,
                "Fixed-step repeated performance samples changed the complete-world simulation");
        off[sample] = legacy.cpuMs; on[sample] = honest.cpuMs; ratios[sample] = honest.cpuMs / legacy.cpuMs;
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=large_army_performance_pair sample=%d order=%s fog_on_cpu_ms=%.3f/%.3f ratio=%.6f game_seconds=8.192",
            sample, sample & 1 ? "ON_OFF" : "OFF_ON", legacy.cpuMs, honest.cpuMs, ratios[sample]);
    }
    std::sort(off.begin(), off.end()); std::sort(on.begin(), on.end()); std::sort(ratios.begin(), ratios.end());
    const double median = (ratios[2] + ratios[3]) / 2;
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=large_army_performance_summary samples=%d off_median_ms=%.3f on_median_ms=%.3f paired_ratio_median=%.6f paired_ratio_range=%.6f/%.6f fog_off_digest_identical=1 timing_affects_simulation=0",
        samples, (off[2] + off[3]) / 2, (on[2] + on[3]) / 2, median, ratios.front(), ratios.back());
}


void palaceConstructorRegistration() {
    NativeWorld world(specializedInit("vanilla", HOUSE_FREMEN, false, true), HOUSE_FREMEN);
    auto& game = *world.game;
    auto* palace = dynamic_cast<Palace*>(place(*world.own, Structure_Palace, Coord(10, 30)));
    require(palace && palace->usesPalaceWorm(), "Constructor control did not activate the real Fremen worm rule");
    palace->specialWeaponTimer = 0; // Scenario charge; summon still follows the actual Command.
    Command(world.bot->getPlayerID(), CMD_PALACE_SPECIALWEAPON, palace->getObjectID()).executeCommand();
    auto* worm = Palace::findPalaceWorm(world.own);
    require(worm && worm->isActive() && worm->isPalaceWorm() && worm->getObjectID() != NONE_ID && !palace->isSpecialWeaponReady(),
            "Bot Palace Command did not register a native worm and consume its charge");
    auto& authority = game.getQuantBotMissionAuthority();
    require(!authority.find(NONE_ID) && !authority.queuedIssuers.count(NONE_ID), "Worm constructor persisted pre-registration NONE_ID authority");
    world.bot->doSetAttackMode(worm, HUNT);
    claimed(game, *worm, *world.bot);
    const Coord start = worm->getLocation();
    until(game, 15000, [&] { return worm->getLocation() != start; }, "Registered worm HUNT made no reachable-sand progress");
    for (const auto& [id, mission] : authority.missions)
        require(id != NONE_ID && game.getObjectManager().getObject(id), "Worm update left authority for an unregistered actor");
    require(!authority.queuedIssuers.count(NONE_ID), "Registered worm update created a pre-registration queued issuer");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=palace_constructor_registration native_summon=1 worm_moved=1 none_id_authority=0");
}

template<class Edit> GameInitSettings coopResume(const std::string& savedBytes, Edit edit) {
    IMemoryStream setup(savedBytes.data(), savedBytes.size());
    GameInitSettings::HouseInfoList houses;
    const auto saved = GameInitSettings::readSaveSetup(setup, houses);
    auto own = std::find_if(houses.begin(), houses.end(), [](const auto& h) { return h.houseID == HOUSE_HARKONNEN; });
    require(own != houses.end() && own->playerInfoList.size() == 2
        && own->playerInfoList.front().playerClass == HUMANPLAYERCLASS, "Native co-op checkpoint lost its real human-led partner roster");
    edit(*own);
    GameInitSettings init("mission-coop.dls", savedBytes, "Mission co-op resume");
    init.configureCoopSave(saved, houses); init.enableCoop(false, "Mission co-op resume");
    require(init.getGameType() == GameType::LoadCoop, "Origin regression did not enter the supported LoadCoop path");
    return init;
}

std::string saveGame(Game& game) {
    OMemoryStream out; out.open(); game.saveGame(out);
    return {out.getData(), out.getDataLength()};
}

void acceptedProductionOrigins() {
    std::string checkpoint, origins, idleCheckpoint;
    Uint32 factoryID, aiWorkerID, humanWorkerID;
    {
        NativeWorld world(specializedInit("vanilla", HOUSE_HARKONNEN, true), HOUSE_HARKONNEN);
        auto& game = *world.game;
        place(*world.own, Structure_WindTrap, Coord(8, 12));
        place(*world.own, Structure_WindTrap, Coord(11, 12));
        place(*world.own, Structure_Refinery, Coord(8, 15));
        auto* factory = static_cast<BuilderBase*>(place(*world.own, Structure_HeavyFactory, Coord(11, 8)));
        factoryID = factory->getObjectID();
        const auto* offer = factory->getBuildItem(Unit_Harvester);
        require(offer && world.own->hasPower() && world.own->getCredits() >= 2 * offer->price
            && factory->isActive() && factory->isAvailableToBuild(Unit_Harvester)
            && !factory->isUnitLimitReached(Unit_Harvester) && world.own->getNumItems(Unit_Harvester) == 0,
            "Native production proof lacks power, funds, tech/prerequisites, capacity or an empty worker baseline");
        world.bot->doProduceItem(factory, Unit_Harvester);
        execute(game, Command(humanFor(*world.own).getPlayerID(), CMD_BUILDER_PRODUCEITEM, factoryID, Unit_Harvester, 0));
        require(factory->getProductionQueueSize() == 2, "Real bot/Human purchase inputs did not both enter the native factory queue");
        const auto first = factory->getProductionQueue().begin(), second = std::next(first);
        require(first->origin.bot && first->origin.issuer == world.bot->getPlayerID()
            && !second->origin.bot && second->origin.issuer == humanFor(*world.own).getPlayerID(),
            "Accepted production entries lost their actual distinct controllers before completion");
        until(game, 2000, [&] { return factory->getProductionProgress() > 0; }, "Funded native factory never paid into its pending order");
        origins = authorityBytes(game);
        checkpoint = saveGame(game);
    }
    {
        NativeWorld resumed(coopResume(checkpoint, [](auto&) {}), HOUSE_HARKONNEN);
        auto& game = *resumed.game;
        auto* factory = dynamic_cast<BuilderBase*>(game.getObjectManager().getObject(factoryID));
        require(factory && factory->getProductionQueueSize() == 2 && authorityBytes(game) == origins,
                "Pending native factory save/load lost the mixed accepted production origins");
        until(game, 90000, [&] { return resumed.own->getNumItems(Unit_Harvester) == 1; },
              "Normal funded HeavyFactory completion never deployed its AI-bought worker");
        UnitBase* aiWorker = nullptr;
        for (auto* unit : unitList)
            if (unit->getOwner() == resumed.own && unit->getItemID() == Unit_Harvester) aiWorker = unit;
        require(aiWorker && aiWorker->isActive(), "AI-bought worker was not genuinely deployed");
        claimed(game, *aiWorker, *resumed.bot);
        until(game, 90000, [&] { return factory->getProductionQueueSize() == 0; },
              "Normal HeavyFactory completion never dispatched the Human-bought order");
        UnitBase* humanWorker = nullptr;
        for (auto* unit : unitList)
            if (unit != aiWorker && unit->getOwner() == resumed.own && unit->getItemID() == Unit_Harvester) humanWorker = unit;
        require(humanWorker && humanWorker->isActive(), "Human-bought worker was not genuinely deployed");
        unclaimed(game, *humanWorker);
        claimed(game, *aiWorker, *resumed.bot);
        aiWorkerID = aiWorker->getObjectID(); humanWorkerID = humanWorker->getObjectID();
        idleCheckpoint = saveGame(game); // No queued order or recorded rally remains.

        resumed.bot->doProduceItem(factory, Unit_Harvester);
        const Coord rally(17, 11);
        execute(game, Command(humanFor(*resumed.own).getPlayerID(), CMD_STRUCTURE_SETDEPLOYPOSITION,
            factoryID, Uint32(rally.x), Uint32(rally.y)));
        until(game, 90000, [&] { return factory->getProductionQueueSize() == 0; }, "Human-rallied native production never completed");
        UnitBase* rallied = nullptr;
        for (auto* unit : unitList)
            if (unit != aiWorker && unit != humanWorker && unit->getOwner() == resumed.own && unit->getItemID() == Unit_Harvester) rallied = unit;
        require(rallied && rallied->isActive() && rallied->getDestination() == rally,
                "Actual Human factory rally was not applied to the subsequently deployed worker");
        unclaimed(game, *rallied);
    }
    {
        NativeWorld resumed(coopResume(idleCheckpoint, [](auto&) {}), HOUSE_HARKONNEN);
        auto& game = *resumed.game;
        auto* factory = dynamic_cast<BuilderBase*>(game.getObjectManager().getObject(factoryID));
        require(factory && factory->getProductionQueueSize() == 0 && resumed.own->hasPower()
            && factory->isAvailableToBuild(Unit_Harvester) && !factory->isUnitLimitReached(Unit_Harvester),
            "Idle factory checkpoint lost its genuine native production eligibility");
        resumed.bot->doProduceItem(factory, Unit_Harvester);
        require(factory->getProductionQueueSize() == 1, "Later actual bot purchase did not enter the restored idle factory");
        until(game, 90000, [&] { return factory->getProductionQueueSize() == 0; },
              "Restored idle factory never completed its later bot purchase");
        UnitBase* worker = nullptr;
        for (auto* unit : unitList)
            if (unit->getOwner() == resumed.own && unit->getItemID() == Unit_Harvester
                && unit->getObjectID() != aiWorkerID && unit->getObjectID() != humanWorkerID) worker = unit;
        require(worker && worker->isActive(), "Later bot purchase did not deploy a real worker after the idle checkpoint");
        claimed(game, *worker, *resumed.bot);
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=accepted_production pending_save_load=1 idle_save_later_bot_purchase=1 funded_native_ai_worker_controlled=1 human_worker_unclaimed=1 human_rally_preserved=1");
}

void retiredPartnerOriginsOnLoad() {
    Uint32 actorID;
    std::string savedBytes, orders;
    UnitOrderQueue queue;
    {
        NativeWorld world(specializedInit("vanilla", HOUSE_HARKONNEN, true), HOUSE_HARKONNEN);
        auto& game = *world.game;
        auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
        actorID = actor->getObjectID();
        moveCommand(*world.bot, *actor, Coord(14, 18));
        queueMove(humanFor(*world.own), *actor, Coord(18, 18));
        queueMove(*world.bot, *actor, Coord(22, 18));
        claimed(game, *actor, *world.bot);
        queueOrigin(game, *actor, world.bot->getPlayerID(), {Authority::UnknownIssuer, world.bot->getPlayerID()});
        queue = actor->getOrderQueue(); orders = orderBytes(*actor); savedBytes = saveGame(game);
    }
    for (const bool replacement : {false, true}) {
        Fixture loaded(coopResume(savedBytes, [&](auto& own) {
            require(own.playerInfoList.back().playerClass == "qBotHard", "Retirement control did not save a real bot partner");
            own.playerInfoList.pop_back();
            if (replacement) own.addPlayerInfo({"Replacement human", HUMANPLAYERCLASS});
        }));
        auto& game = *loaded.game;
        auto* owner = game.getHouse(HOUSE_HARKONNEN);
        require(owner && owner->getPlayerList().size() == (replacement ? 2U : 1U), "Native load did not remove/replace the saved bot seat");
        for (const auto& player : owner->getPlayerList())
            require(dynamic_cast<HumanPlayer*>(player.get()), "Retired fixture retained an authoritative bot");
        auto* actor = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(actorID));
        require(actor && actor->getOrderQueue() == queue && orderBytes(*actor) == orders,
                "Retired origin changed the saved native orders or mixed queue positions");
        unclaimed(game, *actor);
        queueOrigin(game, *actor, Authority::UnknownIssuer, {Authority::UnknownIssuer, Authority::UnknownIssuer});
        for (const Coord front : {Coord(18, 18), Coord(22, 18)}) {
            until(game, 20000, [&] { return !actor->getOrderQueue().empty() && actor->getOrderQueue().front().pos == front; },
                  "Retired-origin queue failed actual completion/dispatch or skipped a preserved coordinate");
            unclaimed(game, *actor);
            if (front == Coord(18, 18)) queueOrigin(game, *actor, Authority::UnknownIssuer, {Authority::UnknownIssuer});
            else queueOrigin(game, *actor, Authority::UnknownIssuer, {});
        }
        require(actor->getX() >= 16 && actor->getDestination() == Coord(22, 18), "Retired queue dispatch made no physical progress");
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=retired_partner_queue removed_and_human_replaced=1 positions_preserved=1 native_dispatch=1");
}

void corruptAuthorityStillRejected() {
    World world(true, true);
    auto& game = *world.game;
    auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
    moveCommand(*world.bot, *actor, Coord(14, 18));
    const Mission original = claimed(game, *actor, *world.bot);
    const auto before = authorityBytes(game);
    Authority valid;
    IMemoryStream validInput(before.data(), before.size());
    valid.load(validInput, game);
    require(valid.find(actor->getObjectID()) && valid.find(actor->getObjectID())->issuer == world.bot->getPlayerID()
        && valid.stateHash() == game.getQuantBotMissionAuthority().stateHash(),
        "Healthy native current/queue authority failed the corruption fixture's positive load control");
    const auto rejected = [&](const std::string& bytes) {
        Authority isolated;
        IMemoryStream in(bytes.data(), bytes.size());
        bool failed = false;
        try { isolated.load(in, game); } catch (const std::exception&) { failed = true; }
        require(failed && authorityBytes(game) == before, "Corrupt/unknown authority record was accepted or mutated the real world");
    };
    for (const int invalid : {0, 1, 2}) {
        Authority malformed;
        Mission mission = original;
        if (invalid == 0) {
            int unknown = 0;
            while (unknown < Player::OBSERVER_PLAYER_ID && game.getPlayerByID(Uint8(unknown))) ++unknown;
            require(unknown < Player::OBSERVER_PLAYER_ID, "No unregistered issuer ID for corruption control");
            mission.issuer = unknown; // Never in the saved roster, unlike a legitimately retired partner.
        } else if (invalid == 1) mission.goal = Coord(999, 999);
        malformed.missions.emplace(invalid == 2 ? NONE_ID : actor->getObjectID(), mission);
        OMemoryStream out; out.open(); malformed.save(out);
        rejected({out.getData(), out.getDataLength()});
    }
    Authority malformed;
    auto& queue = malformed.queuedIssuers[actor->getObjectID()];
    queue.owner = actor->getOwner()->getHouseID(); queue.active = true;
    queue.activeIssuer = world.bot->getPlayerID(); queue.pending.push_back(world.bot->getPlayerID());
    // Two provenance entries for one real native order; use the actual writer,
    // without pinning an implementation schema/byte offset in this fixture.
    OMemoryStream out; out.open(); malformed.save(out);
    rejected({out.getData(), out.getDataLength()});
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=corrupt_unknown_records_still_rejected unknown_issuer=1 invalid_goal=1 none_actor=1 misaligned_queue=1");
}

void savedPendingInput(bool botInput) {
    std::string savedBytes;
    Uint32 actorID, targetID, hiddenID, cycle;
    Uint8 issuerID;
    {
        NativeWorld world(specializedInit("vanilla", HOUSE_HARKONNEN, true, false, botInput), HOUSE_HARKONNEN);
        auto& game = *world.game;
        const auto& partner = *world.own->getPlayerList().back();
        require(botInput ? dynamic_cast<const QuantBot*>(&partner) != nullptr : dynamic_cast<const HumanPlayer*>(&partner) != nullptr,
                "Pending input did not originate from the required actual controller type");
        issuerID = partner.getPlayerID();
        auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
        auto* hidden = place(*world.enemy, Structure_WindTrap, Coord(18, 16));
        auto* visible = spawn(*world.enemy, Unit_Tank, Coord(12, 18));
        require(!observes(*hidden, world.own->getTeamID()) && observes(*visible, world.own->getTeamID()),
                "Pending input lost its lawful visibility positive/negative controls");
        actorID = actor->getObjectID(); hiddenID = hidden->getObjectID();
        targetID = botInput ? visible->getObjectID() : hiddenID;
        cycle = game.getGameCycleCount() + 4;
        game.getCommandManager().addCommand(Command(issuerID, CMD_UNIT_ATTACKOBJECT, actorID, targetID), cycle);
        game.getCommandManager().addCommand(Command(issuerID, CMD_UNIT_QUEUEORDER, actorID, Uint32(UnitOrderType::Move), 14, 20), cycle + 1);
        require(actor->getAttackMode() == HOLD && actor->target.getObjectID() == NONE_ID, "Pending input executed before its real Game save");
        savedBytes = saveGame(game);
    }
    NativeWorld resumed(coopResume(savedBytes, [&](auto& own) {
        require(own.playerInfoList.back().playerClass == (botInput ? "qBotHard" : HUMANPLAYERCLASS),
                "Game save lost the actual issuing controller roster");
        own.playerInfoList.back() = {"Replacement bot", "qBotHard"};
    }), HOUSE_HARKONNEN);
    auto& game = *resumed.game;
    auto* actor = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(actorID));
    require(actor && resumed.bot->getPlayerID() == issuerID && game.getLoadedSavegameVersion() == SAVEGAMEVERSION
        && game.getCommandManager().commandsAt(cycle).size() == 1 && game.getCommandManager().commandsAt(cycle + 1).size() == 1,
        "LoadCoop did not preserve pending timeslots and the same-seat replacement");
    until(game, 1000, [&] { return game.getGameCycleCount() > cycle + 1; }, "Saved pending commands never reached native dispatch");
    require(actor->target.getObjectID() == targetID && actor->getOrderQueue().size() == 2
        && actor->getOrderQueue().front().targetID == targetID, "Restored object input/queued continuation did not execute");
    if (botInput) {
        claimed(game, *actor, *resumed.bot); queueOrigin(game, *actor, issuerID, {issuerID});
    } else {
        unclaimed(game, *actor);
        const auto before = bytes(*actor), authority = authorityBytes(game);
        execute(game, Command(issuerID, CMD_UNIT_ATTACKOBJECT, actorID, hiddenID));
        require(bytes(*actor) == before && authorityBytes(game) == authority, "Fresh bot input inherited the saved human input's same-PID permission");
    }
    const Coord start = actor->getLocation();
    moveCommand(*resumed.bot, *actor, Coord(14, 20));
    claimed(game, *actor, *resumed.bot);
    until(game, 5000, [&] { return actor->getLocation() != start; }, "New actual issuer failed physical takeover of the restored mission");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=saved_pending_origin bot_input=%d same_pid_replacement=1 native_dispatch=2 new_issuer_moved=1", int(botInput));
}

void networkAndReplayOrigins() {
    NativeWorld world(specializedInit("vanilla", HOUSE_HARKONNEN, true), HOUSE_HARKONNEN);
    auto& game = *world.game;
    auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
    auto* hidden = place(*world.enemy, Structure_WindTrap, Coord(18, 16));
    const Uint8 issuerID = world.bot->getPlayerID();
    const Uint32 cycle = game.getGameCycleCount();
    const Command original(issuerID, CMD_UNIT_ATTACKOBJECT, actor->getObjectID(), hidden->getObjectID());
    CommandManager localBot;
    localBot.addCommand(original, cycle); // Genuine trusted metadata, not test-created provenance.
    CommandList offered;
    offered.commandList.emplace_back(cycle, localBot.commandsAt(cycle));
    OMemoryStream wire; wire.open(); offered.save(wire);
    IMemoryStream wireInput(wire.getData(), wire.getDataLength());
    CommandList received(wireInput);
    require(bytes(original) == bytes(received.commandList.front().commands.front()) && wireInput.getRemainingLength() == 0,
            "Provenance changed the existing Command/CommandList network wire");
    auto& host = humanFor(*world.own);
    world.own->configureCoopPlayers({{host.getPlayername(), HUMANPLAYERCLASS}, {"Actual network human", HUMANPLAYERCLASS}});
    world.bot = nullptr;
    auto* human = dynamic_cast<HumanPlayer*>(world.own->getPlayerList().back().get());
    require(human && human->getPlayerID() == issuerID, "Network control did not actually replace its bot seat with a human");
    human->nextExpectedCommandsCycle = cycle;
    CommandManager network;
    const auto unchanged = bytes(*actor), authority = authorityBytes(game);
    network.addCommandList(human->getPlayername(), offered);
    network.executeCommands(cycle);
    require(human->nextExpectedCommandsCycle == cycle && bytes(*actor) == unchanged && authorityBytes(game) == authority,
            "Network acceptance trusted peer-supplied bot-origin metadata");
    auto recording = std::make_unique<OMemoryStream>(); recording->open();
    const auto* recorded = recording.get(); network.setStream(std::move(recording));
    network.addCommandList(human->getPlayername(), received); network.executeCommands(cycle);
    require(human->nextExpectedCommandsCycle == cycle + 1 && actor->target.getObjectID() == hidden->getObjectID(),
            "Actual human network input was rejected or inherited the wire source's bot origin");
    unclaimed(game, *actor);
    const std::string replay(recorded->getData(), recorded->getDataLength()), saved = bytes(network);
    require(!replay.empty(), "Accepted network input was not written to the actual replay stream");
    world.own->configureCoopPlayers({{host.getPlayername(), HUMANPLAYERCLASS}, {"Replay replacement bot", "qBotHard"}});
    auto* replacement = botFor(*world.own); TeamKnowledgeProbe::configure(*replacement, true);
    require(replacement->getPlayerID() == issuerID, "Replay control lost its same-seat replacement");
    for (const auto* body : {&saved, &replay}) {
        CommandManager restored;
        IMemoryStream input(body->data(), body->size()); restored.load(input);
        require(input.getRemainingLength() == 0 && bytes(restored) == saved, "Manager save and incremental replay disagree about accepted origin");
        execute(game, Command(host.getPlayerID(), CMD_UNIT_SETMODE, actor->getObjectID(), HOLD));
        restored.executeCommands(cycle);
        require(actor->target.getObjectID() == hidden->getObjectID(), "Restored human network/replay input became a fog-rejected bot input");
        unclaimed(game, *actor);
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=network_replay_origin unchanged_wire=1 forged_origin_rejected=1 human_replay_after_bot_replacement=1");
}

void legacyAndMalformedCommands() {
    World world(true, true);
    auto& game = *world.game;
    auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
    auto* hidden = place(*world.enemy, Structure_WindTrap, Coord(18, 16));
    const Uint32 cycle = game.getGameCycleCount();
    const Command ambiguous(world.bot->getPlayerID(), CMD_UNIT_ATTACKOBJECT, actor->getObjectID(), hidden->getObjectID());
    // Actual historical manager serializer, never a relabelled modern Game save.
    OMemoryStream legacy; legacy.open(); legacy.writeUint32(cycle); ambiguous.save(legacy);
    CommandManager restored;
    IMemoryStream input(legacy.getData(), legacy.getDataLength()); restored.load(input); restored.executeCommands(cycle);
    require(actor->target.getObjectID() == hidden->getObjectID(), "Legacy Unknown input was reclassified from its current bot seat");
    unclaimed(game, *actor);
    const auto upgraded = bytes(restored);
    CommandManager again;
    IMemoryStream upgradedInput(upgraded.data(), upgraded.size()); again.load(upgradedInput); again.executeCommands(cycle);
    unclaimed(game, *actor);
    const auto unchanged = bytes(*actor), authority = authorityBytes(game);
    for (int fault = 0; fault < 5; ++fault) {
        OMemoryStream malformed; malformed.open();
        malformed.writeUint32(std::numeric_limits<Uint32>::max());
        malformed.writeUint8(fault == 0 ? 255 : 2);
        if (fault != 1) {
            malformed.writeUint32(fault == 2 ? CommandValidation::kMaxReplayCycle + 1 : cycle);
            if (fault == 3) {
                malformed.writeUint8(world.bot->getPlayerID()); malformed.writeUint32(CMD_MAX); malformed.writeUint32(0);
            } else if (fault == 4) Command(world.bot->getPlayerID(), CMD_UNIT_MOVE2POS, actor->getObjectID()).save(malformed);
            else ambiguous.save(malformed);
        }
        CommandManager rejected;
        IMemoryStream bad(malformed.getData(), malformed.getDataLength()); rejected.load(bad); rejected.executeCommands(cycle);
        require(rejected.commandsAt(cycle).empty() && bytes(*actor) == unchanged && authorityBytes(game) == authority,
                "Malformed origin, truncated envelope, excessive cycle, unknown command or wrong arity reached native execution");
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=legacy_malformed_commands unknown_roundtrip=1 malformed_rejected=5");
}

void startingControllerOrigins() {
    for (int controllers = 0; controllers < 3; ++controllers) {
        require(!currentGame && ModManager::instance().setActiveMod("vanilla"),
            "Starting-control fixture could not activate vanilla");
        auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        options.fogOfWar = true; options.startWithExploredMap = false;
        options.researchLab = false; options.instantBuild = false;
        options.immortalHumanPlayer = false;
        auto map = TechProductionProbe::mapText(HOUSE_HARKONNEN);
        // Author visible supply: this tests control, not later no-information scouting.
        map[map.find("009=") + 4 + 10] = '~';
        map.erase(map.find("[STRUCTURES]"));
        map += "[STRUCTURES]\nID001=Atreides,Const Yard,256,3512\n"
            "ID002=Harkonnen,Refinery,256,780\n[UNITS]\n"
            "ID100=Harkonnen,MCV,256,520,64,Area Guard\n"
            "ID101=Harkonnen,Tank,256,1300,64,Area Guard\n";
        const bool aiOnly = controllers == 0;
        GameInitSettings init("starting-controller.ini", map, true, options);
        init.randomSeed = 42; init.setMultiplePlayersPerHouse(true);
        init.setHouseID(aiOnly ? HOUSE_ATREIDES : HOUSE_HARKONNEN);
        GameInitSettings::HouseInfo own(HOUSE_HARKONNEN, 1), enemy(HOUSE_ATREIDES, 2);
        if (controllers != 1) own.addPlayerInfo({"Starting controller", "qBotHard"});
        if (!aiOnly) own.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
        enemy.addPlayerInfo({aiOnly ? settings.general.playerName : "Passive opponent", HUMANPLAYERCLASS});
        init.addHouseInfo(own); init.addHouseInfo(enemy);
        NativeWorld world(init, HOUSE_HARKONNEN, false);
        require(!world.bot || world.bot->botConfig().force.fogHonestSightings,
            "Starting fixture did not load its real opt-in rules before setup");
        auto& game = *world.game;
        std::vector<Uint32> initial;
        UnitBase* tank = nullptr;
        int controlled = 0;
        for (const auto* unit : unitList) {
            if (unit->getOwner() != world.own) continue;
            initial.push_back(unit->getObjectID());
            if (unit->getItemID() == Unit_Tank) tank = const_cast<UnitBase*>(unit);
            const auto* mission = game.getQuantBotMissionAuthority().find(unit->getObjectID());
            if (world.bot && mission && mission->issuer == world.bot->getPlayerID()) ++controlled;
        }
        require(tank && world.own->getNumItems(Unit_MCV) == 1
            && world.own->getNumItems(Unit_Harvester) > 0
            && world.own->getNumItems(Structure_ConstructionYard) == 0,
            "Starting-control scene lost its real MCV/army/free-worker kit");
        const Coord tankStart = tank->getLocation();
        const Uint32 tankID = tank->getObjectID();
        if (world.bot) world.bot->setRole(AIRole::Both);
        advance(game, 120000);
        const auto* remainingTank = game.getObjectManager().getObject(tankID);
        const bool moved = remainingTank && remainingTank->getLocation() != tankStart;
        const bool deployed = world.own->getNumItems(Structure_ConstructionYard) > 0;
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=starting_controller controllers=%d initial_units=%zu controlled_at_setup=%d mcv_deployed=%d tank_moved=%d",
            controllers, initial.size(), controlled, int(deployed), int(moved));
        if (aiOnly) {
            require(controlled == int(initial.size()) && deployed && moved,
                "AI-only starting units lost genuine setup provenance or native control");
        } else {
            require(controlled == 0, "A human-controlled house was assigned bot setup origins");
            for (Uint32 id : initial) {
                const auto* mission = game.getQuantBotMissionAuthority().find(id);
                require(!mission || mission->issuer == QuantBotMissionAuthority::UnknownIssuer,
                    "A human house's starting unit received an invented controller origin");
            }
        }
    }
}

void run(const std::string& mode) {
    if (mode == "assert") {
        commandAcceptanceAndIsolation();
        acquiredCombatAndSecondary();
        hiddenLiveDeathEquivalence();
        airLocks();
        rapidAntiAir();
        emptyEnemyHuntProgress();
        patrolInsertionAndRotation();
        alliedRosterAndRelease();
        captureAtFire();
        persistentMissionRoundtrip();
        palaceConstructorRegistration();
        acceptedProductionOrigins();
        retiredPartnerOriginsOnLoad();
        corruptAuthorityStillRejected();
        earlierSavesLoadUnclaimed();
        savedPendingInput(false); savedPendingInput(true);
        networkAndReplayOrigins();
        legacyAndMalformedCommands();
    } else if (mode == "scope") largeArmyPerformance();
    else if (mode == "starting") startingControllerOrigins();
    else throw std::runtime_error("Unknown native mission-knowledge probe mode");
    SDL_Log("MISSION_KNOWLEDGE_PASS: mode=%s", mode.c_str());
}
} // namespace MissionKnowledgeProbe
