#ifndef QUANTBOT_KNOWLEDGE_H
#define QUANTBOT_KNOWLEDGE_H

#include <DataTypes.h>
#include <players/QuantBotMissionAuthority.h>
#include <cstdint>
#include <limits>
#include <map>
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

    struct Team {
        std::map<Uint32, Contact> contacts;
        Uint32 epoch = std::numeric_limits<Uint32>::max();
        Uint32 candidates = 0;
        Uint32 seen = 0;
        Uint32 rejected = 0;

        bool hasKnownBuildingAt(Coord at) const {
            return buildingTiles.find({at.y, at.x}) != buildingTiles.end();
        }
        Coord baseCentre(int owner) const;

    private:
        friend class QuantBotKnowledge;
        std::map<std::pair<int, int>, Uint32> buildingTiles;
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
    std::map<int, Team> teams;
    QuantBotMissionAuthority missionAuthority_;
    mutable bool digestDirty = true;
    mutable Uint64 digestValue = 0;
};

#endif
