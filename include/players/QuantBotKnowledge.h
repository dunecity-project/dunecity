#ifndef QUANTBOT_KNOWLEDGE_H
#define QUANTBOT_KNOWLEDGE_H

#include <DataTypes.h>
#include <players/QuantBotMissionAuthority.h>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <utility>

class Game;
class Map;
class ObjectBase;
class InputStream;
class OutputStream;

/// Match-lifetime observations shared by QuantBots on one team. No hostile live pointers escape.
class QuantBotKnowledge {
public:
    struct Contact {
        Uint32 id = NONE_ID;
        Uint32 item = 0;
        int owner = -1;
        Coord location = Coord::Invalid();
        Coord size = Coord(1, 1);
        int64_t value = 0;
        int health = 0;
        int maxHealth = 0;
        int range = 0;
        Uint32 observed = 0;
        bool structure = false;
        bool armed = false;
        bool groundFighter = false;
        bool current = false; // Derived at the observation epoch; not persisted.
    };

    struct TerrainObservation {
        int spice = 0; // A present zero is known empty; an absent/expired entry is unknown.
        Uint32 observed = 0;
        bool bloom = false;
        bool specialBloom = false;
    };
    static constexpr Uint32 kTerrainMemoryMs = 300000;
    static constexpr Uint32 kTerrainRefreshCycles = 200;
    static constexpr Uint32 kTerrainTilesPerPass = 2048;
    static bool recent(const TerrainObservation& sight, Uint32 now);

    struct Team {
        std::map<Uint32, Contact> contacts;
        std::map<std::pair<int, int>, TerrainObservation> terrain; // Sparse observations, ordered {y, x}.
        Uint32 epoch = std::numeric_limits<Uint32>::max();
        Uint32 candidates = 0;
        Uint32 seen = 0;
        Uint32 rejected = 0;

        bool hasKnownBuildingAt(Coord at) const {
            return buildingTiles.find({at.y, at.x}) != buildingTiles.end();
        }
        Coord baseCentre(int owner) const;
        /// Last legitimate observations, not a live household census.
        int itemCount(int owner, Uint32 item, Uint32 now) const;
        const Contact* buildingAt(Coord at) const;
        std::optional<int> spiceAmount(Coord at, Uint32 now) const;
        /// Last seen blooms survive fog/expiry until a later legitimate tile observation disproves them.
        const std::map<std::pair<int, int>, bool>& observedBlooms() const { return bloomTiles; }

    private:
        friend class QuantBotKnowledge;
        std::map<std::pair<int, int>, Uint32> buildingTiles;
        std::map<std::pair<int, int>, bool> bloomTiles; // Derived index, y then x; value: special bloom.
        Uint32 terrainPeriod = NONE_ID;
        Uint32 terrainCursor = 0;
    };

    static bool currentlyObserves(const ObjectBase& object, const Map& map, int team);
    static bool recent(const Contact& contact, Uint32 now);
    static bool retained(const Contact& contact, Uint32 now) {
        return contact.structure || recent(contact, now);
    }
    static bool hostile(const Contact& contact, const Game& game, int team);

    /// Called only by enabled fog-ON controller paths, at their existing observation passes.
    const Team& observe(Game& game, const Map& map, int team);
    bool empty() const { return teams.empty() && missionAuthority_.empty(); }
    Uint64 stateHash() const;
    const Team* find(int team) const;
    QuantBotMissionAuthority& missionAuthority() { return missionAuthority_; }
    void clear();
    void save(OutputStream& stream) const;
    void load(InputStream& stream, Game& game, const Map& map);

private:
    static void forget(Team& view, Uint32 id);
    static void observeFootprint(Team& view, Uint32 id, Coord location, Coord size, bool retain);
    static void observeTerrain(Team& view, const Map& map, int team, Uint32 now);
    std::map<int, Team> teams;
    QuantBotMissionAuthority missionAuthority_;
    mutable bool digestDirty = true;
    mutable Uint64 digestValue = 0;
};

#endif
