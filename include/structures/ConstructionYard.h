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

#ifndef CONSTRUCTIONYARD_H
#define CONSTRUCTIONYARD_H

#include <structures/BuilderBase.h>
#include <structures/PlacementReservationPolicy.h>

#include <vector>

class ConstructionYard final : public BuilderBase
{
public:
    explicit ConstructionYard(House* newOwner);
    explicit ConstructionYard(InputStream& stream);
    void init();
    virtual ~ConstructionYard();

    /**
        Places the just produced structure at x,y.
        \param  x           the x coordinate (in tile coordinates)
        \param  y           the y coordinate (in tile coordinates)
        \param  byPlayer    a player's CMD_PLACE_STRUCTURE: may also place a finished reserved
                            order whose plot is blocked by units somewhere else
        \return true if placement was successful, false otherwise
    */
    bool doPlaceStructure(int x, int y, bool byPlayer = false);
    void updateStructureSpecificStuff() override;

    bool update() override;

    /// The finished reserved front order is waiting for its plot to become usable.
    bool isReservedPlacementBlocked() const;

    /// The finished reserved front building waits for concrete planned under it in another yard.
    bool isAwaitingFoundation() const;

    /// The plan that brings a plot into build range: its yard and its reservation there.
    struct RangeSource {
        Uint32 yard = 0;
        Uint32 reservationID = 0;
    };

    /// The finished reserved front order waits for another planned plot to bring its own into build range.
    bool isAwaitingRange(RangeSource* source = nullptr) const;

    /// A player may place the finished front order by hand: ready to place, or a blocked reservation.
    bool mayPlaceByHand() const override { return isWaitingToPlace() || isReservedPlacementBlocked(); }

    /// Structures that go through the pre-placement flow (everything but instant Roads).
    static bool isReservableItem(Uint32 itemID);

    /// The item is in this yard's list and may be ordered now (one-palace rule included).
    bool mayReserveItem(Uint32 itemID) const;

    /// The plot passes the terrain rules a plan is checked with, units and build range ignored.
    static bool plotTilesUsable(Uint32 itemID, int x, int y);

    /**
        Whether itemID may be reserved at x,y: the normal placement rules with units ignored,
        where earlier reservations of the same house count toward build range but may not be
        overlapped. The command applies exactly this check.
        \param  pending extra plots the local UI has ordered but not yet seen executed
    */
    PlacementReservation::Verdict checkReservationPlot(Uint32 itemID, int x, int y,
        const std::vector<PlacementReservation::Footprint>& pending = {}) const;

    /**
        Queues itemID and reserves its plot in one step (CMD_BUILDER_RESERVE_PLACEMENT).
        \param  concreteFirst   the house's "Concrete first" switch: when concrete is required,
                                the slabs the plot still lacks are planned in this yard first,
                                so the building is placed on a full foundation
        \return true if the order was queued
    */
    bool doReservePlacement(Uint32 itemID, int x, int y, bool concreteFirst = false);

    /**
        Cancels the order holding reservationID with the normal refund
        (CMD_BUILDER_CANCEL_RESERVATION). A planned building takes the concrete Concrete first
        planned for it along, in whichever yard of the house it is queued.
        \return true if such an order existed
    */
    bool doCancelReservation(Uint32 reservationID);

    /// The sidebar's cancel of the latest itemID orders (CMD_BUILDER_CANCELITEM). A planned
    /// building it removes takes the concrete Concrete first planned for it along, as above.
    void doCancelItem(Uint32 itemID, bool multipleMode = false) override;

    void handleReservePlacementClick(Uint32 itemID, int x, int y);
    void handleCancelReservationClick(Uint32 reservationID);

    /// Every plot the house has reserved in any of its yards, in structure-list order.
    static std::vector<PlacementReservation::Footprint> reservedFootprints(const House* house);

    /// The plot itemID would take at x,y; slabs are marked as foundation a building may stand on.
    static PlacementReservation::Footprint plannedPlot(Uint32 itemID, int x, int y);

    /// A planned plot of one of the house's yards, as the player sees it.
    struct HouseGhost {
        const ConstructionYard* yard;
        PlacementReservation::Ghost ghost;
    };

    /**
        Every planned plot of the house's yards. With the Shared Yard Queue rule the ghosts are
        numbered 1..n through the one shared queue (PlacementReservation::sharedBefore);
        without it each yard numbers its own queue.
    */
    static std::vector<HouseGhost> houseGhosts(const House* house);

    /**
        Ask this house's units standing on the plot to move off it (deterministic). The
        pre-placement queue and the AI's planned sites (Player::doMoveOwnUnitsOffPlot) both
        keep their plots clear with it.
        \param  idleOnly    only units that are standing still and not holding position; units
                            walking through or holding are left alone
    */
    void moveOwnUnitsOffPlot(Uint32 itemID, int x, int y, bool idleOnly);

private:
    /// The same placement the CMD_PLACE_STRUCTURE path performs.
    bool placeFinishedStructure(int x, int y);

    /// Queues one order with its plot after the house's latest planned one.
    bool reserveOne(Uint32 itemID, int x, int y);

    /// Cancels the slabs Concrete first planned for building, in whichever yard of the house holds them.
    void cancelFoundation(const ProductionQueueItem& building);

    /**
        A building planned on planned concrete waits until every slab under it that another
        yard of the house still has queued ahead of it (lower planOrder) is laid. Slabs ahead of
        it in its own yard are laid already; one behind it is never waited for, so a yard cannot
        wait on itself, and the planOrder rule keeps waits between yards from forming a cycle.
    */
    bool foundationPending(const ProductionQueueItem& order) const;

    /// Places, retries, or cancels a finished reservation (legacy fallback when disabled).
    void updateReservedPlacement();

    /// Once a second, own idle units are moved off every planned plot of this yard.
    void keepPlannedPlotsClear();

    /// A human-only house's finished building that has waited StuckBuild::kHumanTimeoutCycles to be
    /// placed, by hand or on its planned plot, is cancelled and refunded as the AI's AiCancelStuckBuild
    /// cancels its own (Stefan, 2026-11-29: "after a while yes"; always on). Counts the wait in
    /// stuckPlacementWaitCycles.
    void updateStuckPlacement();

    /// Shared Yard Queue: an idle yard takes the next waiting planned order of another yard.
    void takeSharedQueueWork();

    void moveUnitsOffPlot(Uint32 itemID, int x, int y, bool idleOnly, bool includeAllies);
    bool hostileUnitsOnPlot(Uint32 itemID, int x, int y) const;
    /// Can another planned plot of the house still be built and bring this front plot into build
    /// range? One in another yard, or behind this yard's front when another yard can take it (Shared
    /// Yard Queue), and only if it is in the house's own range or gets there over others that are.
    bool plannedRangeCanArrive(const ProductionQueueItem& order, RangeSource* source = nullptr) const;

    /// Legacy control: does a unit of another house stand on the plot?
    bool foreignUnitsOnPlot(Uint32 itemID, int x, int y) const;
};


#endif // CONSTRUCTIONYARD_H
