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

#ifndef REBELHARVESTER_H
#define REBELHARVESTER_H

#include <units/Harvester.h>

/// RebelHarvester (Tornie mod) — dedicated Harvester for House Rebels.
///
/// Inherits all harvesting/refinery behaviour from Harvester; the only difference
/// is the graphic (ObjPic_RebelHarvester, dedicated sprite). Stats and behaviour
/// come from ObjectData.ini under [Rebel Harvester].
///
/// Availability is gated via ObjectData.ini Builder per-house (typically
/// Builder(R) = Refinery, Builder(*) = Invalid). This is enforced at the
/// construction-list level, not at object creation — so this class doesn't
/// need extra guards.
class RebelHarvester final : public TrackedUnit
{
public:
    explicit RebelHarvester(House* newOwner);
    explicit RebelHarvester(InputStream& stream);
    void init();
    virtual ~RebelHarvester();

    void save(OutputStream& stream) const override;
    void saveObserverRuntime(OutputStream& stream) const override;
    void loadObserverRuntime(InputStream& stream) override;

    void blitToScreen() override;

    void checkPos() override;
    void deploy(const Coord& newLocation) override;
    void destroy() override;
    void drawSelectionBox() override;
    void handleDamage(int damage, Uint32 damagerID, House* damagerOwner,
                      const DeviationReward::Provenance& provenance = DeviationReward::Provenance()) override;

    void handleReturnClick();

    /**
        Order this harvester to return to a refinery.
    */
    void doReturn();

    void move() override;
    void setAmountOfSpice(FixPoint newSpice);
    void setReturned();

    void setDestination(int newX, int newY) override;
    inline void setDestination(const Coord& location) { setDestination(location.x, location.y); }

    void setTarget(const ObjectBase* newTarget) override;

    bool canAttack(const ObjectBase* object) const override;
    void playAttackSound() override;
    void refreshGraphics() override;

    FixPoint extractSpice(FixPoint extractionSpeed);

    inline FixPoint getAmountOfSpice() const { return spice; }
    inline bool isReturning() const { return returningToRefinery; }
    bool isHarvesting() const;

private:

    void setSpeeds() override;

    zoomable_texture turretGraphic{};   ///< Reserved for the Harvestank cannon overlay
    int              gunGraphicID;      ///< Reserved cannon sprite id

    // harvester state
    bool     harvestingMode;         ///< currently harvesting
    bool     returningToRefinery;    ///< currently on the way back to a refinery
    FixPoint spice;                  ///< loaded spice
    Uint32   spiceCheckCounter;      ///< Check for available spice on map to harvest
    Uint8    pathFailCounter;        ///< Track failed path attempts to same destination (harvest mode)
    Uint8    returnPathFailCounter;  ///< Track failed path attempts to refinery (return mode)
};

#endif // REBELHARVESTER_H
