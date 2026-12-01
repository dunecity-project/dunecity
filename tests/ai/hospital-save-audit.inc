// Hospitals and wounded infantry in a loaded save (tests/ai/hospital-save-audit.py; Stefan, 2026-11-29:
// "just saved hospital save on mba. the infantry are not getting healed").
//
// HOSPITAL_SAVE_HOSPITAL: one JSON line per Hospital (in the census roster or drawn with the overlay):
// owner, place, roster/drawn, claims, patients, healed count, garrison, wounded own soldiers nearby.
// HOSPITAL_SAVE_UNIT: one JSON line per wounded soldier: house, health, place, garrison/carried, mode,
// forced, queued orders, trip, quiet clock, contact, the nearest own Hospital and the nearest at all,
// and its state: the trip stage, else the first test of the seek rule (HospitalCare.cpp
// considerSeeker) that keeps it where it is, in that rule's order ("due": every test passes).
// HOSPITAL_SAVE_AUDIT: one JSON summary per house and report.
//
// BALANCE_HOSPITAL_SAVE_AUDIT is the arm. 'natural' plays on with the AI. 'repair' first gives every
// wounded soldier on the map its owner's Repair order (CMD_UNIT_SENDTOREPAIR, the Repair button);
// 'walkin' right-clicks its nearest own Hospital (CMD_UNIT_MOVE2OBJECT); 'moveto' moves it onto that
// Hospital's tile (CMD_UNIT_MOVE2POS). BALANCE_HOSPITAL_SAVE_AUDIT_MINUTES game minutes (default 10)
// follow, with a report every minute; HOSPITAL_SAVE_ORDERED follows the ordered soldiers.
#include <Command.h>
#include <CommandManager.h>
#include <dunecity/CitySimulation.h>
#include <dunecity/HospitalCare.h>
#include <players/QuantBot.h>
#include <structures/ZoneStructure.h>
#include <units/GroundUnit.h>
#include <units/UnitBase.h>
#include <algorithm>
#include <sand.h>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace HospitalSaveAudit {
namespace HC = DuneCity::HospitalCare;
using DuneCity::HospitalTrip;

inline DuneCity::HospitalCareState& care(Game& game) { return game.getCitySimulation()->hospitalCare(); }

inline bool rostered(const DuneCity::HospitalCareState& c, Uint32 id) {
    for (const auto& [zone, overlay] : c.overlays())
        if (zone == id && overlay == static_cast<uint8_t>(ZoneStructure::CivicOverlay::Hospital)) return true;
    return false;
}

/// Chebyshev distance from a tile to a structure's footprint: 0 on it, 1 beside it.
inline int footprint(const StructureBase* s, Coord at) {
    const Coord o = s->getLocation();
    const int dx = std::max({o.x - at.x, at.x - (o.x + s->getStructureSizeX() - 1), 0});
    const int dy = std::max({o.y - at.y, at.y - (o.y + s->getStructureSizeY() - 1), 0});
    return std::max(dx, dy);
}

inline const char* stageName(HospitalTrip::Stage s) {
    return s == HospitalTrip::Stage::Travelling ? "travelling" : s == HospitalTrip::Stage::Waiting ? "waiting" : "healing";
}

/// Every Hospital the game knows: in the census roster or drawn with the overlay.
inline std::vector<ZoneStructure*> hospitals(Game& game) {
    std::vector<ZoneStructure*> out;
    const auto& c = care(game);
    for (auto* s : structureList) {
        auto* zone = dynamic_cast<ZoneStructure*>(s);
        if (zone && (zone->getCivicOverlay() == ZoneStructure::CivicOverlay::Hospital || rostered(c, zone->getObjectID())))
            out.push_back(zone);
    }
    return out;
}

inline bool botSends(const House* house) {
    for (const auto& player : house->getPlayerList())
        if (const auto* bot = dynamic_cast<const QuantBot*>(player.get()); bot && bot->sendsInfantryToHospital()) return true;
    return false;
}

/// The soldier's state: its trip's stage, garrisoned or carried, else the first test of the seek rule
/// (considerSeeker, in its order) that keeps it where it is; "due" when every test passes.
inline std::string state(Game& game, GroundUnit* unit) {
    auto& c = care(game);
    if (const auto* t = c.trip(unit->getObjectID())) return std::string("trip_") + stageName(t->stage);
    const ATTACKMODE mode = unit->getAttackMode();
    if (!HC::canBeHealed(unit)) return "cannot_heal";
    if (unit->isPickedUp()) return unit->getGarrisonHost() ? "garrisoned" : "carried";
    if (!unit->isActive()) return "inactive";
    if (unit->wasForced()) return "forced";
    if (mode == HOLD) return "hold";
    if (mode == CAPTURE) return "capture";
    if (mode == CARRYALLREQUESTED) return "carryall_requested";
    if (unit->isAwaitingPickup()) return "awaiting_pickup";
    if (unit->hasBookedCarrier()) return "booked_carrier";
    if (!unit->getOrderQueue().empty()) return "order_queue";
    if (unit->getHealth() * 100 >= unit->getMaxHealth() * DuneCity::kHospitalSeekHealthPercent) return "above_seek_health";
    if (HC::inContact(unit)) return "contact";
    const auto it = c.quietSince().find(unit->getObjectID());
    if (it == c.quietSince().end() || game.getGameCycleCount() - it->second < DuneCity::kHospitalQuietCycles) return "quiet_wait";
    return "due";
}

inline std::string counts(const std::map<std::string, int>& m) {
    std::ostringstream out;
    bool first = true;
    for (const auto& [k, n] : m) { out << (first ? "" : ",") << "\"" << k << "\":" << n; first = false; }
    return "{" + out.str() + "}";
}

/// getAttackModeNameByMode throws for the two modes no order menu offers.
inline std::string modeName(ATTACKMODE mode) {
    if (mode == RETREAT) return "Retreat";
    if (mode == CARRYALLREQUESTED) return "Carryall Requested";
    return getAttackModeNameByMode(mode);
}

/// Health bands of a wounded soldier: below the seek rule's 40%, 40-49%, 50% and over.
inline const char* band(const UnitBase* unit) {
    if (unit->getHealth() * 100 < unit->getMaxHealth() * DuneCity::kHospitalSeekHealthPercent) return "below_40";
    if (unit->getHealth() * 2 < unit->getMaxHealth()) return "40_to_49";
    return "50_to_99";
}

struct Nearest { const ZoneStructure* zone = nullptr; int distance = -1; };

inline Nearest nearest(const std::vector<ZoneStructure*>& list, Coord at, const House* owner, const DuneCity::HospitalCareState& c) {
    Nearest best;
    for (const auto* zone : list) {
        if (owner && (zone->getOwner() != owner || !rostered(c, zone->getObjectID()) || zone->getHealth() <= 0)) continue;
        const int d = footprint(zone, at);
        if (!best.zone || d < best.distance) best = {zone, d};
    }
    return best;
}

/// The HP soldiers in a bed gained, and the bed-cycles they spent there, since the last report.
struct HealMeter {
    std::map<Uint32, int> last;
    long long gained = 0, bedCycles = 0;
    void tick(Game& game) {
        std::map<Uint32, int> now;
        for (const auto& [id, t] : care(game).trips()) {
            if (t.stage != HospitalTrip::Stage::Healing) continue;
            const auto* unit = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(id));
            if (!unit) continue;
            const int hp = unit->getHealth().lround();
            if (const auto it = last.find(id); it != last.end() && hp > it->second) gained += hp - it->second;
            now[id] = hp;
            ++bedCycles;
        }
        last = std::move(now);
    }
};

inline void report(Game& game, const char* phase, HealMeter& meter, bool units) {
    auto& c = care(game);
    const auto& options = game.getGameInitSettings().getGameOptions();
    const double minute = game.getGameCycleCount() / double(MILLI2CYCLES(60000));
    const auto list = hospitals(game);
    for (const auto* zone : list) {
        int near3 = 0, near8 = 0;
        for (const auto* u : unitList) {
            if (!u->isInfantry() || u->getOwner() != zone->getOwner() || u->getHealth() >= u->getMaxHealth()) continue;
            const int d = footprint(zone, u->getLocation());
            near3 += d <= 3;
            near8 += d <= 8;
        }
        SDL_Log("HOSPITAL_SAVE_HOSPITAL: {\"phase\":\"%s\",\"minute\":%.2f,\"zone\":%u,\"house\":%d,\"x\":%d,\"y\":%d,"
                "\"rostered\":%d,\"drawn\":%d,\"residential\":%d,\"health\":%d,\"max_health\":%d,\"claims\":%d,\"patients\":%d,"
                "\"healed\":%u,\"garrison\":%d,\"locked\":%d,\"wounded_own_within_3\":%d,\"wounded_own_within_8\":%d}",
                phase, minute, zone->getObjectID(), zone->getOwner()->getHouseID(), zone->getLocation().x, zone->getLocation().y,
                int(rostered(c, zone->getObjectID())), int(zone->getCivicOverlay() == ZoneStructure::CivicOverlay::Hospital),
                int(zone->getZoneType() == DuneCity::ZoneType::Residential), zone->getHealth().lround(), zone->getMaxHealth(),
                c.claims(zone->getObjectID()), c.patients(zone->getObjectID()), c.healed(zone->getObjectID()),
                zone->getGarrisonSize(), int(HC::isLockedHospital(zone)), near3, near8);
    }
    for (int hid = 0; hid < NUM_HOUSES; ++hid) {
        House* house = game.getHouse(hid);
        if (!house) continue;
        std::ostringstream players;
        bool first = true;
        for (const auto& p : house->getPlayerList()) {
            players << (first ? "" : ",") << "\"" << p->getPlayerclass() << "\"";
            first = false;
        }
        std::map<std::string, int> wounded, badly, trips, bands, bandStates;
        int infantry = 0, woundedCount = 0, below = 0, besideOwn = 0, within8Own = 0;
        for (auto* u : unitList) {
            if (!u->isInfantry() || u->getOwner() != house) continue;
            ++infantry;
            auto* unit = dynamic_cast<GroundUnit*>(u);
            if (!unit || unit->getHealth() >= unit->getMaxHealth()) continue;
            ++woundedCount;
            const bool isBadly = unit->getHealth() * 100 < unit->getMaxHealth() * DuneCity::kHospitalSeekHealthPercent;
            below += isBadly;
            const std::string why = state(game, unit);
            ++wounded[why];
            if (isBadly) ++badly[why];
            ++bands[band(unit)];
            ++bandStates[std::string(band(unit)) + ":" + why];
            const Nearest own = nearest(list, unit->getLocation(), house, c);
            const Nearest any = nearest(list, unit->getLocation(), nullptr, c);
            besideOwn += own.zone && own.distance <= 1;
            within8Own += own.zone && own.distance <= 8;
            if (!units) continue;
            const auto* trip = c.trip(unit->getObjectID());
            const auto quiet = c.quietSince().find(unit->getObjectID());
            const auto* host = unit->isPickedUp() ? unit->getGarrisonHost() : nullptr;
            const auto* target = unit->getTarget();
            SDL_Log("HOSPITAL_SAVE_UNIT: {\"phase\":\"%s\",\"minute\":%.2f,\"house\":%d,\"unit\":%u,\"item\":\"%s\",\"hp\":%d,"
                    "\"max_hp\":%d,\"x\":%d,\"y\":%d,\"state\":\"%s\",\"mode\":\"%s\",\"forced\":%d,\"orders\":%d,\"active\":%d,"
                    "\"picked_up\":%d,\"garrison_zone\":%u,\"contact\":%d,\"quiet_cycles\":%lld,\"trip_hospital\":%u,"
                    "\"trip_stage\":\"%s\",\"own_hospital\":%u,\"own_distance\":%d,\"own_claims\":%d,\"any_hospital\":%u,"
                    "\"any_house\":%d,\"any_distance\":%d,\"dest_x\":%d,\"dest_y\":%d,\"target\":%u,\"target_house\":%d}",
                    phase, minute, hid, unit->getObjectID(), getItemNameByID(unit->getItemID()).c_str(), unit->getHealth().lround(),
                    unit->getMaxHealth(), unit->getLocation().x, unit->getLocation().y, why.c_str(),
                    modeName(unit->getAttackMode()).c_str(), int(unit->wasForced()), int(unit->getOrderQueue().size()),
                    int(unit->isActive()), int(unit->isPickedUp()), host ? host->getObjectID() : 0u,
                    int(unit->isActive() && HC::inContact(unit)),
                    quiet == c.quietSince().end() ? -1LL : static_cast<long long>(game.getGameCycleCount() - quiet->second),
                    trip ? trip->hospitalID : 0u, trip ? stageName(trip->stage) : "", own.zone ? own.zone->getObjectID() : 0u,
                    own.distance, own.zone ? c.claims(own.zone->getObjectID()) : 0, any.zone ? any.zone->getObjectID() : 0u,
                    any.zone ? any.zone->getOwner()->getHouseID() : -1, any.distance, unit->getDestination().x,
                    unit->getDestination().y, target ? target->getObjectID() : 0u,
                    target && target->getOwner() ? target->getOwner()->getHouseID() : -1);
        }
        for (const auto& [id, t] : c.trips()) {
            const auto* unit = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(id));
            if (unit && unit->getOwner() == house) ++trips[stageName(t.stage)];
        }
        int rosterCount = 0, drawnCount = 0, claims = 0, patients = 0;
        long long healed = 0;
        for (const auto* zone : list) {
            if (zone->getOwner() != house) continue;
            rosterCount += rostered(c, zone->getObjectID());
            drawnCount += zone->getCivicOverlay() == ZoneStructure::CivicOverlay::Hospital;
            claims += c.claims(zone->getObjectID());
            patients += c.patients(zone->getObjectID());
            healed += c.healed(zone->getObjectID());
        }
        SDL_Log("HOSPITAL_SAVE_AUDIT: {\"phase\":\"%s\",\"minute\":%.2f,\"cycle\":%u,\"house\":%d,\"players\":[%s],"
                "\"hospital_care\":%d,\"seek_rule\":%d,\"garrisons\":%d,\"bot_sends\":%d,\"infantry\":%d,\"wounded\":%d,"
                "\"below_seek_health\":%d,\"wounded_beside_own_hospital\":%d,\"wounded_within_8_own_hospital\":%d,"
                "\"states\":%s,\"states_below_seek_health\":%s,\"bands\":%s,\"band_states\":%s,\"trips\":%s,"
                "\"hospitals_rostered\":%d,\"hospitals_drawn\":%d,"
                "\"claims\":%d,\"patients\":%d,\"healed_total\":%lld,\"bed_hp_gained\":%lld,\"bed_cycles\":%lld}",
                phase, minute, game.getGameCycleCount(), hid, players.str().c_str(), int(options.hospitalCare),
                int(options.woundedInfantrySeekHospital), int(options.garrisoningAndCapturing), int(botSends(house)), infantry,
                woundedCount, below, besideOwn, within8Own, counts(wounded).c_str(), counts(badly).c_str(), counts(bands).c_str(),
                counts(bandStates).c_str(), counts(trips).c_str(),
                rosterCount, drawnCount, claims, patients, healed, meter.gained, meter.bedCycles);
    }
    meter.gained = meter.bedCycles = 0;
}

/// A soldier given an order by the arm, and what became of it.
struct Ordered {
    Uint32 id = 0;
    int house = -1, startHp = 0;
    std::string startState, startBand;
    bool trip = false, bed = false;
};

inline void followOrdered(Game& game, std::vector<Ordered>& ordered) {
    for (auto& o : ordered) {
        const auto* t = care(game).trip(o.id);
        o.trip |= t != nullptr;
        o.bed |= t && t->stage == HospitalTrip::Stage::Healing;
    }
}

inline void reportOrdered(Game& game, const char* phase, const std::vector<Ordered>& ordered, bool rows) {
    std::map<std::string, int> now, outcomes;
    int trip = 0, bed = 0, full = 0, dead = 0;
    for (const auto& o : ordered) {
        auto* unit = dynamic_cast<GroundUnit*>(game.getObjectManager().getObject(o.id));
        const bool alive = unit && unit->getHealth() > 0;
        trip += o.trip;
        bed += o.bed;
        dead += !alive;
        full += alive && unit->getHealth() >= unit->getMaxHealth();
        const std::string st = !alive ? "dead" : unit->getHealth() >= unit->getMaxHealth() ? "full" : state(game, unit);
        ++now[st];
        ++outcomes[o.startBand + ":" + (st == "full" || st == "dead" ? st : o.bed ? "bed" : o.trip ? "trip" : "no_trip")];
        if (rows)
            SDL_Log("HOSPITAL_SAVE_ORDERED_UNIT: {\"phase\":\"%s\",\"unit\":%u,\"house\":%d,\"start_hp\":%d,\"start_state\":\"%s\","
                    "\"start_band\":\"%s\",\"hp\":%d,\"max_hp\":%d,\"trip\":%d,\"bed\":%d,\"state\":\"%s\"}",
                    phase, o.id, o.house, o.startHp, o.startState.c_str(), o.startBand.c_str(), alive ? unit->getHealth().lround() : 0,
                    alive ? unit->getMaxHealth() : 0, int(o.trip), int(o.bed), st.c_str());
    }
    SDL_Log("HOSPITAL_SAVE_ORDERED: {\"phase\":\"%s\",\"minute\":%.2f,\"ordered\":%d,\"ever_trip\":%d,\"ever_bed\":%d,"
            "\"full\":%d,\"dead\":%d,\"states\":%s,\"band_outcomes\":%s}",
            phase, game.getGameCycleCount() / double(MILLI2CYCLES(60000)), int(ordered.size()), trip, bed, full, dead,
            counts(now).c_str(), counts(outcomes).c_str());
}

/// The arm's order for every wounded soldier on the map, given by its own house's player.
inline std::vector<Ordered> order(Game& game, const std::string& arm) {
    std::vector<Ordered> ordered;
    if (arm == "natural") return ordered;
    if (arm != "repair" && arm != "walkin" && arm != "moveto")
        throw std::runtime_error("BALANCE_HOSPITAL_SAVE_AUDIT must be natural, repair, walkin or moveto");
    auto& c = care(game);
    const auto list = hospitals(game);
    int skipped = 0;
    for (auto* u : unitList) {
        auto* unit = dynamic_cast<GroundUnit*>(u);
        if (!unit || !unit->isInfantry() || unit->getHealth() >= unit->getMaxHealth() || !unit->isActive()
            || unit->isPickedUp() || unit->getOwner()->getPlayerList().empty()) continue;
        const Uint8 player = unit->getOwner()->getPlayerList().front()->getPlayerID();
        const Nearest own = nearest(list, unit->getLocation(), unit->getOwner(), c);
        if (arm == "repair") {
            game.getCommandManager().addCommand(Command(player, CMD_UNIT_SENDTOREPAIR, unit->getObjectID()));
        } else if (!own.zone) {
            ++skipped;
            continue;
        } else if (arm == "walkin") {
            game.getCommandManager().addCommand(Command(player, CMD_UNIT_MOVE2OBJECT, unit->getObjectID(), own.zone->getObjectID()));
        } else {
            const Coord at = own.zone->getLocation();
            game.getCommandManager().addCommand(Command(player, CMD_UNIT_MOVE2POS, unit->getObjectID(), Uint32(at.x), Uint32(at.y), 1u));
        }
        ordered.push_back({unit->getObjectID(), unit->getOwner()->getHouseID(), unit->getHealth().lround(), state(game, unit),
                           band(unit)});
    }
    SDL_Log("HOSPITAL_SAVE_ORDERS: arm=%s ordered=%d skipped_no_own_hospital=%d cycle=%u", arm.c_str(), int(ordered.size()),
            skipped, game.getGameCycleCount());
    return ordered;
}

inline void run(Game& game) {
    const std::string arm = std::getenv("BALANCE_HOSPITAL_SAVE_AUDIT");
    const char* minutesText = std::getenv("BALANCE_HOSPITAL_SAVE_AUDIT_MINUTES");
    const int minutes = minutesText ? std::max(0, std::atoi(minutesText)) : 10;
    HealMeter meter;
    report(game, "loaded", meter, true);
    auto ordered = order(game, arm);
    const Uint32 minute = MILLI2CYCLES(60000), start = game.getGameCycleCount(), end = start + minute * Uint32(minutes);
    Uint32 next = start + minute;
    while (game.getGameCycleCount() < end && !game.finished) {
        game.updateGameState();
        meter.tick(game);
        followOrdered(game, ordered);
        if (game.getGameCycleCount() >= next) {
            report(game, "periodic", meter, false);
            if (!ordered.empty()) reportOrdered(game, "periodic", ordered, false);
            next += minute;
        }
    }
    report(game, "end", meter, true);
    if (!ordered.empty()) reportOrdered(game, "end", ordered, true);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=1 seed=%u attack_percent=100 partner=hard enemy=hard cycle=%u outcome=hospital_save_audit",
            game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
} // namespace HospitalSaveAudit
