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

#ifndef ZONESTRUCTURE_H
#define ZONESTRUCTURE_H

#include <structures/StructureBase.h>
#include <dunecity/CityConstants.h>
#include <dunecity/ZoneGarrisonPolicy.h>
#include <FileClasses/GFXManager.h>

#include <array>
#include <vector>

// Forward declarations
class House;
class Game;
class UnitBase;

/// A base class for city zone structures (Residential, Commercial, Industrial)
class ZoneStructure : public StructureBase {
public:
    explicit ZoneStructure(House* newOwner, DuneCity::ZoneType zoneType);
    explicit ZoneStructure(InputStream& stream);
    virtual ~ZoneStructure() override;

    void save(OutputStream& stream) const override;

    void blitToScreen() override;
    /// Draw the same live zone/civic sprite used on the map into a UI rectangle.
    void drawPreview(const SDL_Rect& bounds) const;

    void setLocation(int xPos, int yPos) override;

    /// Enables placement on sand tiles
    bool canBePlacedAt(int x, int y, bool torch = false) const;

    DuneCity::ZoneType getZoneType() const { return zoneType_; }

    /// Civic overlay: Hospital or Church auto-placed by the game on residential zones.
    enum class CivicOverlay : uint8_t { None = 0, Hospital, Church };
    CivicOverlay getCivicOverlay() const { return civicOverlay_; }
    void setCivicOverlay(CivicOverlay overlay) { civicOverlay_ = overlay; }

    int getResidentialPopulation() const;
    void setResidentialPopulation(int population);
    /// Pre-developed lot from a map's optional zone level (INIMap/ZoneStartLevel.h):
    /// density @a level 0..3; a residential lot gets the matching apartment population.
    void setStartingLevel(int level);

    ObjectInterface* getInterfaceContainer() override;

    void destroy() override;
    void demolish() override; ///< Clear the selected lot without combat explosions or refund.
    void clearZoneState(); ///< Shared tile/power cleanup before removal.

    /// Recompute zone power from current tile density and apply the delta to
    /// the owner's House::powerRequirement. Idempotent; safe to call from
    /// setLocation, density-change hooks, and load.
    void refreshZonePowerDraw();
    int getZonePowerDraw() const { return registeredZonePower_; }
    /// City growth, animation and status share the same house-grid power test.
    bool hasCityPower() const;

    /// Update curAnimFrame from current tile density (column in the atlas)
    /// and the sampled land-value tier (row). Called every tick so the
    /// sprite tracks growth and changes in neighbourhood quality.
    void updateStructureSpecificStuff() override;

    // --- Zone Garrisons (docs/zone-garrisons.md; ZoneStructureGarrison.cpp) ---
    /// The match rule is on for this game.
    static bool garrisonsEnabled();
    /// The Garrison command applies to UNIT: the rule is on in a city game and UNIT can capture.
    static bool garrisonOrderAvailable(const ObjectBase* unit);
    bool isGarrisoned() const { return !garrison_.empty(); }
    int getGarrisonSize() const { return static_cast<int>(garrison_.size()); }
    /// Capacity follows the actual tile density, not the rendered L0 house stage.
    int getGarrisonCapacity() const;
    /// Occupants in entry order; sheltered from damage while inside.
    const std::vector<Uint32>& getGarrison() const { return garrison_; }
    struct GarrisonHealthRemainders {
        uint64_t healing = 0; ///< Remainder of the per-cycle healing division.
    };
    const std::array<GarrisonHealthRemainders, DuneCity::ZoneGarrison::kMaxCapacity>&
    getGarrisonHealthRemainders() const { return garrisonHealthRemainders_; }
    /// The house whose soldiers are inside, or nullptr when empty.
    const House* getGarrisonHouse() const;
    /// May UNIT walk in now (own zone with room, or an enemy zone nobody holds)?
    bool mayEnterGarrison(const UnitBase* unit) const;
    /// UnitBase::doGarrisonRelocation: UNIT's relocation target is now this zone.
    void noteIncomingRelocation(const UnitBase* unit) const;
    /// Empty enemy houses can change owner without accepting a garrison.
    bool mayCaptureWithoutGarrison(const UnitBase* unit) const;
    /// Capture from beside a capacity-zero lot; the capturer stays visible outside.
    bool captureWithoutGarrison(UnitBase* unit);
    /// A foreign garrison blocks Capture; the owner may still reinforce its friendly allied crew.
    bool heldAgainst(const UnitBase* unit) const;
    /// Puts UNIT inside; an enemy zone becomes UNIT's house's. False when refused.
    bool enterGarrison(UnitBase* unit);
    /// Deploys occupants beside the zone; KEEP prefers live Soldiers, then original entry order.
    /// DESTROYING ignores KEEP and applies collapse damage after putting every occupant on the map.
    /// Blocked occupants otherwise stay inside; keeping one preserves a captured zone's ownership.
    int evacuateGarrison(bool destroying = false, int keep = 0);
    /// Hands the zone, its tiles, power draw and counts to NEWOWNER; city state stays. CAPTURE
    /// false is a captured zone going back to its original owner (no capture achievement).
    void transferOwnership(House* newOwner, bool capture = true);
    /// The house that owned this zone before its present garrison took it, or -1 when it is the
    /// holder's own: once that garrison is gone, by order, at low health or killed, it goes back.
    int getGarrisonOriginalOwner() const { return garrisonOriginalOwner_; }
    /// A below-threshold relocation has already been attempted since the last recovery.
    bool hasAttemptedGarrisonRelocation() const { return garrisonRelocationAttempted_; }
    /// Below this HP percentage, attempt one relocation; new entry is refused.
    static int evacuateHealthPercent();
    /// Too damaged to hold: below evacuateHealthPercent() of its hit points.
    bool tooDamagedToHold() const;

private:
    void drawZoneImage();
    void updateGarrison();
    void dropDeadOccupants();
    /// A captured zone whose garrison is gone returns to its original owner, if that house lives.
    void returnCapturedZone();
    bool hasGarrisonSpaceFor(const UnitBase* unit) const;
    bool mayReceiveGarrisonRelocation(const UnitBase* unit) const;
    void relocateGarrison(bool capacityChanged = false);
    const ObjectBase* findGarrisonTarget(int range) const;
    void drawGarrisonSandbags() const;

    std::vector<Uint32> garrison_;          ///< saved from SAVEGAMEVERSION_ZONE_GARRISON
    std::array<GarrisonHealthRemainders, DuneCity::ZoneGarrison::kMaxCapacity> garrisonHealthRemainders_{};
    Uint32 garrisonTargetID_ = NONE_ID;     ///< saved
    Sint32 garrisonSearchTimer_ = 0;        ///< saved
    Sint32 garrisonOriginalOwner_ = -1;     ///< saved from SAVEGAMEVERSION_ZONE_GARRISON_RETURN
    bool garrisonRelocationAttempted_ = false; ///< saved from SAVEGAMEVERSION_ZONE_GARRISON_SHELTER
    /// Shots the present garrison fired, and at aircraft: reported in the exit line of the match log
    /// only (not saved, no effect on play).
    int garrisonShots_ = 0;
    int garrisonAirShots_ = 0;
    /// The units whose garrison relocation target is this zone, so hasGarrisonSpaceFor() need not
    /// walk every unit. Derived and unsaved: read from unitList on first use, then kept by
    /// noteIncomingRelocation(); a unit that is gone or relocates elsewhere is dropped when read.
    mutable std::vector<Uint32> incomingRelocations_;
    mutable bool incomingRelocationsIndexed_ = false;

    DuneCity::ZoneType zoneType_;  // The type of zone this structure represents
    uint8_t residentialPopulation_ = 0;
    int registeredZonePower_ = 0;  // Power last reported into the House pool.
    CivicOverlay civicOverlay_ = CivicOverlay::None;
    int skinDensity_ = 0;
    int skinValueTier_ = 0;
};

/// A residential zone structure
class ResidentialZone : public ZoneStructure {
public:
    explicit ResidentialZone(House* newOwner);
    explicit ResidentialZone(InputStream& stream);
    virtual ~ResidentialZone() override = default;
private:
    void init();
};

/// A commercial zone structure
class CommercialZone : public ZoneStructure {
public:
    explicit CommercialZone(House* newOwner);
    explicit CommercialZone(InputStream& stream);
    virtual ~CommercialZone() override = default;
private:
    void init();
};

/// An industrial zone structure
class IndustrialZone : public ZoneStructure {
public:
    explicit IndustrialZone(House* newOwner);
    explicit IndustrialZone(InputStream& stream);
    virtual ~IndustrialZone() override = default;
private:
    void init();
};

#endif // ZONESTRUCTURE_H
