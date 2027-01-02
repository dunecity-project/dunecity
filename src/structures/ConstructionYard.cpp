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

#include <structures/ConstructionYard.h>
#include <structures/PlacementResult.h>
#include <structures/StuckBuildPolicy.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <House.h>
#include <Game.h>
#include <Map.h>
#include <SoundPlayer.h>
#include <sand.h>
#include <dunecity/CityConstants.h>
#include <misc/format.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <players/QuantBotBuildPolicy.h>
#include <players/QuantBotFoundationPolicy.h>
#include <units/InfantryBase.h>

#include <algorithm>

namespace {

/// A house only people play. An AI that shares the house (a co-op partner) places its finished
/// buildings itself, under its own AiCancelStuckBuild rule.
bool humanOnlyHouse(const House* house) {
    const auto& players = house->getPlayerList();
    return !house->isAI() && !players.empty() && std::all_of(players.begin(), players.end(),
        [](const auto& player) { return dynamic_cast<const HumanPlayer*>(player.get()) != nullptr; });
}

bool footprintInsideMap(int x, int y, const Coord& size) {
    // Written without x + size so a hostile coordinate near INT_MAX cannot overflow.
    return size.x > 0 && size.y > 0 && x >= 0 && y >= 0
        && x <= currentGameMap->getSizeX() - size.x
        && y <= currentGameMap->getSizeY() - size.y;
}

/// One tile a slab may go on, units ignored.
bool slabTileOk(const Tile* tile) {
    return currentGameMap->isBuildableRock(tile->getLocation().x, tile->getLocation().y)
        && !tile->isMountain() && !tile->hasAStructure() && !tile->hasCityZone();
}

/**
    The normal placement terrain rules for itemID at x,y with units ignored and without the
    build-range rule: Map::okayToPlaceStructure (city rules included), no structure, no
    mountain, and no spice under a city-only structure (House::placeStructure refuses it).
    Slabs keep the sidebar placement rules: Slab4 needs one usable and one unpaved tile.
*/
bool plotTilesOk(Uint32 itemID, int x, int y) {
    const Coord size = getStructureSize(itemID);
    if(!footprintInsideMap(x, y, size)) {
        return false;
    }

    if(itemID == Structure_Slab1) {
        const Tile* tile = currentGameMap->getTile(x, y);
        return slabTileOk(tile) && !tile->isConcrete();
    }
    if(itemID == Structure_Slab4) {
        bool usable = false;
        bool unpaved = false;
        for(int dy = 0; dy < 2; ++dy) {
            for(int dx = 0; dx < 2; ++dx) {
                const Tile* tile = currentGameMap->getTile(x + dx, y + dy);
                usable |= slabTileOk(tile);
                unpaved |= !tile->isConcrete();
            }
        }
        return usable && unpaved;
    }

    if(!currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, nullptr, true, itemID)) {
        return false;
    }
    const bool cityOnly = DuneCity::isCityOnlyStructure(itemID);
    for(int dy = 0; dy < size.y; ++dy) {
        for(int dx = 0; dx < size.x; ++dx) {
            const Tile* tile = currentGameMap->getTile(x + dx, y + dy);
            if(tile->isMountain() || tile->hasAStructure()) {
                return false;
            }
            if(cityOnly && (tile->isSpice() || tile->isSpiceBloom() || tile->isSpecialBloom())) {
                return false;
            }
        }
    }
    return true;
}

/// Some tile of the plot is within build range of the house's real map tiles.
bool plotInOwnRange(const House* house, Uint32 itemID, int x, int y) {
    const Coord size = getStructureSize(itemID);
    for(int dy = 0; dy < size.y; ++dy) {
        for(int dx = 0; dx < size.x; ++dx) {
            if(currentGameMap->isWithinBuildRange(x + dx, y + dy, house)) {
                return true;
            }
        }
    }
    return false;
}

/**
    The real-map check a finished reserved building is placed with: exactly the sidebar
    placement rules for slabs, Map::okayToPlaceStructure for everything else (plus the
    city-only spice rule House::placeStructure applies).
*/
bool plotPlaceableNow(const House* house, Uint32 itemID, int x, int y) {
    const Coord size = getStructureSize(itemID);
    if(!footprintInsideMap(x, y, size)) {
        return false;
    }
    if(itemID == Structure_Slab1) {
        return currentGameMap->isWithinBuildRange(x, y, house)
            && currentGameMap->okayToPlaceStructure(x, y, 1, 1, false, house, true)
            && !currentGameMap->getTile(x, y)->isConcrete();
    }
    if(itemID == Structure_Slab4) {
        bool usable = false;
        bool unpaved = false;
        for(int dy = 0; dy < 2; ++dy) {
            for(int dx = 0; dx < 2; ++dx) {
                usable |= currentGameMap->okayToPlaceStructure(x + dx, y + dy, 1, 1, false, house, true);
                unpaved |= !currentGameMap->getTile(x + dx, y + dy)->isConcrete();
            }
        }
        return usable && unpaved && plotInOwnRange(house, itemID, x, y);
    }
    return currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, house, false, itemID)
        && plotTilesOk(itemID, x, y);
}

bool slabItem(Uint32 itemID) {
    return itemID == Structure_Slab1 || itemID == Structure_Slab4;
}

/**
    Concrete first: the slabs that prepare the bare tiles of itemID's plot at x,y, in the order the
    yard lays them. Empty when concrete is not required, or when the item keeps its full health on
    bare ground anyway (StructureBase::assignToMap spares Walls, Construction Yards and Parks; tile
    states are never founded). A tile no slab can prepare (out of reach, or ground a slab may not
    cover) stays bare and costs its share of health. Ground under a planned plot of the house is
    never paved: a planned slab prepares it already, and a planned building is no ground for one.
*/
std::vector<QuantBotFoundationPolicy::SlabOrder> foundationOrders(const ConstructionYard& yard, Uint32 itemID, int x, int y) {
    std::vector<QuantBotFoundationPolicy::SlabOrder> orders;
    if(!currentGame->getGameInitSettings().getGameOptions().concreteRequired
       || !QuantBotBuildPolicy::foundationRequiredForItem(itemID) || itemID == Structure_ConstructionYard) {
        return orders;
    }
    const House* house = yard.getOwner();
    const bool single = yard.mayReserveItem(Structure_Slab1);
    const std::vector<PlacementReservation::Footprint> reserved = ConstructionYard::reservedFootprints(house);
    const auto query = [&](int tileX, int tileY) {
        QuantBotFoundationPolicy::TileState state;
        if(!currentGameMap->tileExists(tileX, tileY)) {
            return state;
        }
        const Tile* tile = currentGameMap->getTile(tileX, tileY);
        const PlacementReservation::Footprint here{tileX, tileY, 1, 1};
        bool planned = false;
        bool plannedSlab = false;
        bool reachable = currentGameMap->isWithinBuildRange(tileX, tileY, house);
        for(const PlacementReservation::Footprint& plot : reserved) {
            if(PlacementReservation::overlaps(here, plot)) {
                planned = true;
                plannedSlab |= plot.foundation;
            }
            // Chain planning: a planned plot lends build range like an owned one.
            reachable |= PlacementReservation::withinRange(here, plot, BUILDRANGE);
        }
        state.exists = true;
        state.prepared = tile->hasPreparedFoundation() || plannedSlab;
        state.road = tile->isRoad();
        state.paveable = slabTileOk(tile) && !planned;
        state.inBuildRange = reachable;
        return state;
    };
    const Coord size = getStructureSize(itemID);
    const QuantBotFoundationPolicy::Plan plan = QuantBotFoundationPolicy::planFoundation(x, y, size.x, size.y,
        yard.mayReserveItem(Structure_Slab4), single, query);

    // Where no free 2x2 fits, the planner lets a 2x2 slab re-pave ground an earlier slab of the
    // plan covers. Planned slabs may not overlap, so that one becomes single slabs on the tiles
    // of the plot only it prepares.
    std::vector<PlacementReservation::Footprint> laid;
    const auto clear = [&](const PlacementReservation::Footprint& slab) {
        return std::none_of(laid.begin(), laid.end(),
            [&](const PlacementReservation::Footprint& other) { return PlacementReservation::overlaps(slab, other); });
    };
    for(const QuantBotFoundationPolicy::SlabOrder& order : plan.orders) {
        const PlacementReservation::Footprint slab = ConstructionYard::plannedPlot(order.item, order.x, order.y);
        if(clear(slab)) {
            orders.push_back(order);
            laid.push_back(slab);
            continue;
        }
        for(int tileY = slab.y; single && tileY < slab.y + slab.h; ++tileY) {
            for(int tileX = slab.x; tileX < slab.x + slab.w; ++tileX) {
                const PlacementReservation::Footprint tile = ConstructionYard::plannedPlot(Structure_Slab1, tileX, tileY);
                if(tileX < x || tileX >= x + size.x || tileY < y || tileY >= y + size.y
                   || query(tileX, tileY).prepared || !clear(tile)) {
                    continue;
                }
                orders.push_back({Structure_Slab1, tileX, tileY});
                laid.push_back(tile);
            }
        }
    }
    return orders;
}

} // namespace

ConstructionYard::ConstructionYard(House* newOwner) : BuilderBase(newOwner) {
    ConstructionYard::init();

    setHealth(getMaxHealth());
}

ConstructionYard::ConstructionYard(InputStream& stream) : BuilderBase(stream) {
    ConstructionYard::init();
}

void ConstructionYard::init() {
    itemID = Structure_ConstructionYard;
    owner->incrementStructures(itemID);

    structureSize.x = 2;
    structureSize.y = 2;

    graphicID = ObjPic_ConstructionYard;
    graphic = pGFXManager->getObjPic(graphicID,getOwner()->getHouseID());
    numImagesX = 4;
    numImagesY = 1;

    firstAnimFrame = 2;
    lastAnimFrame = 3;
}

ConstructionYard::~ConstructionYard() = default;

bool ConstructionYard::doPlaceStructure(int x, int y, bool byPlayer) {
    if(isWaitingToPlace() || (byPlayer && isReservedPlacementBlocked())) {
        return placeFinishedStructure(x, y);
    } else {
        return false;
    }
}

bool ConstructionYard::placeFinishedStructure(int x, int y) {
    return PlacementResult::apply([&] { return getProductionQueueSize(); }, [&] {
        return getOwner()->placeStructure(getObjectID(), getCurrentProducedItem(), x, y) != nullptr;
    });
}

bool ConstructionYard::update() {
    if(BuilderBase::update() == false) {
        return false;
    }
    takeSharedQueueWork();
    keepPlannedPlotsClear();
    updateReservedPlacement();
    updateStuckPlacement();
    return true;
}

void ConstructionYard::updateStuckPlacement() {
    // A finished building not yet placed: by hand, or on its planned plot (a reservation the
    // simulation has not managed to place yet). Anything else ends the wait, and so does concrete
    // still to be laid under the plot: the building waits for it, it is not stuck.
    if(!(isWaitingToPlace() || isAwaitingReservedPlacement()) || isAwaitingFoundation() || !humanOnlyHouse(owner)) {
        stuckPlacementWaitCycles = 0;
        return;
    }
    if(++stuckPlacementWaitCycles < StuckBuild::kHumanTimeoutCycles) {
        return;
    }
    const Uint32 item = currentProducedItem;
    const Uint32 waited = stuckPlacementWaitCycles * GAMESPEED_DEFAULT / 1000;
    const int refund = productionProgress.lround(), creditsBefore = owner->getCredits();
    // The refund of the player's own cancel, which the AI's AiCancelStuckBuild uses too
    // (BuilderBase::doCancelItem): the finished order's progress goes back to the pools that paid
    // for it. The order removed is the finished front one itself, never a later order of the same
    // building; the yard goes on with its queue.
    refundProductionProgress();
    removeBuiltItemFromProductionQueue();
    SDL_Log("HUMAN_STUCK_BUILD: event=cancelled house=%d builder=%u item=%u wait_s=%u refund=%d credits_before=%d "
        "credits_after=%d next_item=%d cycle=%u", owner->getHouseID(), getObjectID(), item, waited, refund,
        creditsBefore, owner->getCredits(), int(currentProducedItem), currentGame->getGameCycleCount());
    if(owner == pLocalHouse) {
        currentGame->addToNewsTicker(fmt::sprintf(_("%s cancelled: stuck waiting to be placed"), resolveItemName(item)));
    }
}

bool ConstructionYard::isReservedPlacementBlocked() const {
    return isAwaitingReservedPlacement() && reservedPlacementWaitCycles > 0;
}

bool ConstructionYard::isAwaitingFoundation() const {
    return isAwaitingReservedPlacement() && foundationPending(currentProductionQueue.front());
}

bool ConstructionYard::foundationPending(const ProductionQueueItem& order) const {
    if(order.reservationID == 0 || order.planOrder == 0 || slabItem(order.itemID)) {
        return false;
    }
    // A slab that gave up on its plot (no retry) is placed by hand, if at all: nothing to wait for.
    const bool retry = currentGame->getGameInitSettings().getGameOptions().retryPlannedPlacement;
    const PlacementReservation::Footprint plot = plannedPlot(order.itemID, order.plotX, order.plotY);
    for(const StructureBase* structure : structureList) {
        if(structure == this || structure->getOwner() != owner || structure->getItemID() != Structure_ConstructionYard) {
            continue;
        }
        for(const ProductionQueueItem& entry : static_cast<const ConstructionYard*>(structure)->getProductionQueue()) {
            if(entry.reservationID != 0 && entry.planOrder != 0 && entry.planOrder < order.planOrder
               && slabItem(entry.itemID) && (retry || !entry.reservationFailed)
               && PlacementReservation::overlaps(plot, plannedPlot(entry.itemID, entry.plotX, entry.plotY))) {
                return true;
            }
        }
    }
    return false;
}

bool ConstructionYard::isReservableItem(Uint32 itemID) {
    // Every structure is planned, roads included: the planning cursor stays on the road, so a
    // run of road is planned tile by tile and the yard lays each one on its plot.
    return isStructure(itemID);
}

bool ConstructionYard::mayReserveItem(Uint32 itemID) const {
    if(!isReservableItem(itemID)) {
        return false;
    }
    const BuildItem* buildItem = getBuildItem(itemID);
    if(buildItem == nullptr) {
        return false;
    }
    // The same one-palace rule doProduceItem applies to an ordinary order.
    return !(currentGame->getGameInitSettings().getGameOptions().onlyOnePalace
             && itemID == Structure_Palace
             && (buildItem->num > 0 || owner->getNumItems(Structure_Palace) > 0));
}

bool ConstructionYard::plotTilesUsable(Uint32 itemID, int x, int y) {
    return plotTilesOk(itemID, x, y);
}

std::vector<PlacementReservation::Footprint> ConstructionYard::reservedFootprints(const House* house) {
    std::vector<PlacementReservation::Footprint> footprints;
    for(const StructureBase* structure : structureList) {
        if(structure->getOwner() != house || structure->getItemID() != Structure_ConstructionYard) {
            continue;
        }
        for(const ProductionQueueItem& entry : static_cast<const ConstructionYard*>(structure)->getProductionQueue()) {
            if(entry.reservationID != 0) {
                footprints.push_back(plannedPlot(entry.itemID, entry.plotX, entry.plotY));
            }
        }
    }
    return footprints;
}

PlacementReservation::Footprint ConstructionYard::plannedPlot(Uint32 itemID, int x, int y) {
    const Coord size = ::getStructureSize(itemID);
    return {x, y, size.x, size.y, slabItem(itemID)};
}

std::vector<ConstructionYard::HouseGhost> ConstructionYard::houseGhosts(const House* house) {
    std::vector<HouseGhost> ghosts;
    std::vector<PlacementReservation::SharedSlot> slots;
    std::size_t yardOrder = 0;
    for(const StructureBase* structure : structureList) {
        if(structure->getOwner() != house || structure->getItemID() != Structure_ConstructionYard) {
            continue;
        }
        const auto* yard = static_cast<const ConstructionYard*>(structure);
        std::vector<Uint32> planOrders;
        for(const ProductionQueueItem& entry : yard->getProductionQueue()) {
            if(entry.reservationID != 0) planOrders.push_back(entry.planOrder);
        }
        std::size_t reserved = 0;
        for(const PlacementReservation::Ghost& ghost : PlacementReservation::ghostsInQueueOrder(yard->getProductionQueue())) {
            ghosts.push_back({yard, ghost});
            slots.push_back({planOrders[reserved++], static_cast<std::size_t>(ghost.number - 1), yardOrder});
        }
        ++yardOrder;
    }
    if(currentGame == nullptr || !currentGame->getGameInitSettings().getGameOptions().sharedYardQueue) {
        return ghosts;
    }
    // One queue: number the plots by their shared order.
    std::vector<std::size_t> order(ghosts.size());
    for(std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return PlacementReservation::sharedBefore(slots[a], slots[b]);
    });
    std::vector<HouseGhost> shared;
    shared.reserve(ghosts.size());
    for(std::size_t rank = 0; rank < order.size(); ++rank) {
        shared.push_back(ghosts[order[rank]]);
        shared.back().ghost.number = static_cast<int>(rank) + 1;
    }
    return shared;
}

PlacementReservation::Verdict ConstructionYard::checkReservationPlot(Uint32 itemID, int x, int y,
        const std::vector<PlacementReservation::Footprint>& pending) const {
    std::vector<PlacementReservation::Footprint> reserved = reservedFootprints(owner);
    reserved.insert(reserved.end(), pending.begin(), pending.end());
    return PlacementReservation::validate(plannedPlot(itemID, x, y), plotTilesOk(itemID, x, y),
        [this](int tileX, int tileY) { return currentGameMap->isWithinBuildRange(tileX, tileY, owner); },
        reserved, BUILDRANGE);
}

bool ConstructionYard::doReservePlacement(Uint32 itemID, int x, int y, bool concreteFirst) {
    if(!mayReserveItem(itemID)
       || checkReservationPlot(itemID, x, y) != PlacementReservation::Verdict::Valid) {
        return false;
    }

    // Concrete first: the slabs go into this yard's queue right before the building, so they
    // are laid before it is finished. A slab that cannot be planned only costs health.
    std::vector<Uint32> foundation;
    if(concreteFirst) {
        for(const QuantBotFoundationPolicy::SlabOrder& slab : foundationOrders(*this, itemID, x, y)) {
            if(reserveOne(slab.item, slab.x, slab.y)) {
                foundation.push_back(currentProductionQueue.back().reservationID);
            }
        }
    }
    if(!reserveOne(itemID, x, y)) {
        for(Uint32 reservationID : foundation) {
            doCancelReservation(reservationID);
        }
        return false;
    }
    const Uint32 building = currentProductionQueue.back().planOrder;
    for(ProductionQueueItem& entry : currentProductionQueue) {
        if(std::find(foundation.begin(), foundation.end(), entry.reservationID) != foundation.end()) {
            entry.foundationFor = building;
        }
    }
    return true;
}

bool ConstructionYard::reserveOne(Uint32 itemID, int x, int y) {
    if(!mayReserveItem(itemID)
       || checkReservationPlot(itemID, x, y) != PlacementReservation::Verdict::Valid) {
        return false;
    }

    const std::size_t queuedBefore = currentProductionQueue.size();
    doProduceItem(itemID, false);
    if(currentProductionQueue.size() != queuedBefore + 1) {
        return false;
    }

    // Next in the house's shared queue: after every plot the house still has planned.
    Uint32 lastPlanned = 0;
    for(const StructureBase* structure : structureList) {
        if(structure->getOwner() != owner || structure->getItemID() != Structure_ConstructionYard) {
            continue;
        }
        for(const ProductionQueueItem& entry : static_cast<const ConstructionYard*>(structure)->getProductionQueue()) {
            if(entry.reservationID != 0) lastPlanned = std::max(lastPlanned, entry.planOrder);
        }
    }

    ProductionQueueItem& order = currentProductionQueue.back();
    order.reservationID = nextReservationID;
    order.plotX = x;
    order.plotY = y;
    order.reservationFailed = false;
    order.planOrder = lastPlanned + 1;
    order.foundationFor = 0;
    nextReservationID = PlacementReservation::nextReservationID(nextReservationID);
    return true;
}

bool ConstructionYard::doCancelReservation(Uint32 reservationID) {
    const auto queued = std::find_if(currentProductionQueue.begin(), currentProductionQueue.end(),
        [reservationID](const ProductionQueueItem& entry) { return entry.reservationID == reservationID; });
    if(reservationID == 0 || queued == currentProductionQueue.end()) {
        return false;
    }
    const ProductionQueueItem cancelled = *queued;
    const PlacementReservation::CancelResult result =
        PlacementReservation::eraseReservation(currentProductionQueue, reservationID);
    if(!result.found) {
        return false;
    }
    productionQueueChanged();

    for(BuildItem& buildItem : buildList) {
        if(buildItem.itemID == result.itemID && buildItem.num > 0) {
            buildItem.num--;
            break;
        }
    }

    if(result.wasInProduction) {
        // Exactly what cancelling the item under construction refunds today.
        refundProductionProgress();
        deployTimer = 0;
        produceNextAvailableItem();
    }

    cancelFoundation(cancelled);
    return true;
}

void ConstructionYard::doCancelItem(Uint32 itemID, bool multipleMode) {
    std::vector<ProductionQueueItem> planned;
    for(const ProductionQueueItem& entry : currentProductionQueue) {
        if(entry.itemID == itemID && entry.reservationID != 0) {
            planned.push_back(entry);
        }
    }
    BuilderBase::doCancelItem(itemID, multipleMode);
    for(const ProductionQueueItem& entry : planned) {
        if(std::none_of(currentProductionQueue.begin(), currentProductionQueue.end(),
               [&entry](const ProductionQueueItem& left) { return left.reservationID == entry.reservationID; })) {
            cancelFoundation(entry);
        }
    }
}

void ConstructionYard::cancelFoundation(const ProductionQueueItem& building) {
    // The concrete Concrete first planned for a building goes with it, from whichever yard holds
    // it, each slab refunded like any cancel. Ids are collected first: a cancel moves queues on.
    if(building.planOrder == 0 || slabItem(building.itemID)) {
        return;
    }
    const PlacementReservation::Footprint plot = plannedPlot(building.itemID, building.plotX, building.plotY);
    std::vector<std::pair<ConstructionYard*, Uint32>> foundation;
    for(StructureBase* structure : structureList) {
        if(structure->getOwner() != owner || structure->getItemID() != Structure_ConstructionYard) {
            continue;
        }
        auto* yard = static_cast<ConstructionYard*>(structure);
        for(const ProductionQueueItem& entry : yard->currentProductionQueue) {
            if(entry.reservationID != 0 && entry.foundationFor == building.planOrder && slabItem(entry.itemID)
               && PlacementReservation::overlaps(plot, plannedPlot(entry.itemID, entry.plotX, entry.plotY))) {
                foundation.emplace_back(yard, entry.reservationID);
            }
        }
    }
    for(const auto& slab : foundation) {
        slab.first->doCancelReservation(slab.second);
    }
}

void ConstructionYard::handleReservePlacementClick(Uint32 itemID, int x, int y) {
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_BUILDER_RESERVE_PLACEMENT,
        objectID, itemID, static_cast<Uint32>(x), static_cast<Uint32>(y)));
}

void ConstructionYard::handleCancelReservationClick(Uint32 reservationID) {
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_BUILDER_CANCEL_RESERVATION,
        objectID, reservationID));
}

void ConstructionYard::moveOwnUnitsOffPlot(Uint32 itemID, int x, int y, bool idleOnly) {
    moveUnitsOffPlot(itemID, x, y, idleOnly, false);
}

void ConstructionYard::moveUnitsOffPlot(Uint32 itemID, int x, int y, bool idleOnly, bool includeAllies) {
    // Seeded from the cycle, like the sidebar's version of this request, so every peer
    // picks the same spots without drawing from the game's random generator. The orders
    // are the forced moves UnitBase::handleMoveClick would send, applied in the tick.
    Random tempRandomGen(currentGame->getGameCycleCount());
    const Coord size = ::getStructureSize(itemID);
    const auto moveOff = [&](UnitBase* pUnit) {
        if(pUnit == nullptr || !pUnit->isRespondable()
           || (includeAllies ? pUnit->getOwner()->getTeamID() != owner->getTeamID() : pUnit->getOwner() != owner)) {
            return;
        }
        if(idleOnly && (pUnit->isMoving() || pUnit->getAttackMode() == HOLD
                        || (pUnit->getDestination().isValid() && pUnit->getDestination() != pUnit->getLocation()))) {
            return;
        }
        const Coord destination = currentGameMap->findDeploySpot(pUnit, Coord(x, y), tempRandomGen, pUnit->getLocation(), size);
        if(currentGameMap->tileExists(destination.x, destination.y)) {
            if(includeAllies) {
                pUnit->leaveHoldForOrder();
                pUnit->leaveFormation();
            }
            pUnit->doMove2Pos(destination.x, destination.y, true);
        }
    };
    for(int tileY = y; tileY < y + size.y; tileY++) {
        for(int tileX = x; tileX < x + size.x; tileX++) {
            Tile* pTile = currentGameMap->getTile(tileX, tileY);
            if(pTile == nullptr) continue;
            if(pTile->hasANonInfantryGroundObject()) {
                ObjectBase* pObject = pTile->getNonInfantryGroundObject();
                if(pObject->isAUnit()) {
                    moveOff(static_cast<UnitBase*>(pObject));
                }
            } else if(pTile->hasInfantry()) {
                const auto infantryList = pTile->getInfantryList();
                for(Uint32 objectID : infantryList) {
                    moveOff(dynamic_cast<InfantryBase*>(currentGame->getObjectManager().getObject(objectID)));
                }
            }
        }
    }
}

void ConstructionYard::keepPlannedPlotsClear() {
    // Planned plots stay free: once a second (staggered per yard) this house's units that have
    // stopped on one are sent off it. Units walking through are left alone.
    const Uint32 period = MILLI2CYCLES(1000);
    if(period == 0 || (currentGame->getGameCycleCount() + objectID) % period != 0) {
        return;
    }
    const bool retry = currentGame->getGameInitSettings().getGameOptions().retryPlannedPlacement;
    for(const ProductionQueueItem& entry : currentProductionQueue) {
        if(entry.reservationID != 0 && (retry || !entry.reservationFailed)) {
            moveUnitsOffPlot(entry.itemID, entry.plotX, entry.plotY, true, retry);
        }
    }
}

void ConstructionYard::takeSharedQueueWork() {
    // An idle yard pulls the next planned order from the house's other yards. Only the queue
    // behind each front moves: those entries hold no money and no progress, and the plot is the
    // house's, so any yard that can build the item can take it. Checked twice a second, at a
    // per-yard phase, in structure-list order, so every peer moves the same order.
    if(!currentGame->getGameInitSettings().getGameOptions().sharedYardQueue
       || !currentProductionQueue.empty() || isUpgrading()
       || owner->getNumItems(Structure_ConstructionYard) < 2) {
        return;
    }
    const Uint32 period = MILLI2CYCLES(500);
    if(period != 0 && (currentGame->getGameCycleCount() + objectID) % period != 0) {
        return;
    }
    struct Offer { ConstructionYard* yard; std::list<ProductionQueueItem>::iterator entry; };
    std::vector<Offer> offers;
    std::vector<PlacementReservation::SharedSlot> slots;
    std::size_t yardOrder = 0;
    for(StructureBase* structure : structureList) {
        if(structure->getOwner() != owner || structure->getItemID() != Structure_ConstructionYard) {
            continue;
        }
        auto* yard = static_cast<ConstructionYard*>(structure);
        if(yard != this) {
            std::size_t position = 0;
            for(auto entry = yard->currentProductionQueue.begin(); entry != yard->currentProductionQueue.end(); ++entry, ++position) {
                if(position == 0 || entry->reservationID == 0 || !mayReserveItem(entry->itemID)) continue;
                offers.push_back({yard, entry});
                slots.push_back({entry->planOrder, position, yardOrder});
                break;
            }
        }
        ++yardOrder;
    }
    const int pick = PlacementReservation::pickSharedOrder(slots);
    if(pick < 0) {
        return;
    }
    ConstructionYard* donor = offers[static_cast<std::size_t>(pick)].yard;
    ProductionQueueItem moved = *offers[static_cast<std::size_t>(pick)].entry;
    donor->currentProductionQueue.erase(offers[static_cast<std::size_t>(pick)].entry);
    for(BuildItem& buildItem : donor->buildList) {
        if(buildItem.itemID == moved.itemID && buildItem.num > 0) {
            buildItem.num--;
            break;
        }
    }
    for(BuildItem& buildItem : buildList) {
        if(buildItem.itemID == moved.itemID) {
            buildItem.num++;
            moved.price = buildItem.price;
            break;
        }
    }
    // Ids are unique per yard: the order takes this yard's next one.
    moved.reservationID = nextReservationID;
    nextReservationID = PlacementReservation::nextReservationID(nextReservationID);
    currentProductionQueue.push_back(moved);
    donor->productionQueueChanged();
    currentGame->getQuantBotMissionAuthority().productionChanged(*this,
        moved.origin.issuer != QuantBotMissionAuthority::UnknownIssuer);
    clearProductionProgress();
    currentProducedItem = moved.itemID;
    reservedPlacementWaitCycles = 0;
}

bool ConstructionYard::foreignUnitsOnPlot(Uint32 itemID, int x, int y) const {
    const Coord size = ::getStructureSize(itemID);
    for(int tileY = y; tileY < y + size.y; tileY++) {
        for(int tileX = x; tileX < x + size.x; tileX++) {
            const Tile* pTile = currentGameMap->getTile(tileX, tileY);
            if(pTile == nullptr) continue;
            if(pTile->hasANonInfantryGroundObject()) {
                const ObjectBase* pObject = pTile->getNonInfantryGroundObject();
                if(pObject->isAUnit() && pObject->getOwner() != owner) return true;
            } else if(pTile->hasInfantry()) {
                for(Uint32 id : pTile->getInfantryList()) {
                    const ObjectBase* pObject = currentGame->getObjectManager().getObject(id);
                    if(pObject != nullptr && pObject->getOwner() != owner) return true;
                }
            }
        }
    }
    return false;
}

bool ConstructionYard::hostileUnitsOnPlot(Uint32 itemID, int x, int y) const {
    const Coord size = ::getStructureSize(itemID);
    const auto hostile = [&](const ObjectBase* object) {
        return object != nullptr && object->isAUnit() && object->getOwner() != nullptr
            && object->getOwner()->getTeamID() != owner->getTeamID();
    };
    for(int dy = 0; dy < size.y; ++dy) for(int dx = 0; dx < size.x; ++dx) {
        const Tile* tile = currentGameMap->getTile(x + dx, y + dy);
        if(tile == nullptr) continue;
        if(tile->hasANonInfantryGroundObject() && hostile(tile->getNonInfantryGroundObject())) return true;
        for(Uint32 id : tile->getInfantryList())
            if(hostile(currentGame->getObjectManager().getObject(id))) return true;
    }
    return false;
}

bool ConstructionYard::plannedRangeCanArrive(const ProductionQueueItem& order, RangeSource* source) const {
    // Chain planning lets a plot lean on another planned plot for build range. That plot only
    // helps if it can still be built: anywhere in another yard, or behind this yard's front
    // when another yard can take it from the shared queue. This yard's front is this order.
    // A building that waits for this very concrete brings nothing, and neither do plots that
    // only lean on each other: one of them has to be in the house's own range.
    struct Planned { PlacementReservation::Footprint plot; RangeSource source; bool arrives; };
    std::vector<Planned> planned;
    const PlacementReservation::Footprint plot = plannedPlot(order.itemID, order.plotX, order.plotY);
    const bool othersTakeWork = currentGame->getGameInitSettings().getGameOptions().sharedYardQueue
        && owner->getNumItems(Structure_ConstructionYard) >= 2;
    for(const StructureBase* structure : structureList) {
        if(structure->getOwner() != owner || structure->getItemID() != Structure_ConstructionYard) {
            continue;
        }
        const auto* yard = static_cast<const ConstructionYard*>(structure);
        bool front = true;
        for(const ProductionQueueItem& entry : yard->getProductionQueue()) {
            const bool isFront = front;
            front = false;
            if(entry.reservationID == 0 || (yard == this && (isFront || !othersTakeWork))) {
                continue;
            }
            const PlacementReservation::Footprint other = plannedPlot(entry.itemID, entry.plotX, entry.plotY);
            if(plot.foundation && !other.foundation && order.planOrder < entry.planOrder
               && PlacementReservation::overlaps(plot, other)) {
                continue;
            }
            planned.push_back({other, {yard->getObjectID(), entry.reservationID},
                               plotInOwnRange(owner, entry.itemID, entry.plotX, entry.plotY)});
        }
    }
    for(bool more = true; more;) {
        more = false;
        for(const Planned& near : planned) {
            if(!near.arrives) {
                continue;
            }
            if(PlacementReservation::withinRange(plot, near.plot, BUILDRANGE)) {
                if(source != nullptr) *source = near.source;
                return true;
            }
            for(Planned& next : planned) {
                if(!next.arrives && PlacementReservation::withinRange(next.plot, near.plot, BUILDRANGE)) {
                    next.arrives = more = true;
                }
            }
        }
    }
    return false;
}

bool ConstructionYard::isAwaitingRange(RangeSource* source) const {
    if(!isAwaitingReservedPlacement() || isAwaitingFoundation()) {
        return false;
    }
    const ProductionQueueItem& order = currentProductionQueue.front();
    return currentGame->getGameInitSettings().getGameOptions().retryPlannedPlacement
        && plotTilesOk(order.itemID, order.plotX, order.plotY)
        && !plotInOwnRange(owner, order.itemID, order.plotX, order.plotY)
        && plannedRangeCanArrive(order, source);
}

void ConstructionYard::updateReservedPlacement() {
    if(!isAwaitingReservedPlacement()) {
        return;
    }

    ProductionQueueItem& order = currentProductionQueue.front();
    // Concrete planned earlier under the plot but queued in another yard is laid first; this yard
    // keeps the finished building and its plot meanwhile, neither blocked nor stuck.
    if(foundationPending(order)) {
        reservedPlacementWaitCycles = 0;
        return;
    }
    const Uint32 itemID = order.itemID;
    const int x = order.plotX;
    const int y = order.plotY;

    const bool retry = currentGame->getGameInitSettings().getGameOptions().retryPlannedPlacement;
    // Re-arm reservations saved after the old permanent fallback. Never reinterpret
    // an ordinary unreserved order, which still needs the player to choose a plot.
    if(retry) order.reservationFailed = false;
    const bool placeableNow = plotPlaceableNow(owner, itemID, x, y);
    const bool placeableIgnoringUnits = !placeableNow
        && plotTilesOk(itemID, x, y) && plotInOwnRange(owner, itemID, x, y);
    const bool hostile = retry && hostileUnitsOnPlot(itemID, x, y);
    // Nothing will ever bring the plot into range (e.g. the order it was chain-planned on was
    // cancelled): waiting would hold up the whole queue, so it is cancelled and refunded.
    const bool rangeUnreachable = retry && !placeableNow && !plotInOwnRange(owner, itemID, x, y)
        && !plannedRangeCanArrive(order);

    switch(PlacementReservation::decideCompletion(placeableNow, placeableIgnoringUnits, retry, hostile, rangeUnreachable)) {
        case PlacementReservation::Completion::Cancel: {
            const Uint32 reservationID = order.reservationID;
            if(doCancelReservation(reservationID) && owner == pLocalHouse) {
                currentGame->addToNewsTicker(fmt::sprintf(hostile
                    ? _("%s cancelled: enemy units are on the planned site")
                    : _("%s cancelled: the planned site is out of build range"), resolveItemName(itemID)));
            }
            return;
        }

        case PlacementReservation::Completion::Retry: {
            if(reservedPlacementWaitCycles % MILLI2CYCLES(1000) == 0)
                moveUnitsOffPlot(itemID, x, y, false, true);
            reservedPlacementWaitCycles++;
            return;
        }
        case PlacementReservation::Completion::Place: {
            // The order is now an ordinary finished building at its planned site; place it
            // through the same path a CMD_PLACE_STRUCTURE takes.
            reservedPlacementWaitCycles = 0;
            if(placeFinishedStructure(x, y)) {
                if(owner == pLocalHouse) {
                    soundPlayer->playSound(Sound_PlaceStructure);
                }
                return;
            }
        } break;

        case PlacementReservation::Completion::WaitForUnits: {
            // Units never cancel the plan. Own units are asked off once a second, as a player
            // clicking on a blocked plot would; another house's units are waited out. Meanwhile
            // the player may place the building elsewhere by hand (doPlaceStructure byPlayer).
            if(reservedPlacementWaitCycles == 0 && owner == pLocalHouse && foreignUnitsOnPlot(itemID, x, y)) {
                currentGame->addToNewsTicker(fmt::sprintf(_("%s is waiting: enemy units are on the planned site"), resolveItemName(itemID)));
            }
            if(reservedPlacementWaitCycles % MILLI2CYCLES(1000) == 0) {
                moveOwnUnitsOffPlot(itemID, x, y, false);
            }
            reservedPlacementWaitCycles++;
            return;
        }

        case PlacementReservation::Completion::Fallback:
        default:
            break;
    }

    if(retry) {
        ++reservedPlacementWaitCycles;
        return;
    }

    // Fall back to today's ready-to-place state: the ghost turns red and the player
    // places the building by hand.
    order.reservationFailed = true;
    reservedPlacementWaitCycles = 0;
    if(owner == pLocalHouse) {
        currentGame->addToNewsTicker(fmt::sprintf(_("%s could not be placed at the planned site"), resolveItemName(itemID)));
        soundPlayer->playSound(Sound_InvalidAction);
    }
}

void ConstructionYard::updateStructureSpecificStuff() {
    if(!ModManager::instance().isTornieFamilyContentActive()
       || currentGame == nullptr || getOwner() == nullptr || !getOwner()->isAI()
       || getOwner()->getTechLevel() < 9
       || getOwner()->getNumItems(Structure_LoveFactory) > 0
       || getProductionQueueSize() > 0
       || getCurrentProducedItem() != ItemID_Invalid
       || isUpgrading()
       || !isAvailableToBuild(Structure_LoveFactory)) {
        return;
    }

    const BuildItem* loveFactory = getBuildItem(Structure_LoveFactory);
    if(loveFactory != nullptr
       && getOwner()->getCredits() >= static_cast<int>(loveFactory->price) + 1500) {
        doProduceItem(Structure_LoveFactory);
    }
}
