// Private saved-world diagnostic: no actors, orders, options, clocks or RNG state are changed.
#include <dunecity/ZoneFrontPolicy.h>
#include <players/QuantBot.h>
#include "../../src/players/QuantBotInternal.h"
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string_view>

namespace SaveRearGarrisonAudit {
constexpr Uint32 kWindow = MILLI2CYCLES(300000);
constexpr Uint32 kQuiet = MILLI2CYCLES(10000);

struct Fields {
    std::string_view message;
    std::string_view text(std::string_view key) const {
        const auto at = message.find(key);
        if (at == std::string_view::npos) return {};
        const auto begin = at + key.size(), end = message.find(' ', begin);
        return message.substr(begin, end == std::string_view::npos ? end : end - begin);
    }
    long long number(std::string_view key, long long missing = 0) const {
        const auto value = text(key);
        return value.empty() ? missing : std::strtoll(value.data(), nullptr, 10);
    }
};

struct HouseState {
    House* house = nullptr;
    QuantBot* bot = nullptr;
    bool human = false, active = false, grow = false, hold = false, front = false;
    int holdRadius = 0;
};

struct Fact {
    int density = 0, occupants = 0, troopers = 0, soldiers = 0;
    bool front = false, unitContact = false, buildingContact = false, captured = false, foreign = false;
    bool capturedHeld = false; // the captured lots releaseQuietRear keeps one occupant in
    bool resting = false, attacked = false, threat = false, holdNear = false;
    long long quiet = -1;
    int nearestVisible = -1, nearestAny = -1; // footprint block distance to the nearest hostile unit/building
    Uint32 contactUnit = NONE_ID, contactBuilding = NONE_ID;
    int contactUnitItem = -1, contactUnitHouse = -1, contactBuildingItem = -1;
    // The rule keeping the crew in, as releaseQuietRear decides it: GarrisonHold keeping density 3
    // everywhere (oldReason) and only near the enemy (reason).
    const char* reason = "empty";
    const char* oldReason = "empty";
    bool rearQuiet() const { return !front && !unitContact && !buildingContact; }
    /// GarrisonHold held this lot before GarrisonHoldRadius and releases it now.
    bool holdFar() const { return std::strcmp(oldReason, reason) != 0 && std::strcmp(reason, "release_due") == 0; }
};

struct Band { int lots = 0, held = 0, rear = 0, rearHeld = 0, rearMen = 0, rearTroopers = 0; };
struct Release { Uint32 cycle = 0; int density = 0, men = 0; bool grown = false; };
struct Order { Uint32 zone = NONE_ID; std::string why; };

class Observer {
public:
    explicit Observer(Game& game) : game_(game) {
        const char* value = std::getenv("BALANCE_SAVE_REAR_GARRISON_202");
        if (!value || std::strcmp(value, "0") == 0) return;
        if (std::strcmp(value, "1") != 0) throw std::runtime_error("Invalid rear-garrison audit mode");
        enabled_ = true;
        start_ = game_.getGameCycleCount();
        next_ = start_ + MILLI2CYCLES(60000);
        thread_ = SDL_ThreadID();
        for (int h = 0; h < NUM_HOUSES; ++h) {
            auto& state = houses_[h];
            state.house = game_.getHouse(h);
            if (!state.house) continue;
            for (const auto& player : state.house->getPlayerList()) {
                state.human |= dynamic_cast<const HumanPlayer*>(player.get()) != nullptr;
                if (!state.bot) state.bot = dynamic_cast<QuantBot*>(player.get());
            }
            if (!state.bot) continue;
            const auto& force = state.bot->botConfig().force;
            state.active = !state.bot->builderOnly() && !state.bot->switchedOff()
                && ZoneStructure::garrisonsEnabled() && game_.isCitySimEnabled();
            state.front = state.active && state.bot->wantsGarrisonTactic(force.zoneFrontGarrison);
            state.grow = state.active && force.garrisonGrowRelease && !state.human
                && (state.front || state.bot->wantsGarrisonTactic(force.zoneGarrison));
            state.hold = state.active && force.garrisonHold;
            state.holdRadius = force.garrisonHoldRadius;
        }
        SDL_LogGetOutputFunction(&previous_, &previousUser_);
        SDL_LogSetOutputFunction(output, this);
        snapshot("loaded");
    }
    ~Observer() { restore(); }

    void step() {
        if (!enabled_) return;
        const Uint32 now = game_.getGameCycleCount();
        if (now >= next_ && now < start_ + kWindow) {
            snapshot("periodic");
            next_ += MILLI2CYCLES(60000);
        }
    }
    void finish() {
        if (!enabled_) return;
        snapshot("end");
        const bool intact = restore();
        const Uint32 elapsed = game_.getGameCycleCount() - start_;
        unsigned farReleased = 0, farReleasedMen = 0, farUnreleased = 0;
        for (const auto& [key, far] : farLoaded_) {
            const auto released = farReleases_.find(key);
            if (released != farReleases_.end()) {
                ++farReleased;
                farReleasedMen += unsigned(std::max(0, released->second.men));
            } else if (!far.reclassified) {
                ++farUnreleased;
            }
        }
        SDL_Log("SAVE_REAR202_RESULT: {\"compiled_save_version\":%u,\"revision\":\"%s\","
                "\"start_cycle\":%u,\"end_cycle\":%u,\"cycles\":%u,\"window_cycles\":%u,"
                "\"complete\":%d,\"quiet_still_held\":%u,\"quiet_refills\":%u,\"intact\":%d,"
                "\"foreign_thread\":%u,\"observer_errors\":%u,\"far3_loaded\":%u,\"far3_released\":%u,"
                "\"far3_released_men\":%u,\"far3_unreleased\":%u,\"hold_far_events\":%u,\"hold_far_men\":%u}",
            unsigned(SAVEGAMEVERSION), game_.getGameInitSettings().getModRevisionHash().c_str(), start_,
            game_.getGameCycleCount(), elapsed, kWindow, int(elapsed == kWindow), quietHeld_, quietRefills_,
            int(intact), foreignThread_.load(), observerErrors_, unsigned(farLoaded_.size()), farReleased,
            farReleasedMen, farUnreleased, holdFarEvents_, holdFarMen_);
        enabled_ = false;
    }

private:
    const ZoneStructure* zone(Uint32 id) const {
        return dynamic_cast<const ZoneStructure*>(game_.getObjectManager().getObject(id));
    }
    static int gap(int a, int as, int b, int bs) {
        return b >= a + as ? b - (a + as - 1) : a >= b + bs ? a - (b + bs - 1) : 0;
    }
    Fact fact(const ZoneStructure& lot, const HouseState& state) const {
        Fact f;
        const Coord at = lot.getLocation(), size = lot.getStructureSize();
        f.density = currentGameMap->getTile(at.x, at.y)->getCityZoneDensity();
        f.occupants = lot.getGarrisonSize();
        f.capturedHeld = lot.getGarrisonOriginalOwner() >= 0;
        f.captured = f.capturedHeld || QuantBotInternal::capturedZone(&lot);
        for (Uint32 id : lot.getGarrison()) {
            const auto* unit = dynamic_cast<const UnitBase*>(game_.getObjectManager().getObject(id));
            if (!unit) continue;
            f.foreign |= unit->getOwner() != state.house;
            f.troopers += int(unit->getItemID() == Unit_Trooper);
            f.soldiers += int(unit->getItemID() == Unit_Soldier);
        }
        const int team = state.house->getTeamID();
        bool known = false;
        Coord nearest;
        int64_t nearestSquared = 0;
        for (const auto* building : structureList) {
            if (!building->getOwner() || building->getOwner()->getTeamID() == team || !building->isVisible(team)) continue;
            const Coord other = building->getLocation(), otherSize = building->getStructureSize();
            const int64_t squared = DuneCity::ZoneFront::distanceSquared({at.x, at.y}, {other.x, other.y});
            if (!known || squared < nearestSquared) { known = true; nearest = other; nearestSquared = squared; }
            const int dx = gap(at.x, size.x, other.x, otherSize.x), dy = gap(at.y, size.y, other.y, otherSize.y);
            if (dx <= 12 && dy <= 12 && blockDistance(Coord(0, 0), Coord(dx, dy)) <= 12) {
                f.buildingContact = true;
                if (f.contactBuilding == NONE_ID) {
                    f.contactBuilding = building->getObjectID();
                    f.contactBuildingItem = building->getItemID();
                }
            }
        }
        auto closer = [](int& best, int tiles) { if (best < 0 || tiles < best) best = tiles; };
        for (const auto* building : structureList) {
            if (!building->getOwner() || building->getOwner()->getTeamID() == team || building->getHealth() <= 0) continue;
            const Coord other = building->getLocation(), otherSize = building->getStructureSize();
            const int dx = gap(at.x, size.x, other.x, otherSize.x), dy = gap(at.y, size.y, other.y, otherSize.y);
            const int tiles = blockDistance(Coord(0, 0), Coord(dx, dy)).lround();
            closer(f.nearestAny, tiles);
            if (building->isVisible(team)) closer(f.nearestVisible, tiles);
        }
        for (const auto* unit : unitList) {
            if (!unit->getOwner() || unit->getOwner()->getTeamID() == team || !unit->isActive()
                || unit->getHealth() <= 0 || unit->getItemID() == Unit_Sandworm) continue;
            const Coord other = unit->getLocation();
            const int tiles = blockDistance(other, lot.getClosestPoint(other)).lround();
            closer(f.nearestAny, tiles);
            if (unit->isVisible(team)) closer(f.nearestVisible, tiles);
        }
        for (const auto* unit : unitList) {
            if (!unit->getOwner() || unit->getOwner()->getTeamID() == team || !unit->isActive()
                || unit->getHealth() <= 0 || unit->getItemID() == Unit_Sandworm || !unit->isVisible(team)) continue;
            const Coord other = unit->getLocation();
            const FixPoint distance = blockDistance(other, lot.getClosestPoint(other));
            f.holdNear |= distance <= state.holdRadius;
            f.threat |= (unit->canAttack() || unit->canCaptureStructures()) && distance <= 11;
            if (f.unitContact || distance > 12) continue;
            f.unitContact = true;
            f.contactUnit = unit->getObjectID();
            f.contactUnitItem = unit->getItemID();
            f.contactUnitHouse = unit->getOwner()->getHouseID();
        }
        for (const auto* building : structureList) {
            if (f.holdNear) break;
            if (!building->getOwner() || building->getOwner()->getTeamID() == team || !building->isVisible(team)) continue;
            const Coord other = building->getLocation(), otherSize = building->getStructureSize();
            const int dx = gap(at.x, size.x, other.x, otherSize.x), dy = gap(at.y, size.y, other.y, otherSize.y);
            f.holdNear = dx <= state.holdRadius && dy <= state.holdRadius
                && blockDistance(Coord(0, 0), Coord(dx, dy)) <= state.holdRadius;
        }
        f.front = known && lot.getGarrisonCapacity() > 0;
        for (int y = at.y - 12; y <= at.y + 12 && f.front; ++y) {
            for (int x = at.x - 12; x <= at.x + 12; ++x) {
                if (!currentGameMap->tileExists(x, y)
                    || !DuneCity::ZoneFront::screened({at.x, at.y}, {nearest.x, nearest.y}, {x, y})) continue;
                const auto* other = dynamic_cast<const ZoneStructure*>(currentGameMap->getTile(x, y)->getGroundObject());
                if (other && other != &lot && other->getOwner() == lot.getOwner() && other->getGarrisonCapacity() > 0
                    && other->getLocation() == Coord(x, y)) { f.front = false; break; }
            }
        }
        const Uint32 id = lot.getObjectID(), now = game_.getGameCycleCount();
        f.resting = state.bot->zoneGrowResting_.count(id) != 0;
        f.attacked = state.bot->zoneGarrisonAttacks_.count(id) != 0;
        const auto clock = state.bot->zoneGrowQuietSince_.find(id);
        if (clock != state.bot->zoneGrowQuietSince_.end() && now >= clock->second) f.quiet = now - clock->second;
        f.oldReason = reason(f, lot, state, false);
        f.reason = reason(f, lot, state, true);
        return f;
    }
    /// releaseQuietRear's decision for this lot, in its order; RADIUS applies GarrisonHoldRadius.
    static const char* reason(const Fact& f, const ZoneStructure& lot, const HouseState& state, bool radius) {
        if (!f.occupants) return "empty";
        if (!state.active) return "ai_inactive";
        if (state.human) return "human_shared";
        if (!state.front) return "release_pass_off";
        if (lot.getOwner() != state.house || lot.getGarrisonHouse() != state.house) return "foreign_crew";
        if (f.attacked) return "attack_marker";
        if (f.foreign) return "foreign_crew";
        const bool builtHere = !f.captured;
        if (state.grow && builtHere && f.density < 3) {
            if (f.unitContact) return "enemy_unit_12";
            if (f.buildingContact) return "enemy_structure_12";
            if (f.quiet < 0) return "quiet_clock_missing";
            if (f.quiet < kQuiet) return "quiet_hysteresis";
            return "release_due";
        }
        // With GarrisonHoldRadius a lot built here with no visible hostile within the radius is no front lot.
        const bool farLot = radius && state.hold && builtHere && !f.holdNear;
        const bool front = f.front && !farLot;
        const bool holdFar = farLot && f.density == 3;
        const bool upgrade = front && f.soldiers > 1;
        if (front && !upgrade) return "front_lot";
        if (f.threat) return "enemy_threat_11";
        const int keep = f.capturedHeld || upgrade ? 1 : 0;
        if (f.occupants <= keep) return f.capturedHeld ? "captured_keep_one" : "front_keep_one";
        if (state.grow && builtHere && f.density >= 3 && !holdFar && keep == 0) return "density3_growth_rule";
        if (state.hold && f.density == 3 && !holdFar)
            return f.captured ? "density3_hold_captured" : front ? "density3_hold_front"
                : radius ? "density3_hold_near" : "density3_hold";
        return "release_due";
    }
    void snapshot(const char* phase) {
        std::array<std::array<Band, 4>, NUM_HOUSES> bands{};
        const bool terminal = std::strcmp(phase, "end") == 0;
        for (const auto* structure : structureList) {
            const auto* lot = dynamic_cast<const ZoneStructure*>(structure);
            if (!lot || !lot->getOwner() || lot->getHealth() <= 0) continue;
            const House* owner = lot->isGarrisoned() && lot->getGarrisonHouse() ? lot->getGarrisonHouse() : lot->getOwner();
            const int h = owner->getHouseID();
            const auto& state = houses_[h];
            if (!state.bot) continue;
            const Fact f = fact(*lot, state);
            if (f.density < 0 || f.density > 3) throw std::runtime_error("Invalid native zone density");
            auto& band = bands[h][f.density];
            ++band.lots;
            band.held += int(f.occupants > 0);
            if (f.rearQuiet()) {
                ++band.rear;
                band.rearHeld += int(f.occupants > 0);
                band.rearMen += f.occupants;
                band.rearTroopers += f.troopers;
            }
            if (terminal && f.rearQuiet() && f.occupants && f.density < 3 && !f.captured && !f.foreign
                && state.grow && f.quiet >= kQuiet) ++quietHeld_;
            if (!f.occupants) continue;
            const auto key = std::make_pair(h, lot->getObjectID());
            if (std::strcmp(phase, "loaded") == 0 && f.holdFar()) farLoaded_[key] = {};
            else if (auto far = farLoaded_.find(key); far != farLoaded_.end() && !f.holdFar()) far->second.reclassified = true;
            const Coord at = lot->getLocation();
            SDL_Log("SAVE_REAR202_ZONE: {\"phase\":\"%s\",\"house\":%d,\"zone\":%u,\"item\":%d,\"x\":%d,\"y\":%d,"
                    "\"density\":%d,\"occupants\":%d,\"troopers\":%d,\"soldiers\":%d,\"rear_quiet\":%d,\"front\":%d,"
                    "\"unit_contact\":%d,\"building_contact\":%d,\"captured\":%d,\"captured_held\":%d,\"foreign\":%d,"
                    "\"reason\":\"%s\",\"old_reason\":\"%s\",\"hold_far\":%d,\"hold_near\":%d,\"hold_radius\":%d,"
                    "\"threat11\":%d,\"quiet_cycles\":%lld,\"resting\":%d,\"attack_marker\":%d,\"enemy_unit\":%u,"
                    "\"enemy_unit_item\":%d,\"enemy_unit_house\":%d,\"enemy_building\":%u,\"enemy_building_item\":%d,"
                    "\"nearest_visible_enemy\":%d,\"nearest_enemy\":%d,\"cycle\":%u}",
                phase, h, lot->getObjectID(), int(lot->getItemID()), at.x, at.y, f.density, f.occupants, f.troopers,
                f.soldiers, int(f.rearQuiet()), int(f.front), int(f.unitContact), int(f.buildingContact), int(f.captured),
                int(f.capturedHeld), int(f.foreign), f.reason, f.oldReason, int(f.holdFar()), int(f.holdNear),
                state.holdRadius, int(f.threat), f.quiet, int(f.resting), int(f.attacked), f.contactUnit,
                f.contactUnitItem, f.contactUnitHouse, f.contactBuilding, f.contactBuildingItem, f.nearestVisible,
                f.nearestAny, game_.getGameCycleCount());
        }
        for (int h = 0; h < NUM_HOUSES; ++h) {
            const auto& state = houses_[h];
            if (!state.bot) continue;
            const auto& force = state.bot->botConfig().force;
            SDL_Log("SAVE_REAR202_HOUSE: {\"phase\":\"%s\",\"house\":%d,\"hold\":%d,\"grow\":%d,\"front\":%d,"
                    "\"configured_front\":%d,\"human\":%d,\"active\":%d,\"override\":%d,\"config_hash\":\"%s\",\"cycle\":%u}",
                phase, h, int(state.hold), int(state.grow), int(state.front), int(force.zoneFrontGarrison), int(state.human),
                int(state.active), int(bool(state.bot->configOverride)), state.bot->botConfig().getConfigHash().c_str(),
                game_.getGameCycleCount());
            for (int density = 0; density < 4; ++density) {
                const auto& band = bands[h][density];
                SDL_Log("SAVE_REAR202_BAND: {\"phase\":\"%s\",\"house\":%d,\"density\":%d,\"lots\":%d,\"held\":%d,"
                        "\"rear_quiet\":%d,\"rear_quiet_held\":%d,\"rear_quiet_men\":%d,\"rear_quiet_troopers\":%d,"
                        "\"release_events\":%u,\"released_men\":%u,\"cycle\":%u}",
                    phase, h, density, band.lots, band.held, band.rear, band.rearHeld, band.rearMen, band.rearTroopers,
                    releaseEvents_[h][density], releasedMen_[h][density], game_.getGameCycleCount());
            }
        }
    }
    bool restore() {
        if (!enabled_) return true;
        SDL_LogOutputFunction current = nullptr;
        void* user = nullptr;
        SDL_LogGetOutputFunction(&current, &user);
        const bool intact = current == output && user == this;
        if (intact) SDL_LogSetOutputFunction(previous_, previousUser_);
        return intact;
    }
    static void SDLCALL output(void* data, int category, SDL_LogPriority priority, const char* message) {
        auto& self = *static_cast<Observer*>(data);
        if (self.previous_) self.previous_(self.previousUser_, category, priority, message);
        static constexpr char prefix[] = "ZONE_GARRISON: event=";
        if (std::strncmp(message, prefix, sizeof(prefix) - 1) != 0) return;
        if (SDL_ThreadID() != self.thread_) { ++self.foreignThread_; return; }
        try { self.event(Fields{message}); } catch (...) { ++self.observerErrors_; }
    }
    void event(const Fields& fields) {
        const int h = int(fields.number(" house=", -1));
        if (h < 0 || h >= NUM_HOUSES || !houses_[h].bot) return;
        const Uint32 id = Uint32(fields.number(" zone=", NONE_ID));
        const auto key = std::make_pair(h, id);
        const auto event = fields.text("event=");
        if (event == "order" || event == "order_ended") {
            const Uint32 unit = Uint32(fields.number(" unit="));
            if (event == "order" && released_.count(key)) orderReasons_[unit] = {id, std::string(fields.text(" why="))};
            else orderReasons_.erase(unit);
            return;
        }
        if (event == "hold_far_release") {
            const int men = int(fields.number(" deployed="));
            ++holdFarEvents_;
            holdFarMen_ += unsigned(std::max(0, men));
            farReleases_.try_emplace(key, Release{game_.getGameCycleCount(), int(fields.number(" density=")), men, false});
            SDL_Log("SAVE_REAR202_HOLDFAR: {\"house\":%d,\"zone\":%u,\"density\":%lld,\"men\":%d,\"remaining\":%lld,"
                    "\"loaded_far\":%d,\"after_load_cycles\":%u,\"cycle\":%u}",
                h, id, fields.number(" density="), men, fields.number(" remaining="), int(farLoaded_.count(key) != 0),
                game_.getGameCycleCount() - start_, game_.getGameCycleCount());
            return;
        }
        if (event == "grow_release") {
            const auto* lot = zone(id);
            if (!lot) { ++observerErrors_; return; }
            const Fact f = fact(*lot, houses_[h]);
            const int density = int(fields.number(" density=")), men = int(fields.number(" deployed="));
            if (density < 0 || density > 3) { ++observerErrors_; return; }
            ++releaseEvents_[h][density];
            releasedMen_[h][density] += unsigned(std::max(0, men));
            released_[key] = {game_.getGameCycleCount(), density, men, false};
            SDL_Log("SAVE_REAR202_RELEASE: {\"house\":%d,\"zone\":%u,\"density\":%d,\"men\":%d,\"remaining\":%lld,"
                    "\"rear_quiet\":%d,\"front\":%d,\"unit_contact\":%d,\"building_contact\":%d,\"cycle\":%u}",
                h, id, density, men, fields.number(" remaining="), int(f.rearQuiet()), int(f.front), int(f.unitContact),
                int(f.buildingContact), game_.getGameCycleCount());
        } else if (auto found = released_.find(key); found != released_.end()) {
            if (event == "grow_complete") found->second.grown = true;
            else if (event == "entered") {
                const auto* lot = zone(id);
                if (!lot) { ++observerErrors_; return; }
                const Fact f = fact(*lot, houses_[h]);
                const Uint32 unit = Uint32(fields.number(" unit="));
                const auto reason = orderReasons_.find(unit);
                const bool violation = houses_[h].grow && !f.captured && !f.foreign && f.density < 3
                    && !f.unitContact && !f.buildingContact && f.resting && f.quiet >= kQuiet;
                quietRefills_ += unsigned(violation);
                SDL_Log("SAVE_REAR202_REENTRY: {\"house\":%d,\"zone\":%u,\"unit\":%u,\"why\":\"%s\",\"density\":%d,"
                        "\"front\":%d,\"unit_contact\":%d,\"building_contact\":%d,\"resting\":%d,\"quiet_cycles\":%lld,"
                        "\"release_cycle\":%u,\"after_release_cycles\":%u,\"released_density\":%d,\"released_men\":%d,"
                        "\"grew_since_release\":%d,\"quiet_refill\":%d,\"cycle\":%u}",
                    h, id, unit, reason == orderReasons_.end() || reason->second.zone != id
                        ? "unattributed" : reason->second.why.c_str(), f.density,
                    int(f.front), int(f.unitContact), int(f.buildingContact), int(f.resting), f.quiet,
                    found->second.cycle, game_.getGameCycleCount() - found->second.cycle,
                    found->second.density, found->second.men,
                    int(found->second.grown), int(violation), game_.getGameCycleCount());
            }
        }
    }

    Game& game_;
    bool enabled_ = false;
    Uint32 start_ = 0, next_ = 0;
    SDL_threadID thread_ = 0;
    SDL_LogOutputFunction previous_ = nullptr;
    void* previousUser_ = nullptr;
    std::array<HouseState, NUM_HOUSES> houses_{};
    std::array<std::array<unsigned, 4>, NUM_HOUSES> releaseEvents_{}, releasedMen_{};
    std::map<std::pair<int, Uint32>, Release> released_;
    struct Far { bool reclassified = false; };
    std::map<std::pair<int, Uint32>, Far> farLoaded_;
    std::map<std::pair<int, Uint32>, Release> farReleases_;
    std::map<Uint32, Order> orderReasons_;
    std::atomic<unsigned> foreignThread_{0};
    unsigned observerErrors_ = 0, quietHeld_ = 0, quietRefills_ = 0, holdFarEvents_ = 0, holdFarMen_ = 0;
};
} // namespace SaveRearGarrisonAudit
