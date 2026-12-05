// Native mission provenance/knowledge assertions; included only by the campaign probe.
#include <Bullet.h>
#include <Explosion.h>
#include <players/QuantBotMissionAuthority.h>
#include <units/TankBase.h>
#include <units/Trooper.h>
#include <units/Ornithopter.h>
#include <structures/Palace.h>
#include <units/SandWorm.h>
#include <ctime>
#include <sstream>
#include <algorithm>
#include <array>
#include <tuple>

namespace MissionCommandProbe { void run(); }

namespace MissionKnowledgeProbe {
using FogHonestProbe::World;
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
using TeamKnowledgeProbe::LoadedGame;

void require(bool ok, const char* reason) {
    if (!ok) {
        SDL_Log("MISSION_KNOWLEDGE_FAIL: %s", reason);
        throw std::runtime_error(reason);
    }
}

template<class Predicate>
void until(Game& game, int milliseconds, Predicate done, const char* reason) {
    const Uint32 end = game.getGameCycleCount() + MILLI2CYCLES(milliseconds);
    while (!done() && game.getGameCycleCount() < end) game.updateGameState();
    require(done(), reason);
}

UnitBase* spawn(House& owner, Uint32 item, Coord at) {
    auto* unit = owner.createUnit(item);
    require(unit != nullptr, "Mission fixture could not create its native unit");
    unit->deploy(at);
    unit->doSetAttackMode(HOLD); // Scenario input, deliberately without an issuer.
    return unit;
}

HumanPlayer& humanFor(House& owner) {
    for (const auto& player : owner.getPlayerList())
        if (auto* human = dynamic_cast<HumanPlayer*>(player.get())) return *human;
    throw std::runtime_error("Mission fixture needs its registered human controller");
}

GameInitSettings specializedInit(const char* mod, HOUSETYPE own, bool humanFirst, bool worm = false) {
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
    ownSeat.addPlayerInfo({"Mission controller", "qBotHard"});
    if (!humanFirst) ownSeat.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
    init.addHouseInfo(enemySeat); init.addHouseInfo(ownSeat);
    return init;
}

struct NativeWorld {
    std::unique_ptr<Game> game;
    House *own, *enemy;
    QuantBot* bot;
    NativeWorld(const GameInitSettings& init, HOUSETYPE owner) {
        require(!currentGame, "Native mission worlds cannot share engine globals");
        game = std::make_unique<Game>(); currentGame = game.get();
        game->bReplay = true; game->initGame(init); game->bReplay = false;
        game->initializeGameLoop(); game->bPause = false;
        own = game->getHouse(owner);
        enemy = game->getHouse(owner == HOUSE_HARKONNEN ? HOUSE_ATREIDES : HOUSE_HARKONNEN);
        require(own && enemy, "Native mission fixture lost its real roster");
        bot = botFor(*own); TeamKnowledgeProbe::configure(*bot, true);
    }
    ~NativeWorld() {
        game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr;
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

using ObjectSnapshots = std::map<Uint32, std::string>;

std::string checkpointSummary(Game& game, ObjectSnapshots* objects = nullptr) {
    std::ostringstream summary;
    summary << "cycle=" << game.getGameCycleCount()
        << " deep=" << ProbeDigest::deep(game)
        << " state=" << GameStateDigest::describe(game.computeStateDigest())
        << " local_house=" << (pLocalHouse ? pLocalHouse->getHouseID() : -1)
        << " local_player=" << (pLocalPlayer ? int(pLocalPlayer->getPlayerID()) : -1)
        << " immortality=" << game.localHumanImmortalityApplies()
        << " game_type=" << int(game.getGameInitSettings().getGameType());
    const auto append = [&](const std::string& name, const auto& serialize, std::string* body = nullptr) {
        OMemoryStream bytes; bytes.open(); serialize(bytes);
        GameStateDigest::Hasher hash;
        for (size_t i = 0; i < bytes.getDataLength(); ++i)
            hash.mixUint8(static_cast<unsigned char>(bytes.getData()[i]));
        if (body) body->assign(bytes.getData(), bytes.getDataLength());
        summary << ' ' << name << '=' << hash.value();
    };
    append("map", [&](auto& out) { currentGameMap->save(out); });
    for (int h = 0; h < NUM_HOUSES; ++h) {
        if (const auto* house = game.getHouse(h)) {
            append("house" + std::to_string(h), [&](auto& out) { house->save(out); });
            summary << " house_ai" << h << '=' << house->isAI();
        }
    }
    append("objects", [&](auto& out) { game.getObjectManager().save(out); });
    game.getObjectManager().forEachObject([&](Uint32 id, const ObjectBase* object) {
        append("object" + std::to_string(id), [&](auto& out) { object->save(out); },
            objects ? &(*objects)[id] : nullptr);
        summary << " item" << id << '=' << object->getItemID();
        if (object->isAUnit()) {
            const auto* unit = static_cast<const UnitBase*>(object);
            append("unit_runtime" + std::to_string(id), [&](auto& out) { unit->saveObserverRuntime(out); });
            summary << " actor" << id << '=' << unit->getX() << ',' << unit->getY()
                << '/' << int(unit->getAttackMode()) << '/' << unit->target.getObjectID()
                << '/' << unit->getDestination().x << ',' << unit->getDestination().y;
        }
    });
    append("projectiles", [&](auto& out) {
        out.writeUint32(Uint32(bulletList.size()));
        for (const auto* bullet : bulletList) bullet->save(out);
        out.writeUint32(Uint32(game.getExplosionList().size()));
        for (const auto* explosion : game.getExplosionList()) explosion->save(out);
        out.writeUint32(game.nextDeviationEpisodeID);
    });
    append("commands", [&](auto& out) { game.getCommandManager().save(out); });
    append("knowledge", [&](auto& out) { out.writeString(ledgerBytes(game)); });
    append("authority", [&](auto& out) { out.writeString(authorityBytes(game)); });
    append("runtime", [&](auto& out) { out.writeString(game.saveObserverRuntime()); });
    return summary.str();
}

void acceptedAndRejected() {
    World world(true, true);
    auto& game = *world.game;
    auto& human = humanFor(*world.own);
    auto& authority = game.getQuantBotMissionAuthority();
    auto* hidden = place(*world.enemy, Structure_RocketTurret, Coord(18, 16));
    require(hidden->isVisible(world.own->getTeamID()) && !tileSeen(hidden->getLocation(), world.own->getTeamID()),
            "Human lock control needs a naturally object-visible but unexplored structure");
    Command(human.getPlayerID(), CMD_UNIT_ATTACKOBJECT, world.defender->getObjectID(), hidden->getObjectID()).executeCommand();
    require(world.defender->target.getObjectID() == hidden->getObjectID() && world.defender->wasForced(),
            "Actual human Command did not establish the explicit hidden-object order");
    unclaimed(game, *world.defender);
    const auto humanOrder = orderBytes(*world.defender);
    const auto before = authorityBytes(game);
    const auto leases = world.bot->manualUnitOrders;
    world.bot->doAttackObject(world.defender, world.defender, true); // Native self-target rejection.
    world.bot->doSetAttackMode(world.defender, static_cast<ATTACKMODE>(ATTACKMODE_MAX));
    Command(world.bot->getPlayerID(), CMD_UNIT_MOVE2POS, world.defender->getObjectID(), 12, 12, 2).executeCommand();
    world.bot->doMove2Pos(world.tracked, 12, 12, true); // Wrong owner, rejected by Player.
    require(orderBytes(*world.defender) == humanOrder && authorityBytes(game) == before
        && world.bot->manualUnitOrders == leases, "Rejected bot orders changed human locks, leases or provenance");
    unclaimed(game, *world.tracked);

    auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
    unclaimed(game, *actor);
    world.bot->doHuntToward(actor, 16, 18); // Real Player helper, no test-created issuer scope.
    require(claimed(game, *actor, *world.bot).goal == Coord(16, 18)
        && actor->getAttackMode() == HUNT, "Accepted bot Player order did not establish its coordinate mission");
    moveCommand(*world.bot, *actor, Coord(18, 18)); // The real Command path must agree with Player.
    claimed(game, *actor, *world.bot);
    queueOrigin(game, *actor, world.bot->getPlayerID(), {});
    const auto botOrder = orderBytes(*actor), botAuthority = authorityBytes(game);
    Command(human.getPlayerID(), CMD_UNIT_SETMODE, actor->getObjectID(), ATTACKMODE_MAX).executeCommand();
    Command(human.getPlayerID(), CMD_UNIT_MOVE2POS, actor->getObjectID(), 20, 18, 2).executeCommand();
    require(orderBytes(*actor) == botOrder && authorityBytes(game) == botAuthority,
            "Rejected human Command replaced an accepted bot's active authority/order");
    const Coord origin = actor->getLocation();
    until(game, 12000, [&] { return UnitOrderPolicy::tileDistance(origin, actor->getLocation()) >= 2; },
          "Accepted native bot movement made no physical progress");
    claimed(game, *actor, *world.bot);
    Command(human.getPlayerID(), CMD_UNIT_SETMODE, actor->getObjectID(), HOLD).executeCommand();
    require(actor->getAttackMode() == HOLD && actor->getOrderQueue().empty(),
            "Accepted human takeover did not execute the requested Hold/queue cancellation");
    unclaimed(game, *actor);
    require(!authority.queuedIssuers.count(actor->getObjectID()), "Human takeover retained an obsolete bot queue");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=accepted_player_command_rejections human_lock=preserved movement_tiles=2 takeover=human");
}

void prospectiveQueriesAndHumanIsolation() {
    World world(true, true);
    auto& game = *world.game;
    const int team = world.own->getTeamID();
    auto& human = humanFor(*world.own);
    auto* hiddenBuilding = place(*world.enemy, Structure_RocketTurret, Coord(17, 16));
    auto* hiddenUnit = spawn(*world.enemy, Unit_Tank, Coord(18, 16));
    auto* visibleBuilding = place(*world.enemy, Structure_WindTrap, Coord(31, 31));
    until(game, 2000, [&] { return observes(*world.tracked, team) && observes(*visibleBuilding, team); },
          "Prospective query positive controls were never naturally observed");
    require(!observes(*hiddenBuilding, team) && !observes(*hiddenUnit, team), "Prospective query hidden controls gained sight");
    Command(human.getPlayerID(), CMD_UNIT_SETMODE, world.defender->getObjectID(), AREAGUARD).executeCommand();
    Command(human.getPlayerID(), CMD_UNIT_ATTACKOBJECT, world.defender->getObjectID(), hiddenBuilding->getObjectID()).executeCommand();
    auto* old = spawn(*world.own, Unit_Quad, Coord(10, 14));
    old->doSetAttackMode(AREAGUARD);
    old->doAttackObject(hiddenBuilding, true); // A real pre-provenance command, issuer unknown.
    require(world.defender->target.getObjectID() == hiddenBuilding->getObjectID()
        && old->target.getObjectID() == hiddenBuilding->getObjectID(), "Human/old lock controls were not actually held");
    unclaimed(game, *world.defender); unclaimed(game, *old);
    const auto humanOrder = orderBytes(*world.defender), oldOrder = orderBytes(*old);
    const auto before = authorityBytes(game);
    const auto leases = world.bot->manualUnitOrders;
    {
        // This is a prospective bot decision, not an accepted order on either actor.
        Authority::IssuerScope query(game, world.bot->getPlayerID());
        require(game.getQuantBotMissionAuthority().scopes(game, *old, team), "Explicit pre-mission team query was not scoped");
        const auto* target = old->findClosestTargetForTeam(team);
        const auto* structure = old->findClosestTargetStructureForTeam(team);
        const auto* unit = old->findClosestTargetUnitForTeam(team);
        require(target && structure && unit && observes(*target, team) && observes(*structure, team) && observes(*unit, team),
                "Pre-mission team searches retained a hidden candidate or lost every visible positive control");
        require(structure == visibleBuilding && unit == world.tracked,
                "Closest pre-mission typed searches did not reject the nearer hidden building/mobile");
        const auto* local = old->findTargetForTeam(team);
        require(!local || observes(*local, team), "Virtual pre-mission ranged search bypassed the team filter");
        world.bot->knownEnemyKnowledge();
        require(orderBytes(*world.defender) == humanOrder && orderBytes(*old) == oldOrder
            && authorityBytes(game) == before && world.bot->manualUnitOrders == leases,
            "Read-only prospective query changed a human/UnknownIssuer lock or claimed the actor");
    }
    unclaimed(game, *world.defender); unclaimed(game, *old);
    advance(game, 256);
    require(world.defender->target.getObjectID() == hiddenBuilding->getObjectID()
        && old->target.getObjectID() == hiddenBuilding->getObjectID(),
        "Native early revalidation stripped human/UnknownIssuer hidden locks in the bot's house");
    unclaimed(game, *world.defender); unclaimed(game, *old);
    require(!world.bot->knownEnemyKnowledge().contacts.count(hiddenBuilding->getObjectID())
        && !world.bot->knownEnemyKnowledge().contacts.count(hiddenUnit->getObjectID()),
        "A human lock/prospective query laundered a hidden target into team observations");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=prospective_queries_human_unknown_isolation typed_searches=3 virtual_search=1");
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

struct HiddenTail {
    std::vector<std::string> legal;
    Coord lastSeen = Coord::Invalid();
    int moved = 0;
};

HiddenTail hiddenContinuation(bool death) {
    World world(true, true);
    auto& game = *world.game;
    const int team = world.own->getTeamID();
    auto* actor = spawn(*world.own, Unit_SiegeTank, Coord(1, 1));
    until(game, 2000, [&] { return observes(*world.tracked, team); }, "Held target was never naturally observed");
    world.bot->knownEnemyKnowledge();
    world.bot->doSetAttackMode(actor, HUNT);
    world.bot->doAttackObject(actor, world.tracked, true);
    const Uint32 id = world.tracked->getObjectID();
    require(actor->target.getObjectID() == id && claimed(game, *actor, *world.bot).target == id,
            "Accepted native attack did not establish the held visible target and provenance");
    TeamKnowledgeProbe::move(game, *world.scout, Coord(38, 30));
    until(game, 12000, [&] { return !observes(*world.tracked, team); }, "Held target did not naturally enter old fog");
    const Contact remembered = contact(world.bot->knownEnemyKnowledge(), id);
    require(!remembered.current, "Hidden continuation did not freeze its legitimate contact");
    TeamKnowledgeProbe::move(game, *world.tracked, Coord(18, 30));
    require(!observes(*world.tracked, team) && !tileSeen(Coord(18, 30), team), "Held target movement was not hidden");
    world.tracked->setHealth(world.tracked->getMaxHealth() / 2); // Hidden scenario damage, not an observation.
    if (death) { world.tracked->destroy(); world.tracked = nullptr; }
    HiddenTail tail;
    tail.lastSeen = remembered.location;
    const Coord start = actor->getLocation();
    const Uint32 end = game.getGameCycleCount() + MILLI2CYCLES(4000);
    while (game.getGameCycleCount() < end) {
        game.updateGameState();
        require(actor->target.getObjectID() == NONE_ID, "Hidden live/dead target retained a native object-following lock");
        const auto& mission = claimed(game, *actor, *world.bot);
        require(mission.lastSeen == remembered.location && mission.goal.isValid()
            && mission.goal != Coord(18, 30), "Hidden live position/death replaced lawful frozen coordinate/recon state");
        if (!death) require(!observes(*world.tracked, team), "Live/dead equivalence control was legitimately reacquired");
        frozen(world.bot->knownEnemyKnowledge(), remembered);
        tail.legal.push_back(legalState(game, *actor));
    }
    tail.moved = UnitOrderPolicy::tileDistance(start, actor->getLocation());
    require(tail.moved > 0, "Coordinate fallback existed only in metadata and made no native movement progress");
    return tail;
}

void hiddenLiveDeathEquivalence() {
    const auto live = hiddenContinuation(false), dead = hiddenContinuation(true);
    require(!live.legal.empty() && live.legal == dead.legal && live.lastSeen == dead.lastSeen,
            "Unseen-live and hidden-dead continuations produced different legal coordinate/recon trajectories");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=hidden_live_death_equivalence compared_cycles=%zu live_moved=%d dead_moved=%d",
            live.legal.size(), live.moved, dead.moved);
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
    const Uint32 stop = game.getGameCycleCount() + MILLI2CYCLES(4000);
    int shots = 0;
    while (world.tracked->getHealth().lround() >= health && game.getGameCycleCount() < stop) {
        const Sint32 before = aircraft->primaryWeaponTimer;
        game.updateGameState();
        shots += aircraft->primaryWeaponTimer > before;
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=aircraft_visible_native_damage_probe mode=%d shots=%d health=%d/%d target=%u seen=%d visible=%d permitted=%d can_attack=%d at=%d,%d destination=%d,%d angle=%d weapon_range=%d weapon_damage=%d",
        int(aircraft->getAttackMode()), shots, world.tracked->getHealth().lround(), health,
        aircraft->target.getObjectID(), int(observes(*world.tracked, team)),
        int(world.tracked->isVisible(team)), int(aircraft->allowsMissionTarget(*world.tracked)),
        int(aircraft->canAttack(world.tracked)), aircraft->getLocation().x, aircraft->getLocation().y,
        aircraft->getDestination().x, aircraft->getDestination().y,
        int(aircraft->getCurrentAttackAngle()), aircraft->getWeaponRange(),
        game.objectData.data[aircraft->getItemID()][aircraft->getProductionHouseID()].weapondamage);
    require(world.tracked->getHealth().lround() < health,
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

void mixedQueueAndRejectedPush() {
    World world(true, true);
    auto& game = *world.game;
    auto& human = humanFor(*world.own);
    auto& authority = game.getQuantBotMissionAuthority();
    const int botID = world.bot->getPlayerID();
    auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
    moveCommand(*world.bot, *actor, Coord(16, 18));
    queueMove(human, *actor, Coord(20, 18));
    Command(world.bot->getPlayerID(), CMD_UNIT_QUEUEORDER, actor->getObjectID(),
        Uint32(UnitOrderType::AttackObject), NONE_ID, 0).executeCommand(); // Accepted push, invalid at dispatch.
    queueMove(*world.bot, *actor, Coord(24, 18));
    claimed(game, *actor, *world.bot);
    queueOrigin(game, *actor, botID, {Authority::UnknownIssuer, botID, botID});
    until(game, 20000, [&] { return !actor->getOrderQueue().empty() && actor->getOrderQueue().front().pos == Coord(20, 18); },
          "Queued human order never dispatched after actual movement of the bot front");
    unclaimed(game, *actor);
    require(actor->getDestination() == Coord(20, 18) && actor->getX() >= 14, "Queued human takeover existed only in provenance metadata");
    queueOrigin(game, *actor, Authority::UnknownIssuer, {botID, botID});
    until(game, 20000, [&] { return !actor->getOrderQueue().empty() && actor->getOrderQueue().front().pos == Coord(24, 18); },
          "Invalid queued target was not removed before the following bot dispatch");
    claimed(game, *actor, *world.bot);
    require(actor->getOrderQueue().size() == 1 && actor->getDestination() == Coord(24, 18),
            "Invalid-entry removal shifted the native queue/next goal");
    queueOrigin(game, *actor, botID, {});

    auto* full = spawn(*world.own, Unit_MCV, Coord(10, 22));
    moveCommand(*world.bot, *full, Coord(16, 22));
    for (size_t i = 1; i < UnitOrderQueue::kMaxOrders; ++i)
        queueMove(i % 2 ? static_cast<const Player&>(human) : static_cast<const Player&>(*world.bot),
                  *full, Coord(20 + int(i), 22));
    require(full->getOrderQueue().size() == UnitOrderQueue::kMaxOrders, "Rejected-push fixture did not fill its real native queue");
    const auto before = authorityBytes(game), orders = orderBytes(*full);
    queueMove(human, *full, Coord(50, 22));
    patrol(human, *full, Coord(40, 25), true);
    require(authorityBytes(game) == before && orderBytes(*full) == orders,
            "Rejected full-queue push/insertion claimed the actor or shifted pending issuers");
    claimed(game, *full, *world.bot);

    auto* legacy = spawn(*world.own, Unit_Quad, Coord(10, 25));
    moveCommand(human, *legacy, Coord(16, 25));
    require(!authority.queuedIssuers.count(legacy->getObjectID()), "Fresh human queue acquired bot provenance");
    queueMove(*world.bot, *legacy, Coord(20, 25));
    unclaimed(game, *legacy);
    const auto& queued = authority.queuedIssuers.at(legacy->getObjectID());
    require(!queued.active && queued.pending == std::deque<int>{Authority::UnknownIssuer, botID},
            "Appending a bot order relabelled an already-running unknown/human front");
    until(game, 20000, [&] { return !legacy->getOrderQueue().empty() && legacy->getOrderQueue().front().pos == Coord(20, 25); },
          "Unknown front failed to complete before its actual new bot issuer");
    require(legacy->getX() >= 14 && legacy->getDestination() == Coord(20, 25), "Unknown-to-bot dispatch had no native movement effect");
    claimed(game, *legacy, *world.bot);
    queueOrigin(game, *legacy, botID, {});
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=mixed_queue_invalid_removal_rejected_push unknown_front=preserved human_dispatch=1 bot_dispatch=1 rejected_full_pushes=2");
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
    if (const auto* remaining = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(soldierID))) {
        const auto* structure = game.getObjectManager().getObject(siloID);
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=native_capture_diagnostic mode=%d target=%u at=%d,%d destination=%d,%d can_enter=%d structure_exists=%d health=%d seen=%d visible=%d",
            int(remaining->getAttackMode()), remaining->target.getObjectID(),
            remaining->getLocation().x, remaining->getLocation().y,
            remaining->getDestination().x, remaining->getDestination().y,
            int(remaining->canPass(captureAt.x, captureAt.y)), int(structure != nullptr),
            structure ? structure->getHealth().lround() : -1,
            structure ? int(observes(*structure, team)) : -1,
            structure ? int(structure->isVisible(team)) : -1);
    }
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

void repeatedObservationDoesNotExpand() {
    World world(true, true);
    auto& game = *world.game;
    const int team = world.own->getTeamID();
    auto* building = place(*world.enemy, Structure_WindTrap, Coord(31, 31));
    const Contact mobile = contact(world.bot->knownEnemyKnowledge(), world.tracked->getObjectID());
    const Contact structure = contact(world.bot->knownEnemyKnowledge(), building->getObjectID());
    require(mobile.current && structure.current, "Repeated-observation fixture had no legitimate mobile/building data");
    TeamKnowledgeProbe::move(game, *world.scout, Coord(38, 30));
    until(game, 12000, [&] { return !tileSeen(mobile.location, team) && !tileSeen(structure.location, team); },
          "Repeated-observation fixture did not naturally hide its contacts");
    TeamKnowledgeProbe::move(game, *world.tracked, Coord(18, 30));
    world.tracked->setHealth(world.tracked->getMaxHealth() / 2);
    building->destroy(); building = nullptr;
    auto* never = spawn(*world.enemy, Unit_Tank, Coord(18, 16));
    world.bot->knownEnemyKnowledge();
    const auto before = ledgerBytes(game);
    const auto orders = TeamKnowledgeProbe::humanOrders();
    const auto authority = authorityBytes(game);
    const auto& epoch = world.bot->knownEnemyKnowledge();
    const Uint32 candidates = epoch.candidates, seen = epoch.seen, rejected = epoch.rejected;
    for (int read = 0; read < 96; ++read) {
        const auto& view = world.bot->knownEnemyKnowledge();
        frozen(view, mobile); frozen(view, structure);
        require(!view.contacts.count(never->getObjectID()) && view.epoch == game.getGameCycleCount()
            && view.candidates == candidates && view.seen == seen && view.rejected == rejected,
            "Repeated same-epoch observations expanded contacts/candidate work or exposed hidden state");
        require(ledgerBytes(game) == before && authorityBytes(game) == authority
            && TeamKnowledgeProbe::humanOrders() == orders,
            "Repeated structural observation mutated private contact fields, orders or authority");
    }
    require(rejected > 0 && candidates > 0, "Repeated-observation fixture never visited a rejected native object");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=repeated_observation_structural_nonexpansion reads=96 hidden_death_hp_position=unchanged");
}

struct Continuation {
    std::vector<Uint64> world;
    std::vector<std::string> missions;
    std::string initial;
    std::vector<std::string> details;
    ObjectSnapshots initialObjects;
    std::vector<ObjectSnapshots> snapshots;
    std::vector<std::tuple<Uint32, int, int>> animationFrames;
    bool animationAdvanced = false;
    bool humanDispatched = false, botDispatched = false;
    int reconMoved = 0;
};

void reportContinuationDifference(const char* phase, const Continuation& expected, const Continuation& actual) {
    const auto firstDifference = [](const auto& a, const auto& b) {
        size_t i = 0;
        while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
        return i;
    };
    const size_t world = firstDifference(expected.world, actual.world);
    const size_t mission = firstDifference(expected.missions, actual.missions);
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=%s world_equal=%d missions_equal=%d first_world_sample=%zu first_mission_frame=%zu world_samples=%zu/%zu mission_frames=%zu/%zu",
        phase, int(expected.world == actual.world), int(expected.missions == actual.missions),
        world, mission, expected.world.size(), actual.world.size(), expected.missions.size(), actual.missions.size());
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=checkpoint_expected_initial %s", expected.initial.c_str());
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=checkpoint_actual_initial %s", actual.initial.c_str());
    if (world < expected.details.size())
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=checkpoint_expected_difference %s", expected.details[world].c_str());
    if (world < actual.details.size())
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=checkpoint_actual_difference %s", actual.details[world].c_str());
    const auto hexSpan = [](const std::string& bytes, size_t first) {
        constexpr char hex[] = "0123456789abcdef";
        const size_t from = std::min(bytes.size(), first > 8 ? first - 8 : 0);
        const size_t end = std::min(bytes.size(), first + 16);
        std::string result;
        result.reserve((end - from) * 2);
        for (size_t i = from; i < end; ++i) {
            const auto byte = static_cast<unsigned char>(bytes[i]);
            result += hex[byte >> 4]; result += hex[byte & 15];
        }
        return result;
    };
    const auto compareObjects = [&](const char* point, const ObjectSnapshots& a, const ObjectSnapshots& b) {
        for (const auto& [id, bytes] : a) {
            const auto found = b.find(id);
            if (found == b.end()) {
                SDL_Log("MISSION_KNOWLEDGE_CASE: phase=checkpoint_object_bytes point=%s id=%u missing=1", point, id);
                continue;
            }
            if (bytes == found->second) continue;
            const auto& actualBytes = found->second;
            const size_t first = firstDifference(bytes, actualBytes);
            SDL_Log("MISSION_KNOWLEDGE_CASE: phase=checkpoint_object_bytes point=%s id=%u bytes=%zu/%zu first_offset=%zu expected_span=%s actual_span=%s",
                point, id, bytes.size(), actualBytes.size(), first,
                hexSpan(bytes, first).c_str(), hexSpan(actualBytes, first).c_str());
        }
    };
    compareObjects("initial", expected.initialObjects, actual.initialObjects);
    if (world < expected.snapshots.size() && world < actual.snapshots.size())
        compareObjects("first_difference", expected.snapshots[world], actual.snapshots[world]);
}

Continuation continueSaved(Game& game, Uint32 queueID, Uint32 reconID, int botID) {
    auto* queue = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(queueID));
    auto* recon = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(reconID));
    require(queue && recon, "Mission continuation lost its native queued/recon actors");
    const Coord start = recon->getLocation();
    Continuation tail;
    tail.initial = checkpointSummary(game, &tail.initialObjects);
    std::map<Uint32, int> initialAnimation;
    for (const auto* structure : structureList)
        initialAnimation.emplace(structure->getObjectID(), structure->curAnimFrame);
    tail.animationFrames.reserve(1600 * structureList.size());
    for (int frame = 0; frame < 1600; ++frame) {
        game.updateGameState();
        for (const auto* structure : structureList) {
            tail.animationFrames.emplace_back(structure->getObjectID(), structure->curAnimFrame, structure->lastVisibleFrame);
            tail.animationAdvanced |= structure->curAnimFrame != initialAnimation.at(structure->getObjectID());
        }
        const auto& mission = claimed(game, *recon, *game.getPlayerByID(Uint8(botID)));
        require(mission.exploring && mission.goal.isValid() && mission.reconStep > 0
            && recon->target.getObjectID() == NONE_ID, "Continued recon lost its persisted public goal/cursor or acquired an impossible target");
        if (!queue->getOrderQueue().empty()) {
            const Coord front = queue->getOrderQueue().front().pos;
            if (front == Coord(18, 18)) { unclaimed(game, *queue); tail.humanDispatched = true; }
            if (front == Coord(22, 18)) { claimed(game, *queue, *game.getPlayerByID(Uint8(botID))); tail.botDispatched = true; }
        }
        tail.missions.push_back(legalState(game, *queue) + legalState(game, *recon) + authorityBytes(game));
        if (frame % 100 == 0 || frame == 1599) {
            tail.world.push_back(completeDigest(game));
            tail.snapshots.emplace_back();
            tail.details.push_back(checkpointSummary(game, &tail.snapshots.back()));
        }
    }
    tail.reconMoved = UnitOrderPolicy::tileDistance(start, recon->getLocation());
    require(tail.humanDispatched && tail.botDispatched && tail.reconMoved >= 2,
            "Saved mission continuation never exercised both actual issuers and real recon progress");
    require(tail.animationAdvanced, "Saved-continuation fixture never advanced a real structure animation");
    return tail;
}

void persistentMissionRoundtrip() {
    const std::string path = "mission-knowledge-roundtrip.dls";
    Uint32 queueID = NONE_ID, reconID = NONE_ID, heldID = NONE_ID, cycle = 0;
    int botID = -1;
    std::string savedAuthority, savedKnowledge, runtime, savedQueue, savedRecon, savedHeld;
    Continuation live;
    {
        World world(true, true);
        auto& game = *world.game;
        auto* queue = spawn(*world.own, Unit_Quad, Coord(10, 18));
        auto* recon = spawn(*world.own, Unit_MCV, Coord(10, 24));
        queueID = queue->getObjectID(); reconID = recon->getObjectID(); botID = world.bot->getPlayerID();
        moveCommand(*world.bot, *queue, Coord(14, 18));
        queueMove(humanFor(*world.own), *queue, Coord(18, 18));
        queueMove(*world.bot, *queue, Coord(22, 18));
        world.bot->doSetAttackMode(recon, HUNT); // A non-combat scout cannot acquire hostile object prey.
        auto* held = spawn(*world.own, Unit_SiegeTank, Coord(1, 1));
        heldID = held->getObjectID();
        world.bot->doSetAttackMode(held, AREAGUARD);
        world.bot->doAttackObject(held, world.tracked, true);
        until(game, 2000, [&] { const auto* m = game.getQuantBotMissionAuthority().find(reconID); return m && m->exploring; },
              "Roundtrip fixture never chose its native persistent recon goal/cursor");
        claimed(game, *queue, *world.bot);
        queueOrigin(game, *queue, botID, {Authority::UnknownIssuer, botID});
        require(claimed(game, *recon, *world.bot).reconStep > 0, "Recon checkpoint had no persisted scan progress");
        const auto& heldMission = claimed(game, *held, *world.bot);
        require(held->target.getObjectID() == world.tracked->getObjectID()
            && heldMission.target == world.tracked->getObjectID()
            && heldMission.lastSeen == world.tracked->getLocation(),
            "Roundtrip checkpoint did not contain a genuinely held current target/observation");
        savedAuthority = authorityBytes(game); savedKnowledge = ledgerBytes(game);
        savedQueue = legalState(game, *queue); savedRecon = legalState(game, *recon);
        savedHeld = legalState(game, *held);
        cycle = game.getGameCycleCount();
        require(game.saveGame(path), "Native Game save failed for current/queued/recon missions");
        runtime = game.saveObserverRuntime();
        require(authorityBytes(game) == savedAuthority && ledgerBytes(game) == savedKnowledge,
                "Taking Game/observer checkpoints changed mission authority or enemy knowledge");
        live = continueSaved(game, queueID, reconID, botID);
    }
    std::optional<Continuation> ordinary;
    for (const bool observer : {false, false, true}) {
        LoadedGame loaded(path);
        auto& game = *loaded.game;
        require(game.getLoadedSavegameVersion() == SAVEGAMEVERSION && game.getGameCycleCount() == cycle
            && authorityBytes(game) == savedAuthority && ledgerBytes(game) == savedKnowledge,
            "Native Game load lost current/queued origin or chosen recon goal/cursor");
        auto* bot = botFor(*game.getHouse(HOUSE_HARKONNEN));
        TeamKnowledgeProbe::configure(*bot, true);
        if (observer) game.loadObserverRuntime(runtime);
        auto* queue = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(queueID));
        auto* recon = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(reconID));
        auto* held = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(heldID));
        require(held && legalState(game, *held) == savedHeld,
                "Native Game/observer load lost the current held target, last-seen coordinates or observation time");
        require(queue && recon && legalState(game, *queue) == savedQueue && legalState(game, *recon) == savedRecon
            && authorityBytes(game) == savedAuthority && ledgerBytes(game) == savedKnowledge,
            "Restoring observer/native runtime changed accepted mission/queue/recon state");
        const auto tail = continueSaved(game, queueID, reconID, botID);
        require(tail.animationFrames == live.animationFrames,
                observer ? "Observer-restored structure animation differs from uninterrupted play"
                         : "Ordinary saved-game structure animation differs from uninterrupted play");
        if (observer) {
            if (tail.world != live.world || tail.missions != live.missions)
                reportContinuationDifference("live_observer_continuation_difference", live, tail);
            require(tail.world == live.world && tail.missions == live.missions,
                    "Game plus observer continuation diverged from the live complete-world/mission trajectory");
        } else if (ordinary) {
            if (tail.world != ordinary->world || tail.missions != ordinary->missions)
                reportContinuationDifference("ordinary_continuation_difference", *ordinary, tail);
            require(tail.world == ordinary->world && tail.missions == ordinary->missions,
                    "Repeated ordinary Game loads diverged in complete-world/mission continuation");
        } else ordinary = tail;
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=persistent_current_queue_recon_game_observer_roundtrip tail_cycles=1600 ordinary_loads=2 observer_loads=1 live_world_identity=1");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=saved_structure_animation_continuation compared_cycles=1600 ordinary_loads=2 observer_loads=1 native_animation_advanced=1");
}

void pre9925LoadsUnclaimed() {
    const char* path = std::getenv("BALANCE_MISSION_KNOWLEDGE_OLD_SAVE");
    require(path && *path, "Missing retained genuine pre-9925 mission/order save fixture");
    LoadedGame old(path);
    auto& game = *old.game;
    require(game.getLoadedSavegameVersion() == 9854 && game.getLoadedSavegameVersion() < 9925
        && !unitList.empty() && !structureList.empty(), "Legacy control is not the true pre-9925 native world");
    require(game.getQuantBotMissionAuthority().empty(), "Pre-9925 Game load invented current/queued authority");
    int orders = 0;
    for (const auto* actor : unitList) {
        unclaimed(game, *actor);
        orders += actor->target.getObjectID() != NONE_ID || !actor->getOrderQueue().empty()
            || (actor->getDestination().isValid() && actor->getDestination() != actor->getLocation());
    }
    require(orders > 0, "Pre-9925 legacy control contains no real existing orders");
    require(game.getQuantBotKnowledge().empty(), "Pre-9925 save fabricated enemy knowledge from hidden native objects");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=true_pre9925_save_unclaimed version=%u units=%zu existing_orders=%d",
            game.getLoadedSavegameVersion(), unitList.size(), orders);
}

std::vector<Uint64> shortMatch(bool fog, bool honest, bool prospective) {
    World world(fog, honest);
    auto& game = *world.game;
    world.bot->setRole(AIRole::Both); // Ordinary active production/army updates, not a paused query fixture.
    spawn(*world.own, Unit_Tank, Coord(27, 29));
    spawn(*world.own, Unit_Tank, Coord(27, 30));
    spawn(*world.own, Unit_Tank, Coord(27, 31));
    const Uint32 victim = world.tracked->getObjectID();
    const int health = world.tracked->getHealth().lround();
    bool damage = false, progress = false;
    const Coord start = world.defender->getLocation();
    std::vector<Uint64> hashes;
    const Uint32 end = game.getGameCycleCount() + MILLI2CYCLES(30000);
    while (game.getGameCycleCount() < end) {
        game.updateGameState();
        const auto* target = game.getObjectManager().getObject(victim);
        damage |= !target || target->getHealth().lround() < health;
        progress |= world.defender->getLocation() != start;
        require(game.getQuantBotMissionAuthority().empty() && game.getQuantBotKnowledge().empty(),
                "Flag-OFF/fog-OFF real match acquired new ledger or mission/queue authority");
        if (prospective && game.getGameCycleCount() % 64 == 0) {
            const auto before = authorityBytes(game), orders = orderBytes(*world.defender);
            Authority::IssuerScope query(game, world.bot->getPlayerID());
            world.defender->findClosestTargetForTeam(world.own->getTeamID());
            world.defender->findClosestTargetStructureForTeam(world.own->getTeamID());
            world.defender->findClosestTargetUnitForTeam(world.own->getTeamID());
            world.defender->findTargetForTeam(world.own->getTeamID());
            require(authorityBytes(game) == before && orderBytes(*world.defender) == orders,
                    "Disabled prospective queries mutated native orders or authority");
        }
        if (game.getGameCycleCount() % 250 == 0) hashes.push_back(completeDigest(game));
    }
    require(damage, "Short real-match compatibility control never caused actual combat damage");
    require(progress || world.own->getNumStructures() > 1 || world.own->getNumUnits() > 5,
            "Short compatibility match never produced/moved real bot assets");
    hashes.push_back(completeDigest(game));
    return hashes;
}

void largeArmyPerformance() {
    constexpr int perSide = 160, cycles = 512, samples = 6;
    struct Sample { double cpuMs; Uint64 digest; };
    const auto measure = [&](bool fog, bool enabled, int sample, bool profile = false) {
        World world(fog, enabled);
        auto& game = *world.game;
        for (int i = 0; i < perSide; ++i) {
            auto* own = spawn(*world.own, Unit_Tank, Coord(4 + i % 16, 14 + i / 16));
            spawn(*world.enemy, Unit_Tank, Coord(43 + i % 16, 37 + i / 16));
            world.bot->doSetAttackMode(own, AREAGUARD);
        }
        world.bot->setRole(AIRole::Fighter);
        if (profile) game.frameTiming.unitPhases = true;
        for (int i = 0; i < 64; ++i) game.updateGameState();
        const size_t count = unitList.size();
        require(count >= 2 * perSide, "Large-army performance fixture did not retain a few hundred native units");
        if (profile) {
            size_t calls = 0;
            const auto begin = std::clock();
            for (int repeat = 0; repeat < 128; ++repeat)
                for (auto* unit : unitList)
                    if (unit->target.getObjectID() == NONE_ID) { unit->revalidateMissionTarget(); ++calls; }
            const double cpuMs = 1000.0 * double(std::clock() - begin) / CLOCKS_PER_SEC;
            SDL_Log("MISSION_KNOWLEDGE_CASE: phase=large_army_targetless_guard_profile flag=%d calls=%zu cpu_ms=%.3f",
                int(enabled), calls, cpuMs);
        }
        const double unitsBefore = game.frameTiming.unitsMs, targetBefore = game.frameTiming.unitTargetingMs;
        const double aiBefore = game.frameTiming.aiMs, structuresBefore = game.frameTiming.structuresMs;
        const double pathBefore = game.frameTiming.pathfindingMs;
        const auto searchStatsBefore = ObjectBase::targetSearchStats;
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
        const Uint64 digest = completeDigest(game);
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=large_army_performance fog=%d flag=%d sample=%d profile=%d units_start=%zu units_end=%zu cycles=%d cpu_ms=%.3f cpu_us_per_cycle=%.3f missions=%zu known_candidates=%u digest=%llu clock=std_clock unit_phase_timing=%d",
            int(fog), int(enabled), sample, int(profile), count, unitList.size(), cycles, cpuMs, cpuMs * 1000.0 / cycles,
            authority.missions.size(), view ? view->candidates : 0, static_cast<unsigned long long>(digest),
            int(game.frameTiming.unitPhases));
        SDL_Log("MISSION_KNOWLEDGE_CASE: phase=large_army_target_search_profile fog=%d flag=%d sample=%d searches=%llu cells=%llu candidates=%llu",
            int(fog), int(enabled), sample,
            static_cast<unsigned long long>(ObjectBase::targetSearchStats.searches - searchStatsBefore.searches),
            static_cast<unsigned long long>(ObjectBase::targetSearchStats.cellsVisited - searchStatsBefore.cellsVisited),
            static_cast<unsigned long long>(ObjectBase::targetSearchStats.candidatesTested - searchStatsBefore.candidatesTested));
        if (profile)
            SDL_Log("MISSION_KNOWLEDGE_CASE: phase=large_army_native_phase_profile flag=%d units_ms=%.3f targeting_ms=%.3f ai_ms=%.3f structures_ms=%.3f paths_ms=%.3f timer=SDL_wall",
                int(enabled), game.frameTiming.unitsMs - unitsBefore, game.frameTiming.unitTargetingMs - targetBefore,
                game.frameTiming.aiMs - aiBefore, game.frameTiming.structuresMs - structuresBefore,
                game.frameTiming.pathfindingMs - pathBefore);
        return Sample{cpuMs, digest};
    };
    const auto fogOff = measure(false, false, -1);
    const auto fogOffHonest = measure(false, true, -1);
    require(fogOff.digest == fogOffHonest.digest,
            "Large-army fog-OFF complete-world simulation diverged with honesty enabled");
    measure(true, false, -2, true);
    measure(true, true, -2, true);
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
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=large_army_performance_summary samples=%d off_median_ms=%.3f on_median_ms=%.3f paired_ratio_median=%.6f paired_ratio_range=%.6f/%.6f within_ten_percent=%d fog_off_digest_identical=1 timing_affects_simulation=0 exclusive_lease=0",
        samples, (off[2] + off[3]) / 2, (on[2] + on[3]) / 2, median, ratios.front(), ratios.back(), int(median <= 1.10));
}

void scope() {
    prospectiveQueriesAndHumanIsolation();
    repeatedObservationDoesNotExpand();
    const auto flagOff = shortMatch(true, false, false);
    const auto flagOffQueries = shortMatch(true, false, true);
    require(!flagOff.empty() && flagOff == flagOffQueries,
            "Flag-OFF active-match complete-world digest changed through the new prospective query scope");
    const auto fogOff = shortMatch(false, false, true);
    const auto fogOffHonest = shortMatch(false, true, true);
    require(!fogOff.empty() && fogOff == fogOffHonest,
            "Fog-OFF active-match complete-world digest changed with FogHonestSightings enabled");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=disabled_actual_matches_complete_world_identity game_seconds=30 flag_off_samples=%zu fog_off_samples=%zu new_ledger_authority=0",
            flagOff.size(), fogOff.size());
    largeArmyPerformance();
}

HiddenTail takeoverHiddenContinuation(bool death) {
    World world(true, true);
    auto& game = *world.game;
    const int team = world.own->getTeamID();
    auto* actor = spawn(*world.own, Unit_SiegeTank, Coord(1, 1));
    const Uint32 targetID = world.tracked->getObjectID();
    until(game, 2000, [&] { return observes(*world.tracked, team); }, "Old forced takeover target was never seen legitimately");
    world.bot->knownEnemyKnowledge();
    actor->doSetAttackMode(AREAGUARD);
    actor->doAttackObject(world.tracked, true); // An old, unclaimed forced order.
    unclaimed(game, *actor);
    TeamKnowledgeProbe::move(game, *world.scout, Coord(38, 30));
    until(game, 12000, [&] { return !observes(*world.tracked, team); }, "Old forced takeover target did not naturally fog");
    const Contact remembered = contact(world.bot->knownEnemyKnowledge(), targetID);
    TeamKnowledgeProbe::move(game, *world.tracked, Coord(18, 30));
    require(actor->target.getObjectID() == targetID && actor->wasForced()
        && !observes(*world.tracked, team), "Old forced hidden takeover control lost its raw held ID before acceptance");
    unclaimed(game, *actor);
    if (death) { world.tracked->destroy(); world.tracked = nullptr; }
    // In particular, never call actor.getTarget() between hidden death and this
    // actual accepted issuer change: that would erase the very raw-ID regression.
    require(actor->target.getObjectID() == targetID, "Hidden native destruction prematurely erased the old raw target ID");
    world.bot->doSetAttackMode(actor, HUNT);
    claimed(game, *actor, *world.bot);
    HiddenTail tail;
    tail.lastSeen = remembered.location;
    const Coord start = actor->getLocation();
    for (int frame = 0; frame < 192; ++frame) {
        game.updateGameState();
        require(actor->target.getObjectID() == NONE_ID, "Bot takeover kept following an old hidden live/dead forced ID");
        const auto& mission = claimed(game, *actor, *world.bot);
        require(mission.goal.isValid() && mission.goal != Coord(18, 30),
                "Bot takeover replaced legitimate old coordinates with hidden live position/death data");
        if (!death) require(!observes(*world.tracked, team), "Old takeover live/dead control was legitimately reacquired");
        frozen(world.bot->knownEnemyKnowledge(), remembered);
        tail.legal.push_back(legalState(game, *actor));
    }
    tail.moved = UnitOrderPolicy::tileDistance(start, actor->getLocation());
    require(tail.moved > 0, "Accepted old-order takeover made no native coordinate/recon progress");
    return tail;
}

void takeoverPreservesHiddenRawIDEquivalence() {
    const auto live = takeoverHiddenContinuation(false), dead = takeoverHiddenContinuation(true);
    require(!live.legal.empty() && live.legal == dead.legal && live.lastSeen == dead.lastSeen,
            "Accepted takeover of old forced hidden live/dead IDs chose different legal order/recon state");
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=old_forced_hidden_raw_id_takeover_equivalence compared_cycles=%zu live_moved=%d dead_moved=%d",
            live.legal.size(), live.moved, dead.moved);
}

void palaceConstructorRoundtrip() {
    const std::string path = "mission-palace-constructor.dls";
    Uint32 wormID = NONE_ID;
    std::string savedAuthority, runtime, expected;
    {
        NativeWorld world(specializedInit("vanilla", HOUSE_FREMEN, false, true), HOUSE_FREMEN);
        auto& game = *world.game;
        auto* palace = dynamic_cast<Palace*>(place(*world.own, Structure_Palace, Coord(10, 30)));
        require(palace && palace->usesPalaceWorm(), "Palace constructor regression did not enable the real Fremen worm rule");
        palace->specialWeaponTimer = 0; // Scenario charge; activation still follows the actual Command.
        Command(world.bot->getPlayerID(), CMD_PALACE_SPECIALWEAPON, palace->getObjectID()).executeCommand();
        auto* worm = Palace::findPalaceWorm(world.own);
        require(worm && worm->isActive() && worm->isPalaceWorm()
            && worm->getObjectID() != NONE_ID && !palace->isSpecialWeaponReady(),
            "Actual bot Palace Command did not create/register a native worm and consume its charge");
        wormID = worm->getObjectID();
        auto& authority = game.getQuantBotMissionAuthority();
        require(!authority.find(NONE_ID) && !authority.queuedIssuers.count(NONE_ID),
                "Pre-registration worm attack-mode constructor persisted a NONE_ID mission/queue");
        world.bot->doSetAttackMode(worm, HUNT);
        claimed(game, *worm, *world.bot);
        const Coord start = worm->getLocation();
        until(game, 15000, [&] { return worm->getLocation() != start; },
              "Registered Palace worm's accepted native HUNT mission made no reachable-sand progress");
        require(!authority.find(NONE_ID), "Palace worm's real update recreated the invalid pre-registration authority");
        for (const auto& entry : authority.missions)
            require(entry.first != NONE_ID && game.getObjectManager().getObject(entry.first),
                    "Palace constructor left a mission for an unregistered actor");
        savedAuthority = authorityBytes(game);
        require(game.saveGame(path), "Real Game save failed after native bot Palace worm construction");
        runtime = game.saveObserverRuntime();
        game.updateGameState();
        expected = legalState(game, *worm);
    }
    for (const bool observer : {false, true}) {
        LoadedGame loaded(path);
        auto& game = *loaded.game;
        require(authorityBytes(game) == savedAuthority && !game.getQuantBotMissionAuthority().find(NONE_ID),
                "Palace constructor authority did not survive a valid native save load");
        auto* bot = botFor(*game.getHouse(HOUSE_FREMEN));
        TeamKnowledgeProbe::configure(*bot, true);
        if (observer) game.loadObserverRuntime(runtime);
        auto* worm = dynamic_cast<Sandworm*>(game.getObjectManager().getObject(wormID));
        require(worm && worm->isPalaceWorm(), "Palace constructor roundtrip lost the actual registered worm");
        claimed(game, *worm, *bot);
        game.updateGameState();
        require(!game.getQuantBotMissionAuthority().find(NONE_ID),
                "Loaded Palace worm produced invalid NONE_ID mission authority");
        if (observer) require(legalState(game, *worm) == expected, "Palace worm Game+observer continuation changed its legal mission/progress");
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=palace_worm_constructor_registration_roundtrip native_summon=1 worm_moved=1 none_id_missions=0 ordinary_load=1 observer_load=1");
}

void retiredPartnerOriginsOnLoad() {
    const std::string path = "mission-partner-roster.dls";
    Uint32 actorID = NONE_ID, reconID = NONE_ID;
    int botID = -1;
    UnitOrderQueue savedQueue;
    std::string savedOrder, savedReconOrder;
    {
        NativeWorld world(specializedInit("vanilla", HOUSE_HARKONNEN, true), HOUSE_HARKONNEN);
        auto& game = *world.game;
        auto& human = humanFor(*world.own);
        require(dynamic_cast<HumanPlayer*>(world.own->getPlayerList().front().get()),
                "Supported co-op load regression needs the saved human-led bot-partner roster");
        botID = world.bot->getPlayerID();
        auto* actor = spawn(*world.own, Unit_Quad, Coord(10, 18));
        auto* recon = spawn(*world.own, Unit_MCV, Coord(10, 24));
        actorID = actor->getObjectID(); reconID = recon->getObjectID();
        moveCommand(*world.bot, *actor, Coord(14, 18));
        queueMove(human, *actor, Coord(18, 18));
        queueMove(*world.bot, *actor, Coord(22, 18));
        world.bot->doSetAttackMode(recon, HUNT);
        until(game, 2000, [&] { const auto* m = game.getQuantBotMissionAuthority().find(reconID); return m && m->exploring; },
              "Retired-partner checkpoint never established the saved bot's real recon mission");
        claimed(game, *actor, *world.bot); claimed(game, *recon, *world.bot);
        queueOrigin(game, *actor, botID, {Authority::UnknownIssuer, botID});
        savedQueue = actor->getOrderQueue(); savedOrder = orderBytes(*actor); savedReconOrder = orderBytes(*recon);
        require(game.saveGame(path), "Could not save the real mixed-issuer bot-partner checkpoint");
    }
    std::ifstream file(path, std::ios::binary);
    require(bool(file), "Could not reopen the native bot-partner checkpoint");
    const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    for (const bool replacement : {false, true}) {
        IMemoryStream setup(bytes.data(), bytes.size());
        GameInitSettings::HouseInfoList houses;
        const auto saved = GameInitSettings::readSaveSetup(setup, houses);
        auto own = std::find_if(houses.begin(), houses.end(), [](const auto& h) { return h.houseID == HOUSE_HARKONNEN; });
        require(own != houses.end() && own->playerInfoList.size() == 2
            && own->playerInfoList.front().playerClass == HUMANPLAYERCLASS,
            "Saved native bot-partner setup lost its actual human-led roster");
        own->playerInfoList.pop_back();
        if (replacement) own->addPlayerInfo({"Replacement human partner", HUMANPLAYERCLASS});
        GameInitSettings init(path, bytes, "Mission knowledge co-op resume");
        init.configureCoopSave(saved, houses);
        init.enableCoop(false, "Mission knowledge co-op resume");
        require(init.getGameType() == GameType::LoadCoop, "Partner retirement did not enter the supported co-op load path");
        auto game = std::make_unique<Game>(); currentGame = game.get();
        struct Cleanup {
            std::unique_ptr<Game>& game;
            ~Cleanup() { game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr; }
        } cleanup{game};
        game->bReplay = true; game->initGame(init); game->bReplay = false;
        game->initializeGameLoop(); game->bPause = false;
        auto* owner = game->getHouse(HOUSE_HARKONNEN);
        require(owner && owner->getPlayerList().size() == (replacement ? 2U : 1U),
                "Supported native load did not actually remove/replace its saved bot partner");
        for (const auto& player : owner->getPlayerList())
            require(dynamic_cast<HumanPlayer*>(player.get()) != nullptr, "Retirement fixture still has a bot origin to authorize old missions");
        auto* actor = dynamic_cast<UnitBase*>(game->getObjectManager().getObject(actorID));
        auto* recon = dynamic_cast<UnitBase*>(game->getObjectManager().getObject(reconID));
        require(actor && recon && actor->getOrderQueue() == savedQueue
            && orderBytes(*actor) == savedOrder && orderBytes(*recon) == savedReconOrder,
            "Retiring a missing/replaced bot origin changed saved native orders or mixed queue positions");
        unclaimed(*game, *actor); unclaimed(*game, *recon);
        queueOrigin(*game, *actor, Authority::UnknownIssuer, {Authority::UnknownIssuer, Authority::UnknownIssuer});
        if (replacement) {
            const auto* current = game->getPlayerByID(Uint8(botID));
            require(!current || dynamic_cast<const HumanPlayer*>(current),
                    "Saved bot player ID still resolves to an authoritative bot after human replacement");
        }
        until(*game, 20000, [&] { return !actor->getOrderQueue().empty() && actor->getOrderQueue().front().pos == Coord(18, 18); },
              "Retired-origin front failed native physical completion before the queued human order");
        unclaimed(*game, *actor);
        queueOrigin(*game, *actor, Authority::UnknownIssuer, {Authority::UnknownIssuer});
        until(*game, 20000, [&] { return !actor->getOrderQueue().empty() && actor->getOrderQueue().front().pos == Coord(22, 18); },
              "Retired queued bot slot shifted/skipped its lawful native position");
        require(actor->getX() >= 16 && actor->getDestination() == Coord(22, 18),
                "Retired bot queue slot did not dispatch its actual preserved coordinate order");
        unclaimed(*game, *actor);
        queueOrigin(*game, *actor, Authority::UnknownIssuer, {});
    }
    SDL_Log("MISSION_KNOWLEDGE_CASE: phase=supported_load_removed_replaced_partner_origin_retired removed_load=1 human_replaced_load=1 mixed_positions_preserved=1 actual_dispatches=3");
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

void run(const std::string& mode) {
    if (mode == "assert") {
        acceptedAndRejected();
        acquiredCombatAndSecondary();
        hiddenLiveDeathEquivalence();
        takeoverPreservesHiddenRawIDEquivalence();
        airLocks();
        rapidAntiAir();
        emptyEnemyHuntProgress();
        mixedQueueAndRejectedPush();
        patrolInsertionAndRotation();
        alliedRosterAndRelease();
        persistentMissionRoundtrip();
        palaceConstructorRoundtrip();
        retiredPartnerOriginsOnLoad();
        corruptAuthorityStillRejected();
        pre9925LoadsUnclaimed();
        MissionCommandProbe::run();
    } else if (mode == "scope") {
        scope();
    } else throw std::runtime_error("Unknown native mission-knowledge probe mode");
    SDL_Log("MISSION_KNOWLEDGE_PASS: mode=%s", mode.c_str());
}
} // namespace MissionKnowledgeProbe
