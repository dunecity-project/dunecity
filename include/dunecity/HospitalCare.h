/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef DUNECITY_HOSPITALCARE_H
#define DUNECITY_HOSPITALCARE_H

// Hospitals heal infantry (Stefan, 2026-11-27: "i want troopers and infantry to be able to be
// healed / repaied via a hospital R zone - carryalls can also pick them up in dune city. a single
// hispital can heal up to 5 men at a time. while a hospital is healing me or while a unit is
// walking to get healed or being carryalled to be healed it cannot change type from hospital to
// something else").
//
// A Hospital is an own Residential zone the city census marked with the Hospital civic overlay
// (CitySimulation::runZoneGrowth). A wounded soldier sent for repair (CMD_UNIT_SENDTOREPAIR, or
// the engine's automatic rule) walks - or is flown by a Carryall - to a free tile beside it and
// heals standing there. Up to kHospitalBeds soldiers heal at once; the rest wait beside it.
//
// Every trip (walking, carried, waiting, healing) is a claim on its Hospital, and a claimed
// Hospital keeps its overlay through every census: it cannot turn into an ordinary Residential
// zone or a Church while a soldier depends on it (isLockedHospital). The claim ends when the
// soldier is healed, dies, is ordered elsewhere, changes owner, or the zone is lost.
//
// The trips and the census overlays are saved in the CitySimulation stream
// (SAVEGAMEVERSION_HOSPITAL_CARE), so a reloaded game heals, locks and dispatches exactly as the
// uninterrupted one; each Hospital's healed-infantry count follows from
// SAVEGAMEVERSION_HOSPITAL_HEALED_COUNT. HospitalCareState is plain data (unit tested); the game-side rules that read
// units and structures are the HospitalCare functions below (src/dunecity/HospitalCare.cpp).

#include <DataTypes.h>
#include <misc/InputStream.h>
#include <misc/OutputStream.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

class GroundUnit;
class House;
class StructureBase;
class UnitBase;
class ZoneStructure;

namespace DuneCity {

/// A Hospital heals at most this many soldiers at a time.
constexpr int kHospitalBeds = 5;
/// One hit point per patient every this many game cycles (a quarter of a Repair Yard's rate for a
/// single vehicle; five beds make a Hospital 1.25 Repair Yards of throughput). Healing is free
/// (Stefan, 2026-11-29: "healing is free"); until protocol 205 it cost 0.2 credits a hit point, and
/// a house without credits healed nobody.
constexpr int kHospitalHealIntervalCycles = 4;
/// The automatic rule sends a soldier below half health, as a Repair Yard's rule does vehicles.
constexpr int kHospitalAutoHealthPercent = 50;
/// The automatic rule and a waiting soldier look again every this many cycles.
constexpr int kHospitalRecheckCycles = 32;
/// QuantBot (HospitalInfantry): a soldier below this share of its health goes to a Hospital...
constexpr int kHospitalBotHealthPercent = 60;
/// ...once no armed enemy has had it in reach for this many cycles (8 s at the default speed).
/// The first measurement sent soldiers the moment they were hit: 637 of 891 trips a game ended
/// with the soldier dead on the way, a median 169 cycles after it was sent.
constexpr uint32_t kHospitalQuietCycles = 500;
/// Wounded Infantry Seek Hospital (match rule, protocol 198): any house's soldier below this share
/// of its health goes to a Hospital, after the same quiet time as a QuantBot's (Stefan, 2026-11-29:
/// "we also need badly wounded infantry to request pickup or walk to get repaired"). Below half
/// health, as the yellow health bar shows a badly damaged unit (BADLYDAMAGEDRATIO) and the automatic
/// rule above sends one. Until protocol 241 it was 40%, under what a collapsing garrison leaves its
/// survivors (its 50% damage takes a full Trooper to 22 of 45 HP): in Stefan's 2026-11-29 hospital
/// save 192 of 309 wounded AI infantry stood idle at 22/45 beside free beds and were never sent.
constexpr int kHospitalSeekHealthPercent = 50;
/// The contact scan looks this many tiles round the soldier (the longest weapon reach in play).
constexpr int kHospitalContactScanTiles = 9;
/// A walk that has come no closer to its Hospital for this many cycles (one game minute at the
/// default speed) is abandoned: the route is blocked. A Soldier needs about 300 cycles a tile.
constexpr uint32_t kHospitalTripStallCycles = 3750;

// Civic overlay pacing (CitySimulation::runZoneGrowth), in city days (48 a city year: a game minute,
// two with Slow City Year). Stefan, 2026-11-27: "make buildings change type much slower, especially
// hospitals the building type keeps changing from hospital to something else". The census used to
// re-pick every Hospital and Church each city day as every Nth populated zone, so any zone growing
// or emptying moved them. Micropolis (zone.cpp doHospitalChurch, makeHospital) keeps a Hospital
// until there are too many, then removes each surplus one with a 1-in-20 chance a city day, and
// adds at most one every two days. Here an overlay stays on its zone; a house gains or loses at
// most one Hospital (and one Church) per spacing, and only one older than its minimum lifetime is
// taken away.
/// A Hospital stays at least four city years (eight game minutes with Slow City Year).
constexpr uint32_t kHospitalMinLifeDays = 4 * 48;
/// A house gets at most one new Hospital a quarter year...
constexpr uint32_t kHospitalAddSpacingDays = 12;
/// ...and loses at most one surplus Hospital a city year.
constexpr uint32_t kHospitalRemoveSpacingDays = 48;
/// A Church stays at least two city years; one new Church a quarter year, one removed a half year.
constexpr uint32_t kChurchMinLifeDays = 2 * 48;
constexpr uint32_t kChurchAddSpacingDays = 12;
constexpr uint32_t kChurchRemoveSpacingDays = 24;
/// A move order ending on or beside an own Hospital (Chebyshev distance to the footprint) walks a
/// wounded soldier in to heal; a formation slot counts within two tiles, as a group spreads out.
constexpr int kHospitalWalkInTiles = 1;
constexpr int kHospitalWalkInFormationTiles = 2;

/// One soldier's claim on a Hospital.
struct HospitalTrip {
    enum class Stage : uint8_t { Travelling = 0, Waiting = 1, Healing = 2 };

    uint32_t hospitalID = 0;
    int16_t spotX = -1, spotY = -1;   ///< The tile beside the Hospital it walks or is flown to.
    Stage stage = Stage::Travelling;
    bool carried = false;            ///< Seen inside a Carryall since the last walking order.
    uint32_t startCycle = 0;         ///< Cycle of the dispatch or of the last step closer.
    int16_t bestDistance = 0x7fff;   ///< Closest the walk has come, in tiles (stall detection).
    /// The attack mode a healing soldier had before it held its bed (HOLD while healing, so it fires
    /// from the bed but does not chase off it); restored when the trip ends. 0xff: not healing yet.
    uint8_t priorMode = 0xff;

    bool operator==(const HospitalTrip& o) const {
        return hospitalID == o.hospitalID && spotX == o.spotX && spotY == o.spotY && stage == o.stage
            && carried == o.carried && startCycle == o.startCycle && bestDistance == o.bestDistance
            && priorMode == o.priorMode;
    }
};

/// Plain, saved state: the trips by soldier object ID and the census overlays by zone object ID.
class HospitalCareState {
public:
    using Trips = std::map<uint32_t, HospitalTrip>;
    using Overlays = std::vector<std::pair<uint32_t, uint8_t>>;  ///< (zone ID, civic overlay)

    const Trips& trips() const { return trips_; }
    Trips& trips() { return trips_; }
    const HospitalTrip* trip(uint32_t unitID) const {
        const auto it = trips_.find(unitID);
        return it == trips_.end() ? nullptr : &it->second;
    }
    void setTrip(uint32_t unitID, const HospitalTrip& trip) { trips_[unitID] = trip; }
    void cancel(uint32_t unitID) { trips_.erase(unitID); }

    /// Trips of any stage on this Hospital: walking, carried, waiting or healing.
    int claims(uint32_t hospitalID) const {
        int n = 0;
        for(const auto& [id, t] : trips_) if(t.hospitalID == hospitalID) ++n;
        return n;
    }
    /// Soldiers healing in this Hospital's beds.
    int patients(uint32_t hospitalID) const {
        int n = 0;
        for(const auto& [id, t] : trips_)
            if(t.hospitalID == hospitalID && t.stage == HospitalTrip::Stage::Healing) ++n;
        return n;
    }
    bool isClaimed(uint32_t hospitalID) const {
        for(const auto& [id, t] : trips_) if(t.hospitalID == hospitalID) return true;
        return false;
    }
    bool bedFree(uint32_t hospitalID) const { return patients(hospitalID) < kHospitalBeds; }

    const Overlays& overlays() const { return overlays_; }
    void setOverlays(Overlays overlays) { overlays_ = std::move(overlays); }

    /// QuantBot soldiers below kHospitalBotHealthPercent with no enemy in reach: the cycle each was
    /// first seen out of contact (HospitalInfantry's quiet rule). Rebuilt on every recheck.
    using QuietClocks = std::map<uint32_t, uint32_t>;
    const QuietClocks& quietSince() const { return quietSince_; }
    void setQuietSince(QuietClocks clocks) { quietSince_ = std::move(clocks); }

    /// Civic overlay pacing: the city day (+1; 0 unknown) each overlay was put on its zone, and per
    /// house the day (+1; 0 never) of its last Hospital and Church change. Saved from
    /// SAVEGAMEVERSION_CIVIC_PACING (savePacing / loadPacing, after the block above).
    using OverlayDays = std::map<uint32_t, uint32_t>;
    struct HouseChanges { uint32_t hospital = 0, church = 0; bool operator==(const HouseChanges& o) const { return hospital == o.hospital && church == o.church; } };
    const OverlayDays& overlayDays() const { return overlayDays_; }
    void setOverlayDays(OverlayDays days) { overlayDays_ = std::move(days); }
    const std::vector<HouseChanges>& houseChanges() const { return houseChanges_; }
    HouseChanges& houseChanges(size_t house) {
        if(houseChanges_.size() <= house) houseChanges_.resize(house + 1);
        return houseChanges_[house];
    }

    /// Infantry healed to full, by Hospital zone ID, for the zone panel (Stefan, 2026-11-29: "make
    /// hospitals have stats on how many infantry they have healed"). Saved from
    /// SAVEGAMEVERSION_HOSPITAL_HEALED_COUNT (saveHealed / loadHealed, after the pacing record); an
    /// older save starts every Hospital at 0. An entry goes with its zone.
    using HealedCounts = std::map<uint32_t, uint32_t>;
    const HealedCounts& healedCounts() const { return healed_; }
    uint32_t healed(uint32_t hospitalID) const {
        const auto it = healed_.find(hospitalID);
        return it == healed_.end() ? 0 : it->second;
    }
    void addHealed(uint32_t hospitalID) { ++healed_[hospitalID]; }
    void forgetHealed(uint32_t hospitalID) { healed_.erase(hospitalID); }

    void clear() { trips_.clear(); overlays_.clear(); quietSince_.clear(); clearPacing(); healed_.clear(); }
    void clearPacing() { overlayDays_.clear(); houseChanges_.clear(); }

    void saveHealed(OutputStream& stream) const {
        stream.writeUint32(static_cast<Uint32>(healed_.size()));
        for(const auto& [zone, count] : healed_) {
            stream.writeUint32(zone);
            stream.writeUint32(count);
        }
    }

    void loadHealed(InputStream& stream) {
        healed_.clear();
        const Uint32 count = stream.readUint32();
        stream.requireReadableElements(count, 8);
        for(Uint32 i = 0; i < count; ++i) {
            const Uint32 zone = stream.readUint32();
            healed_[zone] = stream.readUint32();
        }
    }

    void savePacing(OutputStream& stream) const {
        stream.writeUint32(static_cast<Uint32>(overlayDays_.size()));
        for(const auto& [zone, day] : overlayDays_) {
            stream.writeUint32(zone);
            stream.writeUint32(day);
        }
        stream.writeUint32(static_cast<Uint32>(houseChanges_.size()));
        for(const auto& h : houseChanges_) {
            stream.writeUint32(h.hospital);
            stream.writeUint32(h.church);
        }
    }

    void loadPacing(InputStream& stream) {
        clearPacing();
        const Uint32 dayCount = stream.readUint32();
        stream.requireReadableElements(dayCount, 8);
        for(Uint32 i = 0; i < dayCount; ++i) {
            const Uint32 zone = stream.readUint32();
            overlayDays_[zone] = stream.readUint32();
        }
        const Uint32 houses = stream.readUint32();
        if(houses > 64) throw std::runtime_error("Invalid civic pacing house count.");
        stream.requireReadableElements(houses, 8);
        houseChanges_.resize(houses);
        for(auto& h : houseChanges_) {
            h.hospital = stream.readUint32();
            h.church = stream.readUint32();
        }
    }

    void save(OutputStream& stream) const {
        stream.writeUint32(static_cast<Uint32>(overlays_.size()));
        for(const auto& [zone, overlay] : overlays_) {
            stream.writeUint32(zone);
            stream.writeUint8(overlay);
        }
        stream.writeUint32(static_cast<Uint32>(trips_.size()));
        for(const auto& [unit, t] : trips_) {
            stream.writeUint32(unit);
            stream.writeUint32(t.hospitalID);
            stream.writeSint16(t.spotX);
            stream.writeSint16(t.spotY);
            stream.writeUint8(static_cast<Uint8>(t.stage));
            stream.writeBool(t.carried);
            stream.writeUint32(t.startCycle);
            stream.writeSint16(t.bestDistance);
            stream.writeUint8(t.priorMode);
        }
        stream.writeUint32(static_cast<Uint32>(quietSince_.size()));
        for(const auto& [unit, since] : quietSince_) {
            stream.writeUint32(unit);
            stream.writeUint32(since);
        }
    }

    void load(InputStream& stream) {
        trips_.clear(); overlays_.clear(); quietSince_.clear();
        const Uint32 overlayCount = stream.readUint32();
        stream.requireReadableElements(overlayCount, 5);
        for(Uint32 i = 0; i < overlayCount; ++i) {
            const Uint32 zone = stream.readUint32();
            const Uint8 overlay = stream.readUint8();
            if(overlay > 2) throw std::runtime_error("Invalid civic overlay.");
            overlays_.emplace_back(zone, overlay);
        }
        const Uint32 tripCount = stream.readUint32();
        stream.requireReadableElements(tripCount, 21);
        for(Uint32 i = 0; i < tripCount; ++i) {
            const Uint32 unit = stream.readUint32();
            HospitalTrip t;
            t.hospitalID = stream.readUint32();
            t.spotX = stream.readSint16();
            t.spotY = stream.readSint16();
            const Uint8 stage = stream.readUint8();
            if(stage > 2) throw std::runtime_error("Invalid hospital trip stage.");
            t.stage = static_cast<HospitalTrip::Stage>(stage);
            t.carried = stream.readBool();
            t.startCycle = stream.readUint32();
            t.bestDistance = stream.readSint16();
            t.priorMode = stream.readUint8();
            trips_[unit] = t;
        }
        const Uint32 quietCount = stream.readUint32();
        stream.requireReadableElements(quietCount, 8);
        for(Uint32 i = 0; i < quietCount; ++i) {
            const Uint32 unit = stream.readUint32();
            quietSince_[unit] = stream.readUint32();
        }
    }

private:
    Trips trips_;
    Overlays overlays_;
    QuietClocks quietSince_;
    OverlayDays overlayDays_;
    std::vector<HouseChanges> houseChanges_;
    HealedCounts healed_;
};

/// Game-side rules (src/dunecity/HospitalCare.cpp). All of them are no-ops outside a city game or
/// with the match rule Hospital Care off.
namespace HospitalCare {

/// The match rule (Game Options "Hospital Care", default on) in a running city game.
bool enabled();

/// An own, standing Residential zone with the Hospital overlay.
bool isHospital(const StructureBase* structure);

/// True while any soldier heals at, waits at, walks to or is carried to this Hospital. A locked
/// Hospital keeps its overlay; redevelopment must not demolish or retype it.
bool isLockedHospital(const StructureBase* zone);

/// Soldiers healing at this Hospital now (0..kHospitalBeds).
int patientCount(const StructureBase* zone);

/// Infantry this Hospital has healed to full (the zone panel's "Healed" line).
uint32_t healedCount(const StructureBase* zone);

/// The soldier's Hospital trip, or nullptr.
const HospitalTrip* tripOf(const UnitBase* unit);

/// True when \a unit is infantry that a Hospital may heal (not a Saboteur, not deviated).
bool canBeHealed(const UnitBase* unit);

/// The explicit repair order for infantry. Sends a wounded soldier to the nearest own Hospital
/// with a free bed (the nearest one at all when every bed is claimed), asking for a Carryall when
/// it is far. Returns false when there is no Hospital, so the caller can fall back to a Repair
/// Yard. A soldier already on a trip keeps it (idempotent: a Carryall's pickup repeats the order).
bool sendToHospital(GroundUnit* unit);

/// Walk-in (Stefan, 2026-11-27: "allow a infrantry or trooper to be walked / moved into a hospital
/// to heal"): the own Hospital a player's order walks this wounded soldier into, or nullptr.
/// \a target is the order's object (a right-click on the Hospital, or the Capture cursor on it);
/// otherwise \a tile, the order's destination, must be on the Hospital or within \a tiles of it.
/// Human houses; an AI house only with QuantBot HospitalInfantry on. Full health, a Saboteur or
/// the rule off: nullptr, and the order is an ordinary one.
ZoneStructure* walkInHospital(const UnitBase* unit, const StructureBase* target, const Coord& tile, int tiles);
/// Puts the soldier on a trip to \a zone (keeping a trip it already has there). True on a trip.
bool walkIn(UnitBase* unit, ZoneStructure* zone);

/// In a city game with Hospital Care on, infantry are healed at Hospitals only: no repair order,
/// bot or Carryall pickup sends a soldier to a Repair Yard (Stefan, 2026-11-27: "the repair request
/// for infantry take them to repair factory"). A Repair Yard never repaired infantry: they stood
/// beside it. With the rule off, or outside a city game, the old order stands.
bool replacesRepairYard(const UnitBase* unit);

/// What the unit panel's Repair button can do for this unit.
enum class RepairButton : uint8_t {
    RepairYard,     ///< The ordinary repair order (vehicles; infantry without the rule).
    Hospital,       ///< A soldier with an own Hospital to go to.
    NeedsHospital,  ///< A soldier whose house has no Hospital: the button is disabled.
    CannotHeal,     ///< A Saboteur: no Hospital heals it, and no Repair Yard either.
};
RepairButton repairButtonFor(const UnitBase* unit);

/// The automatic rule, checked by update() every kHospitalRecheckCycles for every soldier while
/// its house has a Hospital (InfantryBase::checkPos does not run GroundUnit's): a human house's
/// soldier below half health, if the house has Carryalls, as for vehicles and Repair Yards.
/// With Wounded Infantry Seek Hospital on, that rule's place is taken by the seek rule below.
void considerAutomatic(GroundUnit* unit);

/// The match rule Wounded Infantry Seek Hospital (Game Rules, default on in Dune City) in a running
/// city game with Hospital Care on. Every kHospitalRecheckCycles, every house's soldier below
/// kHospitalSeekHealthPercent that is not garrisoned or carried, holds no explicit order (forced
/// move or attack, Hold, Capture, queued orders, a Carryall request) and has been out of contact for
/// kHospitalQuietCycles goes to its own nearest Hospital with a free bed: flown by a Carryall 6+
/// tiles away, else walking. Healed, it stays beside the Hospital. No Hospital with a free bed: it
/// stays where it is (nothing is ordered). A QuantBot house with HospitalInfantry keeps its own 60%.
bool seeksHospital();

/// An armed enemy (a unit or structure that can attack) has \a unit within its weapon reach, or
/// is within the soldier's own: the soldier is in contact.
bool inContact(const UnitBase* unit);

/// One game cycle: validate every trip, admit arrivals, heal and discharge. Called by Game after
/// the city simulation phase.
void update();

/// The census's designation pass: true when this zone must stay a Hospital.
bool keepsHospital(const ZoneStructure* zone);

/// After loading: put the saved census overlays back on their zones.
void applyLoadedOverlays();

} // namespace HospitalCare

} // namespace DuneCity

#endif // DUNECITY_HOSPITALCARE_H
