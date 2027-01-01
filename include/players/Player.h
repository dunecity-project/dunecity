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

#ifndef PLAYER_H
#define PLAYER_H

#include <data.h>
#include <DataTypes.h>
#include <FormationOrders.h>
#include <misc/InputStream.h>
#include <misc/OutputStream.h>
#include <misc/RobustList.h>
#include <misc/string_util.h>

#include <vector>

namespace CombatReward { struct Totals; }
class GameInitSettings;
class Random;
class Map;
class House;
class ObjectBase;
class StructureBase;
class BuilderBase;
class StarPort;
class ConstructionYard;
class Palace;
class TurretBase;
class GroundUnit;
class UnitBase;
class Devastator;
class Harvester;
class InfantryBase;
class MCV;

class Player {
public:

    /**
        Reserved controller id for the detached observer UI identity (Game::setupSpectatorView).
        Registered controllers always get (houseID << 4) | index from House::addPlayer, so the
        highest id a real controller can ever hold is ((NUM_HOUSES-1) << 4) | 0xF. Keeping the
        observer outside that range is what makes every command it emits fail
        CommandAuthorization::authorizeActor() with NoIssuer on every peer: getPlayerByID() is a
        map lookup, and this id is never registered.
    */
    static constexpr Uint8 OBSERVER_PLAYER_ID = 255;
    static_assert(static_cast<unsigned>(((NUM_HOUSES - 1) << 4) | 0xF) < OBSERVER_PLAYER_ID,
                  "OBSERVER_PLAYER_ID must stay outside the (houseID << 4) | index range");

    Player(House* associatedHouse, const std::string& playername);
    Player(InputStream& stream, House* associatedHouse);
    virtual ~Player() = 0;

    Player(const Player &) = delete;
    Player(Player &&) = delete;
    Player& operator=(const Player &) = delete;
    Player& operator=(Player &&) = delete;

    virtual void save(OutputStream& stream) const;

    virtual void update() = 0;

    /**
        Notifies that a structure or unit was built.
        \param  pObject  the object that was built
    */
    virtual void onObjectWasBuilt(const ObjectBase* pObject) { }

    /**
        Notifies that a structure of type itemID was destroyed at the specified location.
        \param  itemID      the structure that was destroyed
        \param  location    the location the building was located
    */
    virtual void onDecrementStructures(int itemID, const Coord& location) { }

    /// The same for a building this house had captured from the one that built it.
    virtual void onCapturedStructureLost(int itemID, const Coord& location) { onDecrementStructures(itemID, location); }

    /**
        Notifies that a unit of type itemID was destroyed.
        \param  itemID      the unit that was destroyed
    */
    virtual void onDecrementUnits(int itemID) { }

    /**
        Notifies that an enemy unit of type itemID was destroyed.
        \param  itemID      the enemy unit that was destroyed
    */
    virtual void onIncrementUnitKills(int itemID) { }
    // Simulation hook, independent of telemetry and legacy kill statistics.
    // Called once for a confirmed hostile unit death, using shot provenance.
    virtual void onHostileUnitKilled(Uint32 itemID, Uint32 originalHouseID) { }
    // Called once for a hostile structure this player's house destroyed, using shot provenance;
    // \a attackerID is the object that dealt the destroying hit (the shooter of a bullet).
    virtual void onHostileStructureDestroyed(Uint32 itemID, Uint32 originalHouseID, Uint32 attackerID) { }
    /**
        An object was hit by something or damaged somehow else.
        \param  pObject     the object that was damaged
        \param  damage      the damage taken
        \param  damagerID   the shooter of the bullet, rocket, etc. if known; NONE_ID otherwise
    */
    virtual void finishTelemetry() { }

    // This controller's displayed city population ceiling for AI construction.
    // Zero means unrestricted (including humans). Natural house growth is
    // limited only when every controller has a positive ceiling, so a helper
    // never prevents its human partner's city from growing.
    virtual int getCityPopulationLimit(int mapArea) const { return 0; }
    // Observational hook; must never influence command selection or simulation RNG.
    virtual void onCombatReward(Uint32 attacker, Uint32 target, const CombatReward::Totals& reward) { }
    virtual void onDamage(const ObjectBase* pObject, int damage, Uint32 damagerID) { }

    const House* getHouse() const { return pHouse; }
    Uint8 getPlayerID() const { return playerID; }

    std::string getPlayername() const { return playername; }
    void setPlayername(const std::string& playername) { this->playername = playername; }

    std::string getPlayerclass() const { return playerclass; }
    void setPlayerclass(const std::string& playerclass) { this->playerclass = playerclass; }

protected:

    /**
        Logs a debug message
        \param  fmt the format string of the debug message
        \param ...
    */
    void logDebug(PRINTF_FORMAT_STRING const char* fmt, ...) const PRINTF_VARARG_FUNC(2);

    /**
        Logs a warning message
        \param  fmt the format string of the debug message
        \param ...
        */
    void logWarn(PRINTF_FORMAT_STRING const char* fmt, ...) const PRINTF_VARARG_FUNC(2);

    Random& getRandomGen() const;
    const GameInitSettings& getGameInitSettings() const;
    Uint32 getGameCycleCount() const;
    int getTechLevel() const;

    const Map& getMap() const;
    const ObjectBase* getObject(Uint32 objectID) const;

    const RobustList<const StructureBase*>& getStructureList() const;
    const RobustList<const UnitBase*>& getUnitList() const;

    const House* getHouse(int houseID) const;

    /**
        Start repairing the structure pObject or sending the unit pObject to the rapair yard.
        \param  pObject  the structure or unit to repair
    */
    void doRepair(const ObjectBase* pObject, const char* caller = __builtin_FUNCTION()) const;

    /**
        Set the deploy position of pStructure. Units produced in this structure will move directly to
        this position x,y after being deployed.
        \param  pStructure  the structure to set the deploy coordinates for
        \param  x           the x coordinate (in tile coordinates)
        \param  y           the y coordinate (in tile coordinates)
    */
    void doSetDeployPosition(const StructureBase* pStructure, int x, int y) const;

    /**
        Start upgrading pBuilder.
        \param  pBuilder  the structure to upgrade
        \return true if upgrading was started, false if not possible or already upgrading
    */
    bool doUpgrade(const BuilderBase* pBuilder) const;
    /// Convert an eligible family Scoutpost without spending another AI order's reserve.
    bool doUpgradeScoutpost(const StructureBase* pStructure, int spendable) const;

    /**
        Start production of the specified item in pBuilder.
        \param  pBuilder        the structure to build in
        \param  itemID          the item to produce
    */
    void doProduceItem(const BuilderBase* pBuilder, Uint32 itemID) const;

    /**
        Cancel production of the specified item in pBuilder.
        \param  pBuilder        the structure to build in
        \param  itemID          the item to cancel
    */
    void doCancelItem(const BuilderBase* pBuilder, Uint32 itemID) const;

    /**
        Sets the currently in pBuilder produced item on hold or continues production.
        \param  pBuilder        the structure to stop/resume production in
        \param  bOnHold         true = hold production; false = resume production
    */
    void doSetOnHold(const BuilderBase* pBuilder, bool bOnHold) const;

    /**
        Limit the build speed of the specified builder.
        \param  pBuilder        the structure to limit the build speed of
        \param  buildSpeedLimit the new build speed limit if that builder; must be between 0.0 and 1.0
    */
    void doSetBuildSpeedLimit(const BuilderBase* pBuilder, FixPoint buildSpeedLimit) const;

    /**
        Start building a random item in pBuilder. If pBuilder is a Starport a random item is
        added to the order list
        \param  pBuilder  the structure to build in
    */
    void doBuildRandom(const BuilderBase* pBuilder) const;

    /**
        Selects an available Tornie-family custom unit at a deliberately low frequency.
        Active ObjectData and factory prerequisites keep unrelated mods and
        unavailable captured technology out of this path.
    */
    int chooseLowPriorityCustomUnit(const BuilderBase* pBuilder, int chanceDenominator = 5, bool (*skip)(Uint32 itemID) = nullptr) const;
    bool hasTornieProductionUpgradeGoal(const BuilderBase* pBuilder) const;
    Uint32 chooseTornieHarvester(const BuilderBase* pBuilder, int money) const;

    /// Existing AI economy targets, extended to the family's worker and refinery variants.
    int getAIHarvesterCount() const;
    int getAIRefineryBays() const;
    /// Prefer an available, affordable family building with the same strategic role.
    Uint32 chooseTornieStructure(const BuilderBase* pBuilder, Uint32 itemID, int money) const;

    /**
        Send order and wait for delivery to pStarport.
        \param  pStarport  the Starport to send order for
    */
    void doPlaceOrder(const StarPort* pStarport) const;

    /**
        Places the currently in pConstYard produced structure on the map at x,y.
        \param  pConstYard  the construction yard that has produced the structure
        \param  x           the x coordinate (in tile coordinates)
        \param  y           the y coordinate (in tile coordinates)
        \return true if placement was successful, false otherwise
    */
    bool doPlaceStructure(const ConstructionYard* pConstYard, int x, int y) const;

    /**
        Asks this player's idle units standing on a planned site off it, as the pre-placement
        queue does for its plots (ConstructionYard::moveOwnUnitsOffPlot with idleOnly).
        \param  pConstYard  the construction yard the site is planned for
        \param  itemID      the structure planned there (its footprint)
        \param  x           the x coordinate of the site (in tile coordinates)
        \param  y           the y coordinate of the site (in tile coordinates)
    */
    void doMoveOwnUnitsOffPlot(const ConstructionYard* pConstYard, Uint32 itemID, int x, int y) const;

    /**
        Plans a building as a human does with the planning cursor (CMD_BUILDER_RESERVE_PLACEMENT): the
        order is queued and its plot reserved in one step; the yard places it there when it is finished.
        Refused, as on every peer, while the match rule Plan Building Sites is off.
        \param  pConstYard  the construction yard to order from
        \param  itemID      the structure to plan
        \param  x           the x coordinate of the plot (in tile coordinates)
        \param  y           the y coordinate of the plot (in tile coordinates)
        \return true if the plan was queued
    */
    bool doReservePlacement(const ConstructionYard* pConstYard, Uint32 itemID, int x, int y) const;

    /**
        Cancels one planned order (CMD_BUILDER_CANCEL_RESERVATION, a right-click on its ghost); the
        order under construction refunds its progress as an ordinary cancel does.
        \param  pConstYard      the construction yard holding the plan
        \param  reservationID   the plan's reservation id in that yard
        \return true if the plan was found and cancelled
    */
    bool doCancelReservation(const ConstructionYard* pConstYard, Uint32 reservationID) const;

    /**
        Activate the special palace weapon Fremen or Saboteur. For the Deathhand see doLaunchDeathhand.
        \param  pPalace the palace to activate the special weapon of
    */
    void doSpecialWeapon(const Palace* pPalace) const;
    /// City Plane Purchase: has an own Airport launch a city airplane for its price. False when
    /// the Airport cannot sell one now (Airport::canBuyAirplane).
    bool doBuyCityAirplane(const class Airport* airport) const;

    /**
        Launch the deathhand missile an target position x,y.
        \param  pPalace the palace to activate the special weapon of
        \param  xpos    x coordinate (in tile coordinates)
        \param  ypos    y coordinate (in tile coordinates)
    */
    Coord findNuclearMissileTarget() const;
    void doLaunchDeathhand(const Palace* pPalace, int x, int y) const;
    /// Spice Bloom order for the house's Fremen Palace worm (Sandworm::doSpiceBloom).
    bool doSpiceBloom(const class Sandworm* worm, int x, int y) const;

    /**
        Attacks with turret pTurret the object pObject.
        \param  pTurret         the turret to attack with
        \param  pTargetObject   the object to attack
    */
    void doAttackObject(const TurretBase* pTurret, const ObjectBase* pTargetObject) const;


    /**
        Moves the unit pUnit to x,y.
        \param  pUnit   the unit to move
        \param  x    the x position on the map
        \param  y    the y position on the map
        \param  bForced true, if the unit should ignore everything else
        \param  caller  the function giving the order (filled in by the compiler). It is here and
                        on the other unit orders for one reason: a Saboteur keeps its own hunt, so
                        an order to one is refused and logged with the army code that gave it
                        (Saboteur::armyOrder, docs: HANDOVER 2026-11-22).
    */
    void doMove2Pos(const UnitBase* pUnit, int x, int y, bool bForced, const char* caller = __builtin_FUNCTION()) const;

    /**
        Sends pUnit towards x,y in Hunt mode: it attacks any enemy it meets on
        the way and hunts normally once there (UnitBase::doHuntToward).
    */
    void doHuntToward(const UnitBase* pUnit, int x, int y, const char* caller = __builtin_FUNCTION()) const;

    /**
        The formation shape the AI players use (docs/formations.md): QuantBot Config.ini
        [General Behavior] WaveFormation - a FormationPlanner::Shape id, or
        QuantBotConfig::kWaveFormationNone (the default) for plain per-unit orders. Blob is
        QuantBot's own hunt-party behaviour, not a shape, so it reads as None here.
    */
    static int aiFormationShape();

    /**
        Moves a chosen group as one formation (docs/formations.md): FormationOrders plans a
        slot per unit in 'shape' (a FormationPlanner::Shape id, default aiFormationShape()),
        each unit is sent to its slot with doMove2Pos, and the group keeps the slowest member's
        pace. With shape kWaveFormationNone, or fewer than FormationOrders::kMinAIGroup eligible
        ground units, every unit gets the plain doMove2Pos to x,y, as before. Aircraft in the
        list always do.
    */
    void doFormationMove(const std::vector<const UnitBase*>& units, int x, int y, bool bForced,
                         int shape = aiFormationShape(), const char* caller = __builtin_FUNCTION()) const;

    /**
        Hunting in formation: each unit hunts its way (doHuntToward) to its own slot in
        'shape' around x,y at the group's pace, and the first contact any member makes breaks
        the whole group into a fight (FormationOrders::breakHunt). Same fallback as
        doFormationMove(), with doHuntToward to x,y.
    */
    void doFormationHuntToward(const std::vector<const UnitBase*>& units, int x, int y,
                               int shape = aiFormationShape(), const char* caller = __builtin_FUNCTION()) const;

    /**
        Units that already have their orders (a Hunt wave, a forced attack on one objective)
        travel at the slowest one's pace without being given destinations. Does nothing for
        fewer than FormationOrders::kMinAIGroup eligible ground units.
    */
    void doFormUp(const std::vector<const UnitBase*>& units, const char* caller = __builtin_FUNCTION()) const;

    /**
        Moves the unit pUnit to x,y.
        \param  pUnit           the unit to move
        \param  pTargetObject   the object to move to
    */
    void doMove2Object(const UnitBase* pUnit, const ObjectBase* pTargetObject, const char* caller = __builtin_FUNCTION()) const;

    /**
        Orders the unit pUnit to attack position x,y.
        \param  pUnit   the unit that shall attack
        \param  x       the x position on the map
        \param  y       the y position on the map
        \param  bForced true, if the unit should ignore everything else
    */
    void doAttackPos(const UnitBase* pUnit, int x, int y, bool bForced, const char* caller = __builtin_FUNCTION()) const;

    /**
        Attacks with unit pUnit the object pObject.
        \param  pUnit           the unit to attack with
        \param  pTargetObject   the object to attack
        \param  bForced         true, if the unit should ignore everything else
    */
    void doAttackObject(const UnitBase* pUnit, const ObjectBase* pTargetObject, bool bForced, const char* caller = __builtin_FUNCTION()) const;

    /**
        Change the attack mode of pUnit to attackMode.
        \param  pUnit           the unit to change attack mode of
        \param  attackMode      the new attack mode
    */
    void doSetAttackMode(const UnitBase* pUnit, ATTACKMODE attackMode, const char* caller = __builtin_FUNCTION()) const;

    /**
        Start the devastation sequence of a devastator
        \param  pDevastator the devastator to devastate
    */
    void doStartDevastate(const Devastator* pDevastator) const;

    /**
        Orders pHarvester to return to a refinery
        \param  pHarvester the harvester to return
    */
    void doReturn(const Harvester* pHarvester) const;

    /**
        The infantry unit pInfantry shall capture pTargetStructure
        \param  pInfantry           the unit to capture with
        \param  pTargetStructure    the object to attack
    */
    void doCaptureStructure(const InfantryBase* pInfantry, const StructureBase* pTargetStructure) const;

    /**
       Deploy MCV pMCV. If deploying was successful this unit does not exist anymore.
       \param  pMCV the MCV to deploy
       \return true, if deploying was successful, false otherwise.
    */
    bool doDeploy(const MCV* pMCV) const;


    /**
        Request a carryall to take unit to location
        This isn't in the original game but will make it fun
    */

    bool doRequestCarryallDrop(const GroundUnit* pGroundUnit, const char* caller = __builtin_FUNCTION()) const;

    /// A fresh formation group id for this controller (FormationPlanner::makeGroupID).
    Uint32 allocateFormationGroup() const;


private:
    friend class House;
    // Game::setupSpectatorView() re-stamps the detached observer identity with
    // OBSERVER_PLAYER_ID. Narrow friendship instead of a public setter: nothing else may
    // ever change a controller id once House::addPlayer has registered it.
    friend class Game;

    House* pHouse;
    Uint8 playerID;
    // Several groups formed in one cycle get distinct tokens. Only ever compared within the
    // current cycle, so not saved: a save never falls between two orders of one cycle.
    mutable Uint32 formationTokenCycle = 0;
    mutable Uint32 formationTokensThisCycle = 0;
    std::string playername;
    std::string playerclass;
};

#endif // PLAYER_H
