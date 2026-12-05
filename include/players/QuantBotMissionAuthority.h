#ifndef QUANTBOT_MISSION_AUTHORITY_H
#define QUANTBOT_MISSION_AUTHORITY_H

#include <DataTypes.h>
#include <cstddef>
#include <deque>
#include <map>

class Game;
class House;
class ObjectBase;
class UnitBase;
class QuantBot;
class InputStream;
class OutputStream;

class BuilderBase;
class Bullet;
/// Actual command provenance, not inferred from a house, mode or human reservation lease.
class QuantBotMissionAuthority {
public:
    static constexpr int NoScope = -2;
    static constexpr int UnknownIssuer = -1;

    struct Origin;

    class IssuerScope {
    public:
        IssuerScope(Game& game, int issuer);
        IssuerScope(IssuerScope&& other) noexcept;
        ~IssuerScope();
        IssuerScope(const IssuerScope&) = delete;
        IssuerScope& operator=(const IssuerScope&) = delete;
    private:
        QuantBotMissionAuthority* authority;
        int previous;
        const Origin* previousInput;
    };

    class HumanOrderScope {
    public:
        HumanOrderScope(Game& game, bool active);
        ~HumanOrderScope();
        HumanOrderScope(const HumanOrderScope&) = delete;
        HumanOrderScope& operator=(const HumanOrderScope&) = delete;
    private:
        QuantBotMissionAuthority& authority;
        bool previous;
    };

    /// Resolve provenance once for one synchronous query, never cache target visibility.
    class TargetQueryScope {
    public:
        TargetQueryScope(Game& game, const ObjectBase& actor, int explicitTeam = -1);
        ~TargetQueryScope();
        TargetQueryScope(const TargetQueryScope&) = delete;
        TargetQueryScope& operator=(const TargetQueryScope&) = delete;
    private:
        friend class QuantBotMissionAuthority;
        QuantBotMissionAuthority& authority;
        const TargetQueryScope* previous;
        const ObjectBase* actor;
        const House* owner;
        int issuer;
        Uint64 revision;
        int explicitTeam;
        bool implicitScoped;
        bool explicitScoped;
    };

    struct Mission {
        int issuer = UnknownIssuer;
        int owner = -1;
        Uint32 target = NONE_ID;
        Coord goal = Coord::Invalid();
        Coord lastSeen = Coord::Invalid();
        Uint32 observed = 0;
        Uint32 goalSince = 0;
        Uint32 reconStep = 0;
        bool exploring = false;
    };

    /// A real accepted input; the controller kind prevents a reused human seat becoming AI.
    struct Origin {
        int issuer = UnknownIssuer;
        bool bot = false;
    };

    /// Accepted input identity only; never changes Human/Unknown targeting authority.
    class InputOriginScope {
    public:
        InputOriginScope(Game& game, const Origin& origin);
        ~InputOriginScope();
        InputOriginScope(const InputOriginScope&) = delete;
        InputOriginScope& operator=(const InputOriginScope&) = delete;
    private:
        QuantBotMissionAuthority& authority;
        Origin origin;
        const Origin* previous;
    };

    Origin productionOrigin(Game& game, const ObjectBase& producer) const;
    Origin firedOrigin(Game& game, const ObjectBase& shooter) const;
    int dispatchOrigin(Game& game, const ObjectBase& actor, const Origin& origin) const;
    void created(Game& game, ObjectBase& actor, const Origin& origin);
    /// Fresh setup fact only; save loads and human/mixed controller rosters never bootstrap origins.
    void freshGameStarted(Game& game);
    void productionChanged(BuilderBase& producer, bool knownInput = false);
    Uint32 fired(Bullet& effect);
    void effectEnded(Uint32 effect);

    /// An explicit team scopes a read-only query, not ownership of the queried actor.
    bool scopes(Game& game, const ObjectBase& actor, int explicitTeam = -1) const;
    bool controls(Game& game, const ObjectBase& actor) const;
    bool allowsTarget(Game& game, const ObjectBase& actor, const ObjectBase& target, int explicitTeam = -1) const;
    const Mission* find(Uint32 actor) const;
    /// Lexical command issuer only: never resolves/inherits a previously accepted actor mission.
    int scopedIssuer() const { return currentIssuer; }
    void accepted(Game& game, ObjectBase& actor);
    bool canBookCarrier(Game& game, const UnitBase& passenger, const UnitBase& carrier) const;
    void acceptedCarrierBooking(Game& game, const UnitBase& passenger, UnitBase& carrier);
    bool mayReleaseCarrierBooking(Game& game, const UnitBase& passenger, const UnitBase& carrier) const;
    void rememberTarget(Game& game, const ObjectBase& actor, const ObjectBase& target);
    Coord fallbackGoal(Game& game, const ObjectBase& actor, Uint32 target = NONE_ID);

    /// Hooks run after a successful push, on actual dispatch, and when the native queue is cleared.
    void queued(Game& game, const UnitBase& actor, std::size_t sizeAfterPush);
    void queueInserted(Game& game, const UnitBase& actor, std::size_t index, std::size_t sizeAfterPush);
    /// Called after native removal/rotation; patrol returns the completed issuer to the back.
    void queueAdvanced(Game& game, const UnitBase& actor, bool patrol);
    IssuerScope dispatchQueued(Game& game, const UnitBase& actor);
    void clearQueued(Uint32 actor);
    void release(Uint32 actor);
    void clear();

    bool empty() const;
    Uint64 revision() const;
    Uint64 stateHash() const;
    void save(OutputStream& stream) const;
    void load(InputStream& stream, Game& game);

private:
    friend class IssuerScope;
    const QuantBot* enabledIssuer(Game& game, int issuer) const;
    int issuerFor(Game& game, const ObjectBase& actor) const;
    void noteAcceptedHumanOrder(const ObjectBase& actor);
    int currentIssuer = NoScope;
    bool currentHumanOrder = false;
    const Origin* currentInputOrigin = nullptr;
    const TargetQueryScope* currentQuery = nullptr;
    std::map<Uint32, Mission> missions;
    struct Queue {
        int owner = -1;
        std::deque<int> pending;
        int activeIssuer = UnknownIssuer;
        bool active = false;
    };
    std::map<Uint32, Queue> queuedIssuers;
    // Native queue/bullet bodies stay byte-compatible with earlier private 9925 saves.
    // These event-maintained indexes persist their runtime origins in this project block.
    std::map<Uint32, BuilderBase*> productionBuilders;
    std::map<Uint32, Bullet*> effects;
    Uint32 nextEffect = 1;
    mutable bool originHashDirty = true;
    mutable Uint64 originHashValue = 0;
    Uint64 change = 0;
    mutable Uint64 hashedChange = Uint64(-1);
    mutable Uint64 hashValue = 0;
};

#endif
