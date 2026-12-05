#include "QuantBotInternal.h"
#include <players/QuantBotKnowledge.h>
#include <stdexcept>

bool QuantBotKnowledge::currentlyObserves(const ObjectBase& object, const Map& map, int team) {
    if (!object.isVisible(team) || !map.tileExists(object.getLocation())) return false;
    const auto* tile = map.getTile(object.getLocation());
    return tile->isExploredByTeam(team) && !tile->isFoggedByTeam(team);
}

bool QuantBotKnowledge::recent(const Contact& contact, Uint32 now) {
    return now - contact.observed <= Uint32(MILLI2CYCLES(ForceConcentrationPolicy::kSightingMemoryMs));
}

bool QuantBotKnowledge::hostile(const Contact& contact, const Game& game, int team) {
    const auto* owner = game.getHouse(contact.owner);
    return owner && owner->getTeamID() != team;
}

Coord QuantBotKnowledge::Team::baseCentre(int owner) const {
    int count = 0, x = 0, y = 0;
    for (const auto& [id, contact] : contacts) {
        if (!contact.structure || contact.owner != owner || contact.size.x == 1) continue;
        ++count;
        x += contact.location.x;
        y += contact.location.y;
    }
    return count ? Coord(x / count, y / count) : Coord::Invalid();
}

int QuantBotKnowledge::Team::itemCount(int owner, Uint32 item, Uint32 now) const {
    int count = 0;
    for (const auto& [id, contact] : contacts)
        count += contact.owner == owner && contact.item == item && QuantBotKnowledge::retained(contact, now);
    return count;
}

const QuantBotKnowledge::Contact* QuantBotKnowledge::Team::buildingAt(Coord at) const {
    const auto tile = buildingTiles.find({at.y, at.x});
    if (tile == buildingTiles.end()) return nullptr;
    const auto found = contacts.find(tile->second);
    return found == contacts.end() ? nullptr : &found->second;
}

bool QuantBotKnowledge::recent(const TerrainObservation& sight, Uint32 now) {
    return now - sight.observed <= Uint32(MILLI2CYCLES(kTerrainMemoryMs));
}

std::optional<int> QuantBotKnowledge::Team::spiceAmount(Coord at, Uint32 now) const {
    const auto found = terrain.find({at.y, at.x});
    if (found == terrain.end() || !QuantBotKnowledge::recent(found->second, now)) return std::nullopt;
    return found->second.spice;
}

std::optional<int> QuantBot::knownSpiceAmount(Coord at) const {
    if (!honestEnemyKnowledgeActive() || !getMap().tileExists(at)) return std::nullopt;
    const auto& view = knownEnemyKnowledge();
    const auto* tile = getMap().getTile(at);
    // A fresh query is legitimate now, not permission to refresh a fogged snapshot later.
    if (tile->isExploredByTeam(getHouse()->getTeamID()) && !tile->isFoggedByTeam(getHouse()->getTeamID()))
        return tile->getSpice().lround();
    return view.spiceAmount(at, getGameCycleCount());
}

void QuantBotKnowledge::forget(Team& view, Uint32 id) {
    const auto found = view.contacts.find(id);
    if (found == view.contacts.end()) return;
    const auto& contact = found->second;
    if (contact.structure)
        for (int y = 0; y < contact.size.y; ++y)
            for (int x = 0; x < contact.size.x; ++x)
                view.buildingTiles.erase({contact.location.y+y, contact.location.x+x});
    view.contacts.erase(found);
}

void QuantBotKnowledge::observeFootprint(Team& view, Uint32 id, Coord location, Coord size, bool retain) {
    for (int y = 0; y < size.y; ++y)
        for (int x = 0; x < size.x; ++x) {
            const auto at = std::make_pair(location.y+y, location.x+x);
            const auto found = view.buildingTiles.find(at);
            if (found != view.buildingTiles.end() && found->second != id) forget(view, found->second);
            if (retain) view.buildingTiles[at] = id;
        }
}

void QuantBotKnowledge::observeTerrain(Team& view, const Map& map, int team, Uint32 now) {
    const Uint32 period = now / kTerrainRefreshCycles;
    if (view.terrainPeriod == period) return;
    view.terrainPeriod = period;
    const Uint32 tileCount = Uint32(map.getSizeX()) * Uint32(map.getSizeY());
    // Deterministic, persisted sweep: no map-sized allocation or per-frame terrain walk.
    // Both refresh and expiry removal visit at most this many tile coordinates per team/pass.
    for (Uint32 n = 0; n < std::min(tileCount, kTerrainTilesPerPass); ++n) {
        const Coord at(int(view.terrainCursor % Uint32(map.getSizeX())),
                       int(view.terrainCursor / Uint32(map.getSizeX())));
        if (++view.terrainCursor == tileCount) view.terrainCursor = 0;
        const auto key = std::make_pair(at.y, at.x);
        const auto* tile = map.getTile(at);
        if (tile->isExploredByTeam(team) && !tile->isFoggedByTeam(team)) {
            auto& sight = view.terrain[key];
            sight = {tile->getSpice().lround(), now, tile->isSpiceBloom(), tile->isSpecialBloom()};
            if (sight.bloom || sight.specialBloom) view.bloomTiles[key] = sight.specialBloom;
            else view.bloomTiles.erase(key);
        } else {
            const auto old = view.terrain.find(key);
            if (old != view.terrain.end() && !old->second.bloom && !old->second.specialBloom
                && !recent(old->second, now)) view.terrain.erase(old);
        }
    }
}

const QuantBotKnowledge::Team& QuantBotKnowledge::observe(Game& game, const Map& map, int team) {
    auto& view = teams[team];
    const Uint32 now = game.getGameCycleCount();
    if (view.epoch == now) return view;
    digestDirty = true;
    view.epoch = now;
    view.candidates = view.seen = view.rejected = 0;
    for (auto& entry : view.contacts) entry.second.current = false;
    observeTerrain(view, map, team, now);
    game.getObjectManager().forEachObject([&](Uint32 id, const ObjectBase* object) {
        if (!object->getOwner() || (!object->isAUnit() && !object->isAStructure())) return;
        if (object->getOwner()->getTeamID() == team) {
            forget(view, id); // Current own/allied ownership and footprint are public.
            if (const auto* structure = dynamic_cast<const StructureBase*>(object))
                observeFootprint(view, id, structure->getLocation(),
                    Coord(structure->getStructureSizeX(), structure->getStructureSizeY()), false);
            return;
        }
        ++view.candidates;
        const auto* unit = dynamic_cast<const UnitBase*>(object);
        if ((unit && !unit->isActive()) || !currentlyObserves(*object, map, team)) {
            ++view.rejected;
            return;
        }
        const auto* structure = dynamic_cast<const StructureBase*>(object);
        const Coord size = structure
            ? Coord(structure->getStructureSizeX(), structure->getStructureSizeY()) : Coord(1, 1);
        const auto previous = view.contacts.find(id);
        if (previous != view.contacts.end() && previous->second.structure
            && (!structure || previous->second.location != object->getLocation() || previous->second.size != size))
            forget(view, id);
        if (structure) observeFootprint(view, id, object->getLocation(), size, object->getHealth() > 0);
        if (object->getHealth() <= 0) {
            forget(view, id); // Observed destruction, not a hidden existence lookup.
            return;
        }
        auto& contact = view.contacts[id];
        contact.id = id;
        contact.item = object->getItemID();
        contact.owner = object->getOwner()->getHouseID();
        contact.location = object->getLocation();
        contact.size = size;
        contact.structure = structure != nullptr;
        contact.health = object->getHealth().lround();
        contact.maxHealth = object->getMaxHealth();
        contact.value = CombatPowerPolicy::unitValue(
            game.objectData.data[contact.item][object->getProductionHouseID()].price,
            contact.health, contact.maxHealth);
        // Public item reach, not a hidden household radar/research bonus.
        contact.range = game.objectData.data[contact.item][object->getProductionHouseID()].weaponrange;
        contact.armed = object->canAttack();
        contact.groundFighter = unit && !object->getOwner()->isNatives() && unit->isAGroundUnit()
            && contact.armed && QuantBotInternal::mobileCombatItem(contact.item);
        contact.observed = now;
        contact.current = true;
        ++view.seen;
    });
    for (auto it = view.contacts.begin(); it != view.contacts.end();) {
        const auto& contact = it->second;
        bool gone = !contact.structure && !recent(contact, now);
        if (contact.structure && !contact.current) {
            bool footprintSeen = true;
            for (int y = 0; y < contact.size.y && footprintSeen; ++y)
                for (int x = 0; x < contact.size.x; ++x) {
                    const Coord at = contact.location + Coord(x, y);
                    if (!map.tileExists(at) || !map.getTile(at)->isExploredByTeam(team)
                        || map.getTile(at)->isFoggedByTeam(team)) {
                        footprintSeen = false;
                        break;
                    }
                }
            gone = footprintSeen; // The entire remembered site is observed, but no matching building was seen.
        }
        if (gone) {
            const Uint32 id = it->first;
            ++it;
            forget(view, id);
        } else ++it;
    }
    return view;
}

const QuantBotKnowledge::Team* QuantBotKnowledge::find(int team) const {
    const auto it = teams.find(team);
    return it == teams.end() ? nullptr : &it->second;
}

void QuantBotKnowledge::clear() { teams.clear(); missionAuthority_.clear(); digestDirty = true; }

void QuantBotKnowledge::save(OutputStream& stream) const {
    stream.writeUint32(3); // Project schema only; schema 2 had contacts and accepted-order provenance.
    stream.writeUint32(Uint32(teams.size()));
    for (const auto& [team, view] : teams) {
        stream.writeSint32(team);
        stream.writeUint32(view.epoch);
        stream.writeUint32(Uint32(view.contacts.size()));
        for (const auto& [id, contact] : view.contacts) {
            stream.writeUint32(id);
            stream.writeUint32(contact.item);
            stream.writeSint32(contact.owner);
            stream.writeSint32(contact.location.x);
            stream.writeSint32(contact.location.y);
            stream.writeSint32(contact.size.x);
            stream.writeSint32(contact.size.y);
            stream.writeSint64(contact.value);
            stream.writeSint32(contact.health);
            stream.writeSint32(contact.maxHealth);
            stream.writeSint32(contact.range);
            stream.writeUint32(contact.observed);
            stream.writeBool(contact.structure);
            stream.writeBool(contact.armed);
            stream.writeBool(contact.groundFighter);
        }
        stream.writeUint32(view.terrainPeriod);
        stream.writeUint32(view.terrainCursor);
        stream.writeUint32(Uint32(view.terrain.size()));
        for (const auto& [at, sight] : view.terrain) {
            stream.writeSint32(at.first);
            stream.writeSint32(at.second);
            stream.writeSint32(sight.spice);
            stream.writeUint32(sight.observed);
            stream.writeBool(sight.bloom);
            stream.writeBool(sight.specialBloom);
        }
    }
    missionAuthority_.save(stream);
}

void QuantBotKnowledge::load(InputStream& stream, Game& game, const Map& map) {
    clear();
    const Uint32 schema = stream.readUint32();
    if (schema < 1 || schema > 3) throw std::runtime_error("Unsupported QuantBot knowledge schema");
    const Uint32 teamCount = stream.readUint32();
    if (teamCount > NUM_HOUSES) throw std::runtime_error("Invalid QuantBot knowledge teams");
    stream.requireReadableElements(teamCount, 12);
    for (Uint32 t = 0; t < teamCount; ++t) {
        const int team = stream.readSint32();
        auto [position, inserted] = teams.emplace(team, Team{});
        if (!inserted) throw std::runtime_error("Duplicate QuantBot knowledge team");
        auto& view = position->second;
        view.epoch = stream.readUint32();
        const Uint32 count = stream.readUint32();
        if (count > 65536) throw std::runtime_error("Invalid QuantBot knowledge contacts");
        stream.requireReadableElements(count, 55);
        for (Uint32 i = 0; i < count; ++i) {
            Contact contact;
            contact.id = stream.readUint32();
            contact.item = stream.readUint32();
            contact.owner = stream.readSint32();
            contact.location.x = stream.readSint32();
            contact.location.y = stream.readSint32();
            contact.size.x = stream.readSint32();
            contact.size.y = stream.readSint32();
            contact.value = stream.readSint64();
            contact.health = stream.readSint32();
            contact.maxHealth = stream.readSint32();
            contact.range = stream.readSint32();
            contact.observed = stream.readUint32();
            contact.structure = stream.readBool();
            contact.armed = stream.readBool();
            contact.groundFighter = stream.readBool();
            contact.current = contact.observed == view.epoch;
            if (contact.id == NONE_ID || contact.owner < 0 || contact.owner >= NUM_HOUSES
                || (contact.structure ? !isStructure(contact.item) : !isUnit(contact.item))
                || !map.tileExists(contact.location) || contact.size.x <= 0 || contact.size.y <= 0
                || contact.size.x > map.getSizeX() || contact.size.y > map.getSizeY()
                || contact.location.x > map.getSizeX()-contact.size.x
                || contact.location.y > map.getSizeY()-contact.size.y
                || (!contact.structure && contact.size != Coord(1, 1))
                || contact.value < 0 || contact.value > std::numeric_limits<int>::max()
                || contact.health < 0 || contact.maxHealth <= 0 || contact.range < 0
                || contact.range > std::numeric_limits<int16_t>::max()-3
                || !view.contacts.emplace(contact.id, contact).second)
                throw std::runtime_error("Invalid QuantBot knowledge contact");
            if (contact.structure)
                for (int y = 0; y < contact.size.y; ++y)
                    for (int x = 0; x < contact.size.x; ++x)
                        if (!view.buildingTiles.emplace(std::make_pair(contact.location.y+y, contact.location.x+x),
                                                       contact.id).second)
                            throw std::runtime_error("Contradictory QuantBot building memories");
        }
        if (schema >= 3) {
            view.terrainPeriod = stream.readUint32();
            view.terrainCursor = stream.readUint32();
            const Uint32 terrainCount = stream.readUint32();
            const Uint64 tileCount = Uint64(map.getSizeX()) * Uint64(map.getSizeY());
            if (view.terrainCursor >= tileCount || terrainCount > tileCount)
                throw std::runtime_error("Invalid QuantBot terrain observation count/cursor");
            stream.requireReadableElements(terrainCount, 18);
            for (Uint32 i = 0; i < terrainCount; ++i) {
                const int y = stream.readSint32(), x = stream.readSint32();
                TerrainObservation sight;
                sight.spice = stream.readSint32();
                sight.observed = stream.readUint32();
                sight.bloom = stream.readBool();
                sight.specialBloom = stream.readBool();
                if (!map.tileExists(x, y) || sight.spice < 0 || (sight.bloom && sight.specialBloom)
                    || !view.terrain.emplace(std::make_pair(y, x), sight).second)
                    throw std::runtime_error("Invalid QuantBot terrain observation");
                if (sight.bloom || sight.specialBloom) view.bloomTiles.emplace(std::make_pair(y, x), sight.specialBloom);
            }
        }
    }
    if (schema >= 2) missionAuthority_.load(stream, game);
}

Uint64 QuantBotKnowledge::stateHash() const {
    if (digestDirty) {
        GameStateDigest::Hasher digest;
        digest.mixUint32(Uint32(teams.size()));
        for (const auto& [team, view] : teams) {
            digest.mixInt32(team);
            digest.mixUint32(view.epoch);
            digest.mixUint32(Uint32(view.contacts.size()));
            for (const auto& [id, contact] : view.contacts) {
                digest.mixUint32(id);
                digest.mixUint32(contact.item);
                digest.mixInt32(contact.owner);
                digest.mixInt32(contact.location.x); digest.mixInt32(contact.location.y);
                digest.mixInt32(contact.size.x); digest.mixInt32(contact.size.y);
                digest.mixInt64(contact.value);
                digest.mixInt32(contact.health); digest.mixInt32(contact.maxHealth);
                digest.mixInt32(contact.range); digest.mixUint32(contact.observed);
                digest.mixUint8(contact.structure); digest.mixUint8(contact.armed); digest.mixUint8(contact.groundFighter);
            }
            digest.mixUint32(view.terrainPeriod);
            digest.mixUint32(view.terrainCursor);
            digest.mixUint32(Uint32(view.terrain.size()));
            for (const auto& [at, sight] : view.terrain) {
                digest.mixInt32(at.first); digest.mixInt32(at.second);
                digest.mixInt32(sight.spice); digest.mixUint32(sight.observed);
                digest.mixUint8(sight.bloom); digest.mixUint8(sight.specialBloom);
            }
        }
        digestValue = digest.value();
        digestDirty = false;
    }
    if (missionAuthority_.empty()) return digestValue;
    GameStateDigest::Hasher combined;
    combined.mixUint64(digestValue);
    combined.mixUint64(missionAuthority_.stateHash());
    return combined.value();
}
