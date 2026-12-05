#include <players/QuantBotMissionAuthority.h>

#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <ObjectBase.h>
#include <Tile.h>
#include <Network/GameStateDigest.h>
#include <globals.h>
#include <misc/InputStream.h>
#include <misc/OutputStream.h>
#include <players/ForceConcentrationPolicy.h>
#include <players/QuantBot.h>
#include <players/QuantBotKnowledge.h>
#include <units/UnitBase.h>

#include <limits>
#include <stdexcept>
#include <utility>

namespace {

constexpr Uint32 kMaxActors = 65536;
constexpr Uint32 kMemoryCycles = Uint32(MILLI2CYCLES(ForceConcentrationPolicy::kSightingMemoryMs));

bool validStoredIssuer(int issuer) {
    // House::addPlayer uses a one-based index in the low nibble of a registered controller ID.
    return issuer >= 0 && issuer < Player::OBSERVER_PLAYER_ID
        && (issuer & 0xF) != 0 && (issuer >> 4) < NUM_HOUSES;
}

const Player* registeredIssuer(const Game& game, int issuer) {
    return issuer >= 0 && issuer < Player::OBSERVER_PLAYER_ID
        ? game.getPlayerByID(Uint8(issuer)) : nullptr;
}

bool mayIssue(const Game& game, int issuer, const ObjectBase& actor) {
    const auto* player = registeredIssuer(game, issuer);
    return player && player->getHouse() && actor.getOwner()
        && game.canPlayerControlHouse(player->getHouse(), actor.getOwner());
}

bool matchesOwner(const QuantBotMissionAuthority::Mission& mission, const ObjectBase& actor) {
    return actor.getOwner() && mission.owner == actor.getOwner()->getHouseID();
}

bool allowsCurrentTarget(const ObjectBase& target, int team) {
    return (target.getOwner() && target.getOwner()->getTeamID() == team)
        || QuantBotKnowledge::currentlyObserves(target, *currentGameMap, team);
}

bool sameMission(const QuantBotMissionAuthority::Mission& a, const QuantBotMissionAuthority::Mission& b) {
    return a.issuer == b.issuer && a.owner == b.owner && a.target == b.target && a.goal == b.goal
        && a.lastSeen == b.lastSeen && a.observed == b.observed && a.goalSince == b.goalSince
        && a.reconStep == b.reconStep && a.exploring == b.exploring;
}

bool visibleTile(const Map& map, Coord at, int team) {
    return map.tileExists(at) && map.getTile(at)->isExploredByTeam(team)
        && !map.getTile(at)->isFoggedByTeam(team);
}

bool validStoredCoord(const Map& map, Coord at) {
    return at == Coord::Invalid() || map.tileExists(at);
}

} // namespace

QuantBotMissionAuthority::HumanOrderScope::HumanOrderScope(Game& game, bool active)
    : authority(game.getQuantBotMissionAuthority()), previous(authority.currentHumanOrder) {
    authority.currentHumanOrder = active;
}

QuantBotMissionAuthority::HumanOrderScope::~HumanOrderScope() {
    authority.currentHumanOrder = previous;
}

QuantBotMissionAuthority::IssuerScope::IssuerScope(Game& game, int issuer)
    : authority(&game.getQuantBotMissionAuthority()), previous(authority->currentIssuer) {
    authority->currentIssuer = issuer;
}

QuantBotMissionAuthority::IssuerScope::IssuerScope(IssuerScope&& other) noexcept
    : authority(other.authority), previous(other.previous) {
    other.authority = nullptr;
}

QuantBotMissionAuthority::IssuerScope::~IssuerScope() {
    if (authority) authority->currentIssuer = previous;
}

QuantBotMissionAuthority::TargetQueryScope::TargetQueryScope(Game& game, const ObjectBase& actor, int explicitTeam)
    : authority(game.getQuantBotMissionAuthority()), previous(authority.currentQuery),
      actor(&actor), owner(actor.getOwner()), issuer(authority.currentIssuer), revision(authority.change),
      explicitTeam(explicitTeam), implicitScoped(authority.scopes(game, actor)),
      explicitScoped(explicitTeam < 0 ? implicitScoped : authority.scopes(game, actor, explicitTeam)) {
    authority.currentQuery = this;
}

QuantBotMissionAuthority::TargetQueryScope::~TargetQueryScope() {
    authority.currentQuery = previous;
}

const QuantBot* QuantBotMissionAuthority::enabledIssuer(Game& game, int issuer) const {
    if (!game.getGameInitSettings().getGameOptions().fogOfWar) return nullptr;
    const auto* bot = dynamic_cast<const QuantBot*>(registeredIssuer(game, issuer));
    return bot && bot->botConfig().force.fogHonestSightings ? bot : nullptr;
}

int QuantBotMissionAuthority::issuerFor(Game& game, const ObjectBase& actor) const {
    if (currentIssuer == UnknownIssuer) return UnknownIssuer;
    if (currentIssuer != NoScope && mayIssue(game, currentIssuer, actor)) return currentIssuer;
    // A callback on another actor's stack is not a takeover of this actor.
    const auto* mission = find(actor.getObjectID());
    return mission && matchesOwner(*mission, actor) ? mission->issuer : UnknownIssuer;
}

bool QuantBotMissionAuthority::scopes(Game& game, const ObjectBase& actor, int explicitTeam) const {
    if (!game.getGameInitSettings().getGameOptions().fogOfWar || currentIssuer == UnknownIssuer
        || (currentIssuer == NoScope && missions.empty())) return false;
    // Virtual canAttack() calls re-enter this gate after the query's candidate filter.
    // A takeover, owner change or mission mutation invalidates the lexical resolution.
    if (currentQuery && currentQuery->actor == &actor && currentQuery->owner == actor.getOwner()
        && currentQuery->issuer == currentIssuer && currentQuery->revision == change) {
        if (explicitTeam < 0) return currentQuery->implicitScoped;
        if (explicitTeam == currentQuery->explicitTeam) return currentQuery->explicitScoped;
    }
    if (explicitTeam >= 0) {
        const auto* bot = enabledIssuer(game, currentIssuer);
        if (bot && bot->getHouse() && bot->getHouse()->getTeamID() == explicitTeam) return true;
    }
    const int issuer = issuerFor(game, actor);
    const auto* bot = enabledIssuer(game, issuer);
    return bot && mayIssue(game, issuer, actor)
        && (explicitTeam < 0 || bot->getHouse()->getTeamID() == explicitTeam);
}

bool QuantBotMissionAuthority::controls(Game& game, const ObjectBase& actor) const {
    return scopes(game, actor);
}

bool QuantBotMissionAuthority::allowsTarget(Game& game, const ObjectBase& actor,
                                           const ObjectBase& target, int explicitTeam) const {
    const auto* owner = actor.getOwner();
    const int team = explicitTeam >= 0 ? explicitTeam : owner ? owner->getTeamID() : -1;
    // Friendly roster reads are public, so they need no issuer/mission lookup at all.
    if (target.getOwner() && target.getOwner()->getTeamID() == team) return true;
    return !scopes(game, actor, explicitTeam)
        || QuantBotKnowledge::currentlyObserves(target, *currentGameMap, team);
}

const QuantBotMissionAuthority::Mission* QuantBotMissionAuthority::find(Uint32 actor) const {
    const auto found = missions.find(actor);
    return found == missions.end() ? nullptr : &found->second;
}

void QuantBotMissionAuthority::noteAcceptedHumanOrder(const ObjectBase& actor) {
    if (!currentHumanOrder || currentIssuer != UnknownIssuer) return;
    if (const auto* unit = dynamic_cast<const UnitBase*>(&actor))
        for (const auto& player : unit->getOwner()->getPlayerList())
            if (auto* bot = dynamic_cast<QuantBot*>(player.get())) bot->onHumanUnitOrder(unit->getObjectID());
}

void QuantBotMissionAuthority::accepted(Game& game, ObjectBase& actor) {
    // Native resumes/retaliation cannot claim a legacy order or replace its actual issuer.
    if (currentIssuer == NoScope) return;
    if (currentIssuer != UnknownIssuer && !mayIssue(game, currentIssuer, actor)) return;
    const Uint32 id = actor.getObjectID();
    if (id == NONE_ID || game.getObjectManager().getObject(id) != &actor) return;
    noteAcceptedHumanOrder(actor);
    if (!enabledIssuer(game, currentIssuer)) {
        if (missions.erase(id)) ++change;
        return;
    }

    Mission next;
    next.issuer = currentIssuer;
    next.owner = actor.getOwner()->getHouseID();
    next.goalSince = game.getGameCycleCount();
    if (currentGameMap->tileExists(actor.getDestination())) next.goal = actor.getDestination();
    if (const auto* target = game.getObjectManager().getObject(actor.target.getObjectID());
        target && allowsCurrentTarget(*target, actor.getOwner()->getTeamID())) {
        next.target = target->getObjectID();
        next.lastSeen = target->getLocation();
        next.observed = game.getGameCycleCount();
    }
    const auto found = missions.find(id);
    if (found == missions.end()) {
        missions.emplace(id, next);
        ++change;
    } else if (!sameMission(found->second, next)) {
        found->second = next;
        ++change;
    }
}

void QuantBotMissionAuthority::rememberTarget(Game& game, const ObjectBase& actor, const ObjectBase& target) {
    const auto found = missions.find(actor.getObjectID());
    if (found == missions.end() || !matchesOwner(found->second, actor)) return;
    const int issuer = issuerFor(game, actor);
    if (found->second.issuer != issuer || !enabledIssuer(game, issuer) || !mayIssue(game, issuer, actor)
        || !allowsCurrentTarget(target, actor.getOwner()->getTeamID())) return;
    auto& mission = found->second;
    const Uint32 now = game.getGameCycleCount();
    const Coord at = target.getLocation();
    if (mission.target != target.getObjectID() || mission.lastSeen != at || mission.observed != now
        || mission.exploring) {
        mission.target = target.getObjectID();
        mission.lastSeen = at;
        mission.observed = now;
        mission.exploring = false;
        ++change;
    }
}

Coord QuantBotMissionAuthority::fallbackGoal(Game& game, const ObjectBase& actor, Uint32 target) {
    if (!controls(game, actor)) return Coord::Invalid();
    const Map& map = *currentGameMap;
    const Coord location = actor.getLocation();
    if (!map.tileExists(location)) return Coord::Invalid();
    const bool worm = actor.getItemID() == Unit_Sandworm || actor.getItemID() == Unit_TameSandworm;
    const bool vehicle = actor.isAGroundUnit() && !actor.isInfantry() && !worm;
    const int vehicleRegion = vehicle ? map.vehicleTerrainRegion(location) : 0;
    const Uint32 sandRegion = worm ? map.getTile(location)->getSandRegion() : NONE_ID;
    const auto terrainReachable = [&](Coord at) {
        if (!map.tileExists(at)) return false;
        if (worm) return !map.getTile(at)->isRock() && map.getTile(at)->getSandRegion() == sandRegion;
        return !vehicle || (vehicleRegion != 0 && map.vehicleTerrainRegion(at) == vehicleRegion);
    };
    const int team = actor.getOwner()->getTeamID();
    const Uint32 now = game.getGameCycleCount();
    const auto* view = game.getQuantBotKnowledge().find(team);
    const auto found = missions.find(actor.getObjectID());
    Mission* mission = found != missions.end() && matchesOwner(found->second, actor)
        && found->second.issuer == issuerFor(game, actor) ? &found->second : nullptr;
    const Coord previous = mission ? mission->goal : Coord::Invalid();
    const auto reached = [&](Coord at) {
        return UnitOrderPolicy::tileDistance(location, at) <= UnitOrderPolicy::kArrivalRadiusTiles;
    };
    const bool failed = mission && map.tileExists(previous) && !reached(previous)
        && (!terrainReachable(previous) || now - mission->goalSince > kMemoryCycles
            || (mission->goalSince != now && actor.getDestination() != previous
                && (actor.getDestination().isInvalid() || actor.getDestination() == location)));
    const auto memoryGoal = [&](Coord at) {
        return terrainReachable(at) && !reached(at) && !visibleTile(map, at, team)
            && (!failed || at != previous);
    };
    const auto choose = [&](Coord goal, bool exploring) {
        if (mission && (mission->goal != goal || mission->exploring != exploring)) {
            mission->goal = goal;
            mission->goalSince = now;
            mission->exploring = exploring;
            ++change;
        }
        return goal;
    };

    // Continue a real walk, but never pin Hunt to a reached/observed-empty memory site or a
    // route the engine has abandoned. The age bound also releases an indefinitely failed route.
    if (target == NONE_ID && mission && map.tileExists(previous) && !reached(previous) && !failed
        && (mission->exploring || !visibleTile(map, previous, team))) return previous;

    if (target != NONE_ID || !mission || !mission->exploring) {
        const Uint32 remembered = target != NONE_ID ? target : mission ? mission->target : NONE_ID;
        if (view && remembered != NONE_ID) {
            const auto contact = view->contacts.find(remembered);
            if (contact != view->contacts.end() && QuantBotKnowledge::hostile(contact->second, game, team)
                && (contact->second.structure || QuantBotKnowledge::recent(contact->second, now))
                && memoryGoal(contact->second.location)) return choose(contact->second.location, false);
        }
        if (mission && (target == NONE_ID || target == mission->target)
            && now - mission->observed <= kMemoryCycles && memoryGoal(mission->lastSeen))
            return choose(mission->lastSeen, false);
    }

    if (view && !failed) {
        Coord closest = Coord::Invalid();
        int distance = std::numeric_limits<int>::max();
        for (const auto& [id, contact] : view->contacts) {
            if (!contact.structure || !QuantBotKnowledge::hostile(contact, game, team)
                || !memoryGoal(contact.location)) continue;
            const int candidateDistance = UnitOrderPolicy::tileDistance(location, contact.location);
            if (candidateDistance < distance) {
                distance = candidateDistance;
                closest = contact.location;
            }
        }
        if (closest.isValid()) return choose(closest, false);
    }

    // Patrol public map coordinates, not a live-sight snapshot that would change when an
    // unsaved cache is rebuilt. Only terrain connectivity is inspected; occupants never choose
    // the waypoint. Persist the chosen goal and cursor, so a resumed mission explores identically.
    const Uint32 step = mission ? mission->reconStep : 0;
    const Uint64 area = Uint64(map.getSizeX()) * Uint64(map.getSizeY());
    const Uint64 start = (Uint64(actor.getObjectID()) * 2654435761U + step) % area;
    Coord goal = Coord::Invalid();
    Coord near = location;
    int nearDistance = 0;
    Uint32 nextStep = step;
    for (Uint64 offset = 0; offset < area; ++offset) {
        const Uint64 index = (start + offset) % area;
        nextStep = step + Uint32(offset + 1);
        const Coord at(int(index % map.getSizeX()), int(index / map.getSizeX()));
        if (!terrainReachable(at)) continue;
        const int distance = UnitOrderPolicy::tileDistance(location, at);
        if (distance > nearDistance) {
            near = at;
            nearDistance = distance;
        }
        if (distance > UnitOrderPolicy::kArrivalRadiusTiles && (!failed || at != previous)) {
            goal = at;
            break;
        }
    }
    // A tiny terrain component may have no tile beyond the arrival radius; use its farthest
    // reachable tile rather than an invalid goal. A one-tile component cannot support movement.
    if (goal.isInvalid()) goal = near;
    if (mission) {
        mission->reconStep = nextStep;
        ++change;
    }
    return choose(goal, true);
}

void QuantBotMissionAuthority::queued(Game& game, const UnitBase& actor, std::size_t sizeAfterPush) {
    queueInserted(game, actor, sizeAfterPush - 1, sizeAfterPush);
}

void QuantBotMissionAuthority::queueInserted(Game& game, const UnitBase& actor,
                                            std::size_t index, std::size_t sizeAfterPush) {
    if (sizeAfterPush == 0 || sizeAfterPush > UnitOrderQueue::kMaxOrders || index >= sizeAfterPush)
        throw std::logic_error("Invalid QuantBot queue insertion");
    const Uint32 id = actor.getObjectID();
    if (id == NONE_ID || game.getObjectManager().getObject(id) != &actor) return;
    noteAcceptedHumanOrder(actor);
    auto found = queuedIssuers.find(id);
    const auto* mission = find(id);
    if (found == queuedIssuers.end() && !(mission && matchesOwner(*mission, actor)) && !controls(game, actor))
        return; // Fresh legacy OFF/human queues do not acquire persistent provenance.
    if (found != queuedIssuers.end() && found->second.owner != actor.getOwner()->getHouseID()) {
        queuedIssuers.erase(found);
        ++change;
        found = queuedIssuers.end();
    }
    if (found == queuedIssuers.end()) {
        found = queuedIssuers.emplace(id, Queue{}).first;
        found->second.owner = actor.getOwner()->getHouseID();
    }
    auto& queue = found->second;
    const std::size_t active = queue.active ? 1 : 0;
    if (index < active || sizeAfterPush - 1 < active
        || queue.pending.size() > sizeAfterPush - 1 - active)
        throw std::logic_error("Misaligned QuantBot queued origins");
    // Previously existing entries without metadata are real unknown issuers, never the house's bot.
    queue.pending.resize(sizeAfterPush - 1 - active, UnknownIssuer);
    const int issuer = issuerFor(game, actor);
    // Human/unclaimed queue positions must never become AI orders if that seat is replaced later.
    queue.pending.insert(queue.pending.begin() + (index - active),
        dynamic_cast<const QuantBot*>(registeredIssuer(game, issuer)) ? issuer : UnknownIssuer);
    ++change;
}

QuantBotMissionAuthority::IssuerScope QuantBotMissionAuthority::dispatchQueued(Game& game, const UnitBase& actor) {
    const auto found = queuedIssuers.find(actor.getObjectID());
    if (found == queuedIssuers.end()) return IssuerScope(game, UnknownIssuer);
    auto& queue = found->second;
    if (queue.owner != actor.getOwner()->getHouseID()) {
        clearQueued(actor.getObjectID());
        return IssuerScope(game, UnknownIssuer);
    }
    if (!queue.active) {
        if (queue.pending.empty()) throw std::logic_error("Missing QuantBot queued origin");
        queue.activeIssuer = queue.pending.front();
        queue.pending.pop_front();
        queue.active = true;
        ++change;
    }
    return IssuerScope(game, queue.activeIssuer);
}

void QuantBotMissionAuthority::queueAdvanced(Game&, const UnitBase& actor, bool patrol) {
    const auto found = queuedIssuers.find(actor.getObjectID());
    if (found == queuedIssuers.end()) return;
    auto& queue = found->second;
    int completed = queue.activeIssuer;
    if (!queue.active) {
        // A legacy front may already be dispatched when metadata is first needed for an append.
        if (queue.pending.empty()) throw std::logic_error("Missing QuantBot completed origin");
        completed = queue.pending.front();
        queue.pending.pop_front();
    }
    queue.active = false;
    queue.activeIssuer = UnknownIssuer;
    if (patrol) queue.pending.push_back(completed);
    if (queue.pending.size() != actor.getOrderQueue().size())
        throw std::logic_error("Misaligned QuantBot advanced origins");
    if (queue.pending.empty()) queuedIssuers.erase(found);
    ++change;
}

void QuantBotMissionAuthority::clearQueued(Uint32 actor) {
    if (queuedIssuers.erase(actor)) ++change;
}

void QuantBotMissionAuthority::release(Uint32 actor) {
    const bool mission = missions.erase(actor) != 0;
    const bool queue = queuedIssuers.erase(actor) != 0;
    if (mission || queue) ++change;
}

void QuantBotMissionAuthority::clear() {
    if (!empty()) ++change;
    missions.clear();
    queuedIssuers.clear();
    currentIssuer = NoScope;
}

bool QuantBotMissionAuthority::empty() const {
    return missions.empty() && queuedIssuers.empty();
}

Uint64 QuantBotMissionAuthority::revision() const {
    return change;
}

Uint64 QuantBotMissionAuthority::stateHash() const {
    if (hashedChange == change) return hashValue;
    GameStateDigest::Hasher digest;
    digest.mixUint32(Uint32(missions.size()));
    for (const auto& [id, mission] : missions) {
        digest.mixUint32(id);
        digest.mixInt32(mission.issuer);
        digest.mixInt32(mission.owner);
        digest.mixUint32(mission.target);
        digest.mixInt32(mission.goal.x); digest.mixInt32(mission.goal.y);
        digest.mixInt32(mission.lastSeen.x); digest.mixInt32(mission.lastSeen.y);
        digest.mixUint32(mission.observed);
        digest.mixUint32(mission.goalSince);
        digest.mixUint32(mission.reconStep);
        digest.mixUint8(mission.exploring);
    }
    digest.mixUint32(Uint32(queuedIssuers.size()));
    for (const auto& [id, queue] : queuedIssuers) {
        digest.mixUint32(id);
        digest.mixInt32(queue.owner);
        digest.mixUint8(queue.active);
        digest.mixInt32(queue.activeIssuer);
        digest.mixUint32(Uint32(queue.pending.size()));
        for (const int issuer : queue.pending) digest.mixInt32(issuer);
    }
    hashValue = digest.value();
    hashedChange = change;
    return hashValue;
}

void QuantBotMissionAuthority::save(OutputStream& stream) const {
    stream.writeUint32(2); // Positive queued issuers are authenticated QuantBots; human positions are unclaimed.
    stream.writeUint64(change);
    stream.writeUint32(Uint32(missions.size()));
    for (const auto& [id, mission] : missions) {
        stream.writeUint32(id);
        stream.writeSint32(mission.issuer);
        stream.writeSint32(mission.owner);
        stream.writeUint32(mission.target);
        stream.writeSint32(mission.goal.x); stream.writeSint32(mission.goal.y);
        stream.writeSint32(mission.lastSeen.x); stream.writeSint32(mission.lastSeen.y);
        stream.writeUint32(mission.observed);
        stream.writeUint32(mission.goalSince);
        stream.writeUint32(mission.reconStep);
        stream.writeBool(mission.exploring);
    }
    stream.writeUint32(Uint32(queuedIssuers.size()));
    for (const auto& [id, queue] : queuedIssuers) {
        stream.writeUint32(id);
        stream.writeSint32(queue.owner);
        stream.writeBool(queue.active);
        stream.writeSint32(queue.activeIssuer);
        stream.writeUint32(Uint32(queue.pending.size()));
        for (const int issuer : queue.pending) stream.writeSint32(issuer);
    }
}

void QuantBotMissionAuthority::load(InputStream& stream, Game& game) {
    clear();
    const Uint32 schema = stream.readUint32();
    if (schema != 1 && schema != 2) throw std::runtime_error("Unsupported QuantBot mission schema");
    const Uint64 savedChange = stream.readUint64();
    const Map& map = *currentGameMap;
    const Uint32 missionCount = stream.readUint32();
    if (missionCount > kMaxActors) throw std::runtime_error("Invalid QuantBot mission count");
    stream.requireReadableElements(missionCount, 45);
    bool reconciled = false;
    for (Uint32 i = 0; i < missionCount; ++i) {
        const Uint32 id = stream.readUint32();
        Mission mission;
        mission.issuer = stream.readSint32();
        mission.owner = stream.readSint32();
        mission.target = stream.readUint32();
        mission.goal.x = stream.readSint32(); mission.goal.y = stream.readSint32();
        mission.lastSeen.x = stream.readSint32(); mission.lastSeen.y = stream.readSint32();
        mission.observed = stream.readUint32();
        mission.goalSince = stream.readUint32();
        mission.reconStep = stream.readUint32();
        mission.exploring = stream.readBool();
        const auto* actor = game.getObjectManager().getObject(id);
        if (id == NONE_ID || !actor || (!actor->isAUnit() && !actor->isAStructure())
            || mission.owner < 0 || mission.owner >= NUM_HOUSES || !matchesOwner(mission, *actor)
            || !validStoredIssuer(mission.issuer)
            || !validStoredCoord(map, mission.goal)
            || !validStoredCoord(map, mission.lastSeen)
            || (mission.target == NONE_ID ? mission.lastSeen != Coord::Invalid() : !map.tileExists(mission.lastSeen))
            || (mission.exploring && mission.goal.isInvalid()) || !missions.emplace(id, mission).second)
            throw std::runtime_error("Invalid QuantBot mission");
    }
    // The supported load lobby may remove an AI partner or replace its seat with a human.
    // Validate all records first (including duplicates), then retire those no longer authenticated.
    for (auto it = missions.begin(); it != missions.end();) {
        const auto* actor = game.getObjectManager().getObject(it->first);
        if (!dynamic_cast<const QuantBot*>(registeredIssuer(game, it->second.issuer))
            || !mayIssue(game, it->second.issuer, *actor)) {
            it = missions.erase(it);
            reconciled = true;
        } else ++it;
    }
    const Uint32 queueCount = stream.readUint32();
    if (queueCount > kMaxActors) throw std::runtime_error("Invalid QuantBot queued actor count");
    stream.requireReadableElements(queueCount, 17);
    for (Uint32 i = 0; i < queueCount; ++i) {
        const Uint32 id = stream.readUint32();
        Queue queue;
        queue.owner = stream.readSint32();
        queue.active = stream.readBool();
        queue.activeIssuer = stream.readSint32();
        const Uint32 count = stream.readUint32();
        const auto* actor = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(id));
        if (id == NONE_ID || !actor || !actor->getOwner() || queue.owner != actor->getOwner()->getHouseID()
            || count > UnitOrderQueue::kMaxOrders || count + Uint32(queue.active) == 0
            || count + Uint32(queue.active) != actor->getOrderQueue().size()
            || (!queue.active && queue.activeIssuer != UnknownIssuer)
            || (queue.activeIssuer != UnknownIssuer && !validStoredIssuer(queue.activeIssuer)))
            throw std::runtime_error("Invalid QuantBot queued actor");
        const auto restoredIssuer = [&](int issuer) {
            // Schema1 did not distinguish human IDs from AI IDs in mixed queues.
            if (issuer != UnknownIssuer && (schema == 1
                || !dynamic_cast<const QuantBot*>(registeredIssuer(game, issuer))
                || !mayIssue(game, issuer, *actor))) {
                reconciled = true;
                return UnknownIssuer;
            }
            return issuer;
        };
        queue.activeIssuer = restoredIssuer(queue.activeIssuer);
        stream.requireReadableElements(count, 4);
        for (Uint32 j = 0; j < count; ++j) {
            const int issuer = stream.readSint32();
            if (issuer != UnknownIssuer && !validStoredIssuer(issuer))
                throw std::runtime_error("Invalid QuantBot queued issuer");
            queue.pending.push_back(restoredIssuer(issuer));
        }
        if (!queuedIssuers.emplace(id, std::move(queue)).second)
            throw std::runtime_error("Duplicate QuantBot queued actor");
    }
    change = savedChange + Uint64(reconciled);
    hashedChange = change - 1;
}
