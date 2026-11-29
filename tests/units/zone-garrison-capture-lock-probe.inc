// Included inside ZoneGarrisonProbe after its real player-input helpers.
// Capture is refused while another house has any occupant, at every entry point.
// Explicit Attack, real evacuation/repair, and a fresh player Capture remain distinct.

// entryFor takes the lot's live capacity (Stefan: "change the garrison size max to be in line with
// density - 3 for density 3 and down to 0"). The house/team locks below use a density-3 lot's three places.
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_HARKONNEN, 2, 1, HOUSE_HARKONNEN, 3)
              == DuneCity::ZoneGarrison::Entry::Refused, "An occupied enemy zone cannot be captured");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ORDOS, 1, 1, HOUSE_ORDOS, 3)
              == DuneCity::ZoneGarrison::Entry::Refused, "An allied garrison is still another house");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 1, HOUSE_ORDOS, 3)
              == DuneCity::ZoneGarrison::Entry::Refused, "A foreign garrison locks even an own zone");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 1, HOUSE_ATREIDES, 3)
              == DuneCity::ZoneGarrison::Entry::Enter, "Same-house reinforcement remains available");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 3, HOUSE_ATREIDES, 3)
              == DuneCity::ZoneGarrison::Entry::Refused, "Reinforcement still obeys capacity");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_HARKONNEN, 2, 0, HOUSE_HARKONNEN, 3)
              == DuneCity::ZoneGarrison::Entry::EnterAndTake, "An empty enemy zone remains capturable");

// Live capacity boundaries per density (Stefan: "change the garrison size max to be in line with
// density - 3 for density 3 and down to 0"): the last place admits, a full lot refuses, houses hold nobody.
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 2, HOUSE_ATREIDES, 3)
              == DuneCity::ZoneGarrison::Entry::Enter, "A density-3 lot admits its third soldier");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 1, HOUSE_ATREIDES, 2)
              == DuneCity::ZoneGarrison::Entry::Enter, "A density-2 lot admits its second soldier");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 2, HOUSE_ATREIDES, 2)
              == DuneCity::ZoneGarrison::Entry::Refused, "A full density-2 lot refuses a third soldier");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 0, HOUSE_ATREIDES, 1)
              == DuneCity::ZoneGarrison::Entry::Enter, "A density-1 lot admits one soldier");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 1, HOUSE_ATREIDES, 1)
              == DuneCity::ZoneGarrison::Entry::Refused, "A full density-1 lot refuses a second soldier");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_ATREIDES, 1, 0, HOUSE_ATREIDES, 0)
              == DuneCity::ZoneGarrison::Entry::Refused, "Density-0 houses refuse an own soldier");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_HARKONNEN, 2, 0, HOUSE_HARKONNEN, 1)
              == DuneCity::ZoneGarrison::Entry::EnterAndTake, "An empty density-1 enemy lot remains capturable");
static_assert(DuneCity::ZoneGarrison::entryFor(HOUSE_ATREIDES, 1, HOUSE_HARKONNEN, 2, 0, HOUSE_HARKONNEN, 0)
              == DuneCity::ZoneGarrison::Entry::Refused, "Empty density-0 enemy houses cannot be taken by entry");

// Observe native outcomes without changing orders, targets, ownership or the default log sink.
struct CaptureOutcomeLog {
    Uint32 unit;
    SDL_LogOutputFunction previous = nullptr;
    void* previousUser = nullptr;
    int occupiedEnds = 0, ownerEnds = 0, refusals = 0;
    std::array<int, 2> oldOwners{{-1, -1}};

    explicit CaptureOutcomeLog(Uint32 id) : unit(id) {
        SDL_LogGetOutputFunction(&previous, &previousUser);
        SDL_LogSetOutputFunction(output, this);
    }
    ~CaptureOutcomeLog() { SDL_LogSetOutputFunction(previous, previousUser); }
    CaptureOutcomeLog(const CaptureOutcomeLog&) = delete;
    CaptureOutcomeLog& operator=(const CaptureOutcomeLog&) = delete;

    static void SDLCALL output(void* data, int category, SDL_LogPriority priority, const char* message) {
        auto& self = *static_cast<CaptureOutcomeLog*>(data);
        int house = -1;
        unsigned id = 0;
        char reason[32]{};
        if(std::sscanf(message, "ZONE_GARRISON: event=order_ended house=%d why=%31s unit=%u",
                       &house, reason, &id) == 3 && id == self.unit) {
            if(SDL_strcmp(reason, "held_by_other") == 0) ++self.occupiedEnds;
            if(SDL_strcmp(reason, "owner_changed") == 0) {
                if(self.ownerEnds < int(self.oldOwners.size())) self.oldOwners[self.ownerEnds] = house;
                ++self.ownerEnds;
            }
        }
        if(std::sscanf(message, "ZONE_GARRISON: event=refused_at_order house=%d unit=%u",
                       &house, &id) == 2 && id == self.unit) ++self.refusals;
        if(self.previous) self.previous(self.previousUser, category, priority, message);
    }
};

void checkOccupiedCaptureHealth(bool red) {
    Fixture f(red ? "occupied red capture" : "occupied healthy capture");
    f.own->producedPower = f.enemy->producedPower = 10000;
    auto* z = f.zone(f.enemy, Structure_ZoneResidential, 40, 40);
    auto* defender = f.unit(f.enemy, Unit_Soldier, 39, 40);
    f.capture(defender, z);
    require(f.runUntil(20, [&] { return z->getGarrisonSize() == 1; }), f.label + ": defender did not enter");
    if(red) z->setHealth(z->getMaxHealth() / 5);
    require(z->isGarrisoned() && hidden(defender) && z->getGarrisonHouse() == f.enemy
                && (!red || z->getHealthColor() == COLOR_RED), f.label + ": occupied health fixture is wrong");
    auto* attacker = f.unit(f.own, Unit_Trooper, 37, 40);
    auto* infantry = dynamic_cast<InfantryBase*>(attacker);
    require(infantry != nullptr, f.label + ": Trooper is not capture-capable infantry");
    const Uint32 zoneID = z->getObjectID();
    const FixPoint health = z->getHealth();
    const FixPoint attackerHealth = attacker->getHealth();
    const int ownZones = f.own->getNumItems(Structure_ZoneResidential);
    const int enemyZones = f.enemy->getNumItems(Structure_ZoneResidential);
    CaptureOutcomeLog outcomes(attacker->getObjectID());

    // No game cycle occurs between making the red target and these attempts: its live
    // occupant must block Capture before the ordinary low-health evacuation can run.
    require(captureByPlayer(f, {attacker}, z, red, false) == 0,
            f.label + ": real Capture cursor accepted a foreign garrison");
    f.capture(attacker, z);                                      // actual network/player command
    f.own->getPlayerList().front()->doCaptureStructure(infantry, z); // AI/direct pointer entry
    infantry->doCaptureStructure(zoneID);                       // direct ID execution entry
    require(!z->mayEnterGarrison(attacker) && !z->enterGarrison(attacker),
            f.label + ": direct entry bypassed the live garrison lock");
    z->transferOwnership(f.own);                                // final ownership authority
    Command(f.playerOf(f.own), CMD_UNIT_QUEUEORDER, attacker->getObjectID(),
            static_cast<Uint32>(UnitOrderType::Capture), zoneID, 0).executeCommand();
    attacker->doIssueOrder(UnitOrder::on(UnitOrderType::Capture, zoneID), false);
    require(attacker->getAttackMode() != CAPTURE && attacker->getTarget() != z
                && attacker->getOrderQueue().empty() && attacker->isActive()
                && attacker->getHealth() == attackerHealth,
            f.label + ": refused Capture installed an order, hid or consumed its infantry");
    require(f.game->getObjectManager().getObject(zoneID) == z && z->getOwner() == f.enemy
                && z->getGarrisonSize() == 1 && z->getGarrison()[0] == defender->getObjectID()
                && z->getHealth() == health && f.own->getNumItems(Structure_ZoneResidential) == ownZones
                && f.enemy->getNumItems(Structure_ZoneResidential) == enemyZones,
            f.label + ": a rejected entry point replaced, damaged or transferred the occupied zone");
    require(outcomes.refusals >= 2, f.label + ": native pointer/ID refusals were not reported as real refused orders");
    for(int dy = 0; dy < 2; ++dy) for(int dx = 0; dx < 2; ++dx)
        require(currentGameMap->getTile(40 + dx, 40 + dy)->getOwner() == HOUSE_HARKONNEN,
                f.label + ": rejected Capture changed a tile owner");

    if(!red) {
        auto* panel = dynamic_cast<UnitInterface*>(selectUnits(f, {attacker}));
        require(panel && panel->attackButton.isVisible() && panel->attackButton.isEnabled(),
                f.label + ": the actual Attack button is unavailable");
        press(panel->attackButton);
        require(f.game->currentCursorMode == Game::CursorMode_Attack, f.label + ": Attack cursor did not open");
        const int before = queued(*f.game, CMD_UNIT_ATTACKOBJECT);
        clickMap(f, z->getLocation());
        require(f.game->currentCursorMode == Game::CursorMode_Normal
                    && queued(*f.game, CMD_UNIT_ATTACKOBJECT) == before + 1,
                f.label + ": Attack on the occupied zone did not queue its real command");
        const auto removedBefore = f.own->getCombatReward(Unit_Trooper).hpRemovedMilli;
        require(f.runUntil(15, [&] {
            require(z->getOwner() == f.enemy && z->isGarrisoned(),
                    f.label + ": Attack transferred ownership or cleared the garrison before its first hit");
            return z->getHealth() < health && f.own->getCombatReward(Unit_Trooper).hpRemovedMilli > removedBefore;
        }), f.label + ": actual Attack did not damage the zone and credit the Trooper");
        require(attacker->getAttackMode() != CAPTURE && attacker->getTarget() == z,
                f.label + ": explicit Attack was mislabeled or redirected as Capture");
    }
    Command(f.playerOf(f.own), CMD_UNIT_SETMODE, attacker->getObjectID(), STOP).executeCommand();
    Command(f.playerOf(f.enemy), CMD_ZONE_EVACUATE, zoneID).executeCommand();
    require(!z->isGarrisoned() && z->getOwner() == f.enemy && onMapBeside(defender, z, 2),
            f.label + ": the owner's real Evacuate command did not empty the zone");
    Command(f.playerOf(f.enemy), CMD_UNIT_SETMODE, defender->getObjectID(), STOP).executeCommand();
    if(red) {
        Command(f.playerOf(f.enemy), CMD_STRUCTURE_REPAIR, zoneID).executeCommand();
        require(z->repairing && f.runUntil(30, [&] { return z->getHealth() > health; }),
                f.label + ": the owner's real repair did not heal the empty red zone");
    }
    require(captureByPlayer(f, {attacker}, z, !red, true) == 1,
            f.label + ": the real Capture cursor still refused the now-empty valid zone");
    require(f.runUntil(30, [&] { return z->getOwner() == f.own && z->getGarrisonHouse() == f.own; })
                && hidden(attacker) && z->getGarrisonSize() == 1,
            f.label + ": a fresh Capture did not enter and take the cleared zone");
    require(f.own->getNumItems(Structure_ZoneResidential) == ownZones + 1
                && f.enemy->getNumItems(Structure_ZoneResidential) == enemyZones - 1,
            f.label + ": the successful Capture did not transfer structure counts exactly once");
    record(red ? "occupied_capture_red" : "occupied_capture_healthy",
           "UI/direct/queue/ownership capture refused while occupied; real evacuation, repair when needed, fresh player Capture entered and took it");
}

void checkOccupiedCaptureExisting() {
    Fixture f("occupied existing capture");
    f.own->producedPower = f.enemy->producedPower = 10000;
    auto* z = f.zone(f.enemy, Structure_ZoneCommercial, 40, 40);
    auto* active = f.unit(f.own, Unit_Soldier, 30, 40);
    auto* waiting = f.unit(f.own, Unit_Trooper, 30, 44);
    CaptureOutcomeLog outcomes(active->getObjectID());
    f.capture(active, z);
    Command(f.playerOf(f.own), CMD_UNIT_MOVE2POS, waiting->getObjectID(), 32, 44, 1).executeCommand();
    Command(f.playerOf(f.own), CMD_UNIT_QUEUEORDER, waiting->getObjectID(),
            static_cast<Uint32>(UnitOrderType::Capture), z->getObjectID(), 0).executeCommand();
    require(active->getAttackMode() == CAPTURE && active->getTarget() == z && active->getOrderQueue().size() == 1
                && waiting->getOrderQueue().size() == 2
                && waiting->getOrderQueue()[1].type == UnitOrderType::Capture,
            f.label + ": active and waiting real Capture commands were not installed while empty");
    auto* defender = f.unit(f.enemy, Unit_Soldier, 39, 40);
    f.capture(defender, z);
    require(z->isGarrisoned() && z->getGarrisonHouse() == f.enemy,
            f.label + ": the defender did not enter before the capturers arrived");
    Command(f.playerOf(f.own), CMD_UNIT_QUEUEORDER, waiting->getObjectID(),
            static_cast<Uint32>(UnitOrderType::Capture), z->getObjectID(), 0).executeCommand();
    waiting->doIssueOrder(UnitOrder::on(UnitOrderType::Capture, z->getObjectID()), true);
    require(waiting->getOrderQueue().size() == 2 && waiting->getOrderQueue().front().type == UnitOrderType::Move,
            f.label + ": a new occupied-zone Capture was appended or replaced the existing move");
    f.game->updateGameState();
    require(active->getAttackMode() != CAPTURE && active->getTarget() != z && active->getOrderQueue().empty(),
            f.label + ": dispatched Capture survived another house entering the target");
    require(outcomes.occupiedEnds == 1, f.label + ": the native occupied-target cancellation lacks its unique terminal outcome");
    require(f.runUntil(20, [&] {
        require(z->getOwner() == f.enemy && z->getGarrisonHouse() == f.enemy,
                f.label + ": a stale order took the live occupied target");
        return waiting->getOrderQueue().empty();
    }), f.label + ": waiting Capture was not discarded when its move finished");
    require(waiting->getAttackMode() != CAPTURE && active->isActive() && waiting->isActive()
                && !hidden(active) && !hidden(waiting),
            f.label + ": a stale Capture hid or entered an attacking soldier");
    require(outcomes.occupiedEnds == 1, f.label + ": an already cancelled Capture reported another terminal outcome");
    record("occupied_capture_existing", "active Capture cancelled with one terminal outcome, waiting Capture discarded, new queued Capture refused after live occupation");
}

void checkOccupiedCaptureLegacy(bool red) {
    Fixture f(red ? "occupied red legacy arrival" : "occupied healthy legacy arrival");
    f.own->producedPower = f.enemy->producedPower = 10000;
    auto* z = f.zone(f.enemy, Structure_ZoneIndustrial, 40, 20, 1);
    auto* defender = f.unit(f.enemy, Unit_Soldier, 39, 20);
    f.capture(defender, z);
    require(f.runUntil(20, [&] { return z->getGarrisonSize() == 1; }), f.label + ": defender did not enter");
    if(red) z->setHealth(z->getMaxHealth() / 5);
    auto* walker = f.unit(f.own, Unit_Soldier, 39, 20);
    const Uint32 zoneID = z->getObjectID();
    const Uint32 walkerID = walker->getObjectID();
    require(z->isGarrisoned() && (!red || z->getHealthColor() == COLOR_RED),
            f.label + ": move-to-object was not issued against a live occupied target");
    Command(f.playerOf(f.own), CMD_UNIT_MOVE2OBJECT, walkerID, zoneID).executeCommand();
    require(walker->getTarget() == z && walker->getAttackMode() != CAPTURE,
            f.label + ": the real legacy-path move-to-object never started");
    f.game->updateGameState();
    // With the rule ON, hostile Follow is rejected before it can reach classic capture.
    // Waiting for that forbidden interior position would only expose this idle Soldier to fire.
    require(f.alive(walkerID) && walker->isActive() && walker->getTarget() != z
                && !walker->isMoving()
                && blockDistance(walker->getLocation(), z->getClosestPoint(walker->getLocation())) > 0.5_fix,
            f.label + ": the ON-rule hostile Follow was not cancelled outside the lot");
    require(f.game->getObjectManager().getObject(zoneID) == z && z->getOwner() == f.enemy
                && z->getGarrisonHouse() == f.enemy,
            f.label + ": rejected Follow changed the live occupied target");

    // Revoke permission on an existing occupied lot, as the rule-off continuation test does.
    // This enables the real classic walking route, while the city-zone fallback must still refuse it.
    auto& options = const_cast<SettingsClass::GameOptionsClass&>(f.game->getGameInitSettings().getGameOptions());
    options.garrisoningAndCapturing = false;
    require(!ZoneStructure::garrisonsEnabled() && z->isGarrisoned(),
            f.label + ": the OFF-rule legacy treatment lost its existing garrison");
    Command(f.playerOf(f.own), CMD_UNIT_MOVE2OBJECT, walkerID, zoneID).executeCommand();
    require(walker->getTarget() == z && walker->getAttackMode() != CAPTURE,
            f.label + ": the OFF-rule classic movement path never started");
    require(f.runUntil(15, [&] {
        require(f.game->getObjectManager().getObject(zoneID) == z && z->getOwner() == f.enemy,
                f.label + ": legacy arrival replaced or captured the zone");
        require(f.alive(walkerID), f.label + ": legacy arrival consumed its soldier");
        return !walker->isMoving()
            && blockDistance(walker->getLocation(), z->getClosestPoint(walker->getLocation())) <= 0.5_fix;
    }), f.label + ": the soldier never reached the legacy capture position");
    require(walker->isActive() && walker->getHealth() > 0 && z->getOwner() == f.enemy
                && z->getGarrisonHouse() == f.enemy,
            f.label + ": non-Capture arrival bypassed the zone entry path");
    record(red ? "occupied_capture_legacy_red" : "occupied_capture_legacy_healthy",
           "on_rule_follow_refused=1 off_rule_legacy_arrival=1; exact legacy tile reached without capture, "
           "replacement, lost occupation or consumed infantry");
}

void checkOccupiedCaptureHunt() {
    Fixture f("occupied AI Hunt", true, false, true);
    f.own->producedPower = f.enemy->producedPower = 10000;
    auto* z = f.zone(f.enemy, Structure_ZoneResidential, 40, 40);
    auto* defender = f.unit(f.enemy, Unit_Soldier, 39, 40);
    f.capture(defender, z);
    require(f.runUntil(20, [&] { return z->getGarrisonSize() == 1; }), f.label + ": defender did not enter");
    auto* hunter = f.unit(f.own, Unit_Trooper, 37, 40);
    const FixPoint health = z->getHealth();
    const auto removedBefore = f.own->getCombatReward(Unit_Trooper).hpRemovedMilli;
    Command(f.playerOf(f.own), CMD_UNIT_SETMODE, hunter->getObjectID(), HUNT).executeCommand();
    require(f.runUntil(20, [&] {
        require(z->getOwner() == f.enemy && z->getGarrisonHouse() == f.enemy
                    && hunter->getAttackMode() != CAPTURE && !hidden(hunter),
                f.label + ": Hunt/auto-capture bypassed the live foreign garrison");
        return hunter->getTarget() == z && z->getHealth() < health
            && f.own->getCombatReward(Unit_Trooper).hpRemovedMilli > removedBefore;
    }), f.label + ": the real AI Hunt path did not attack and damage the occupied target");
    Command(f.playerOf(f.own), CMD_UNIT_SETMODE, hunter->getObjectID(), STOP).executeCommand();
    record("occupied_capture_hunt", "AI Hunt targeted and damaged the occupied zone without becoming Capture or transferring ownership");
}

void checkOccupiedCaptureAlly() {
    Fixture f("occupied allied house");
    auto* z = f.zone(f.ally, Structure_ZoneResidential, 40, 20);
    auto* defender = f.unit(f.ally, Unit_Soldier, 39, 20);
    f.capture(defender, z);
    require(f.runUntil(20, [&] { return z->getGarrisonSize() == 1; }), f.label + ": allied defender did not enter");
    auto* visitor = f.unit(f.own, Unit_Soldier, 38, 20);
    require(z->heldAgainst(visitor) && !z->mayEnterGarrison(visitor),
            f.label + ": team equality incorrectly made another house's garrison shareable");
    require(captureByPlayer(f, {visitor}, z, false, false) == 0,
            f.label + ": the real cursor accepted another allied house's garrison");
    f.capture(visitor, z);
    z->transferOwnership(f.own);
    require(z->getOwner() == f.ally && z->getGarrisonHouse() == f.ally && hidden(defender)
                && visitor->getAttackMode() != CAPTURE && visitor->getOrderQueue().empty(),
            f.label + ": direct Capture or ownership transfer bypassed house identity");
    record("occupied_capture_ally", "same-team foreign-house occupancy refused by cursor, command, entry and ownership authority");
}

void checkOccupiedCaptureMixedFriendly() {
    Fixture f("occupied mixed friendly crew");
    f.own->producedPower = f.ally->producedPower = 10000;
    auto* target = f.zone(f.own, Structure_ZoneCommercial, 40, 20);
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
    // the density-2 target has exactly the two places this mixed crew fills.
    require(target->getGarrisonCapacity() == 2, f.label + ": the density-2 target does not hold the two-house crew");
    auto* source = f.zone(f.ally, Structure_ZoneIndustrial, 30, 20);
    auto* alliedCrew = f.unit(f.ally, Unit_Soldier, 29, 20);
    f.capture(alliedCrew, source);
    require(source->getGarrisonSize() == 1, f.label + ": allied source entry did not activate");
    startCapacityRelocation(*f.game, {source});
    require(f.runUntil(30, [&] { return target->getGarrisonSize() == 1 && hidden(alliedCrew); })
                && target->getOwner() == f.own && target->getGarrisonHouse() == f.ally,
            f.label + ": real allied relocation did not leave a friendly crew in the own building");
    auto* ownCrew = f.unit(f.own, Unit_Soldier, 39, 20);
    require(!target->heldAgainst(ownCrew) && captureByPlayer(f, {ownCrew}, target, false, true) == 1,
            f.label + ": own reinforcement was refused on the allied-crewed building");
    require(f.runUntil(20, [&] { return target->getGarrisonSize() == 2 && hidden(ownCrew); })
                && target->getGarrisonHouse() == f.ally && target->heldAgainst(alliedCrew),
            f.label + ": the mixed crew did not retain both houses and reject a foreign takeover");
    const int ownStructures = f.own->getNumStructures();
    const int allyStructures = f.ally->getNumStructures();
    target->transferOwnership(f.ally);
    require(target->getOwner() == f.own && target->getGarrisonSize() == 2
                && f.own->getNumStructures() == ownStructures && f.ally->getNumStructures() == allyStructures,
            f.label + ": ownership Capture ignored a later foreign occupant behind a matching first crew");
    record("occupied_capture_mixed_friendly",
           "ally_relocation=1 own_reinforcement=1 mixed_foreign_takeover_refused=1; both crew houses retained");
}

void checkCaptureOwnerChangedOutcomes() {
    Fixture f("capture ownership outcome");
    f.own->producedPower = f.enemy->producedPower = 10000;
    auto* enemyZone = f.zone(f.enemy, Structure_ZoneCommercial, 40, 40);
    auto* ownZone = f.zone(f.own, Structure_ZoneIndustrial, 40, 46);
    auto* unit = f.unit(f.own, Unit_Trooper, 30, 40);
    CaptureOutcomeLog outcomes(unit->getObjectID());
    f.capture(unit, enemyZone);
    require(unit->getAttackMode() == CAPTURE && unit->getTarget() == enemyZone,
            f.label + ": the old house's real Capture command was not installed");
    unit->deviate(f.enemy, NONE_ID);
    require(unit->getOwner() == f.enemy && unit->getTarget() == nullptr && outcomes.ownerEnds == 1
                && outcomes.oldOwners[0] == f.own->getHouseID(),
            f.label + ": native deviation did not report the old house's cancelled Capture");
    f.capture(unit, ownZone);
    require(unit->getAttackMode() == CAPTURE && unit->getTarget() == ownZone,
            f.label + ": the borrowing house's real Capture command was not installed");
    unit->quitDeviation();
    require(unit->getOwner() == f.own && unit->getTarget() == nullptr && outcomes.ownerEnds == 2
                && outcomes.oldOwners[1] == f.enemy->getHouseID(),
            f.label + ": native reversion did not report the borrowing house's cancelled Capture");
    record("capture_owner_changed", "real_capture_commands=2 native_ownership_changes=2 terminal_outcomes=2 old_house_binding=1");
}

void checkOccupiedZoneCombat(ATTACKMODE mode, bool ai) {
    const char* name = ai ? "occupied_combat_ai" : mode == HUNT ? "occupied_combat_hunt"
        : mode == AREAGUARD ? "occupied_combat_area_guard" : "occupied_combat_guard";
    const bool oldFog = gModOptions.fogOfWar;
    gModOptions.fogOfWar = true;
    Fixture f(name, true, false, ai);
    gModOptions.fogOfWar = oldFog;
    require(f.game->getGameInitSettings().getGameOptions().fogOfWar, f.label + ": real fog is disabled");
    require(f.own->placeStructure(NONE_ID, Structure_WindTrap, 8, 8, true, true)
                && f.enemy->placeStructure(NONE_ID, Structure_WindTrap, 54, 54, true, true),
            f.label + ": real power could not be supplied");
    auto* zone = f.zone(f.enemy, Structure_ZoneIndustrial, 40, 40, 3);
    require(f.enemy->placeStructure(NONE_ID, Structure_PoliceStation, 42, 42, true, true) != nullptr,
            f.label + ": the adjacent police station is missing");
    const auto soldier = [&](House* house, Coord at) {
        auto* unit = house->createUnit(Unit_Soldier, true);
        require(unit != nullptr, f.label + ": native Soldier creation failed");
        unit->deploy(at); // Normal deployment owns visibility; do not reveal the map or the object.
        require(unit->getWeaponRange() == 3, f.label + ": the default Soldier range is not three");
        return unit;
    };
    auto* defender = soldier(f.enemy, Coord(39, 40));
    const Uint32 defenderID = defender->getObjectID();
    f.capture(defender, zone);
    require(zone->getGarrisonSize() == 1 && hidden(defender), f.label + ": real garrison entry failed");
    const FixPoint zoneHealth = zone->getHealth();
    const auto attackReward = f.own->getCombatReward(Unit_Soldier);
    const auto defenceReward = f.enemy->getCombatReward(Unit_Soldier);
    const Uint32 shotsBefore = zone->garrisonShots_;
    std::array<Uint32, 3> armyIDs{};
    const int armySize = ai ? 3 : 1;
    UnitBase* first = nullptr;
    for(int i = 0; i < armySize; ++i) {
        auto* unit = soldier(f.own, Coord(ai ? 35 : 37, 40 + i));
        unit->doSetAttackMode(STOP); // Initial condition; the player widget/AI owns activation below.
        armyIDs[i] = unit->getObjectID();
        if(i == 0) first = unit;
    }
    require(!zone->mayEnterGarrison(first), f.label + ": occupied Capture was unexpectedly permitted");
    f.capture(first, zone);
    require(first->getAttackMode() != CAPTURE && first->getTarget() == nullptr,
            f.label + ": refused Capture installed a hidden Attack or Capture");
    bool responseObserved = false;
    QuantBot* bot = nullptr;
    if(ai) {
        auto* asset = f.own->createUnit(Unit_Harvester, true);
        require(asset != nullptr, f.label + ": the real AI worker asset could not be created");
        asset->deploy(Coord(37, 40));
        Command(f.playerOf(f.own), CMD_UNIT_SETMODE, asset->getObjectID(), STOP).executeCommand();
        const FixPoint assetHealth = asset->getHealth();
        bot = dynamic_cast<QuantBot*>(f.own->getPlayerList().front().get());
        require(bot != nullptr, f.label + ": no real QuantBot owns the army");
        for(int i = 0; i < armySize; ++i)
            Command(f.playerOf(f.own), CMD_UNIT_SETMODE, armyIDs[i], GUARD).executeCommand();
        bot->setRole(AIRole::Fighter);
        require(f.runUntil(5, [&] {
            if(asset->getHealth() >= assetHealth) return false;
            // The damage callback must order a response now, not wait for a later wave.
            for(int i = 0; i < armySize; ++i) {
                const auto* unit = dynamic_cast<const UnitBase*>(f.game->getObjectManager().getObject(armyIDs[i]));
                if(unit && unit->getTarget() == zone && unit->getAttackMode() != CAPTURE) responseObserved = true;
            }
            require(responseObserved, f.label + ": a real hidden-occupant hit sent no AI responder to its zone");
            return true;
        }), f.label + ": the real garrison never hit the AI's worker asset");
    } else {
        auto* panel = dynamic_cast<UnitInterface*>(selectUnits(f, {first}));
        require(panel != nullptr, f.label + ": the actual Soldier command panel is missing");
        TextButton* button = mode == HUNT ? &panel->huntButton
            : mode == AREAGUARD ? &panel->areaGuardButton : &panel->guardButton;
        require(button->isVisible() && button->isEnabled(), f.label + ": the real mode button is unavailable");
        const int before = queued(*f.game, CMD_UNIT_SETMODE);
        press(*button);
        require(queued(*f.game, CMD_UNIT_SETMODE) == before + 1, f.label + ": the mode widget queued no real command");
        require(f.runUntil(3, [&] { return first->getAttackMode() == mode; }),
                f.label + ": the real Guard/Hunt/Area Guard command did not take effect");
        if(mode == GUARD)
            require(first->isInWeaponRange(zone) && first->isInGuardRange(zone) && first->isInAttackRange(zone),
                    f.label + ": native Guard rejected the reachable three-tile structure edge");
    }
    bool armyTargeted = responseObserved;
    bool cooldownObserved = false;
    Uint32 lastShots = zone->garrisonShots_, lastShotCycle = NONE_ID;
    int reloadSamples = 0;
    const int reload = defender->getWeaponReloadTime();
    require(f.runUntil(ai ? 30 : 90, [&] {
        require(zone->getOwner() == f.enemy && zone->getGarrisonHouse() == f.enemy
                    && zone->getGarrisonSize() == 1 && hidden(defender)
                    && f.game->getObjectManager().getObject(defenderID) == defender,
                f.label + ": combat changed ownership, containment or the actual occupant");
        cooldownObserved = cooldownObserved || defender->primaryWeaponTimer > 0;
        if(zone->garrisonShots_ != lastShots) {
            require(zone->garrisonShots_ == lastShots + 1, f.label + ": one occupant emitted multiple shots in a tick");
            const Uint32 cycle = f.game->getGameCycleCount();
            if(lastShotCycle != NONE_ID) {
                const int elapsed = int(cycle - lastShotCycle);
                require(elapsed >= reload - 1 && (ai || elapsed <= reload + 1),
                        f.label + ": hidden Soldier reload did not follow the native weapon clock");
                ++reloadSamples;
            }
            lastShotCycle = cycle;
            lastShots = zone->garrisonShots_;
        }
        for(int i = 0; i < armySize; ++i) {
            const auto* unit = dynamic_cast<const UnitBase*>(f.game->getObjectManager().getObject(armyIDs[i]));
            if(!unit) continue;
            require(unit->getAttackMode() != CAPTURE && !hidden(unit),
                    f.label + ": automatic combat became Capture against the occupied target");
            armyTargeted = armyTargeted || unit->getTarget() == zone;
        }
        const auto& attack = f.own->getCombatReward(Unit_Soldier);
        const auto& defence = f.enemy->getCombatReward(Unit_Soldier);
        const bool both = armyTargeted && zone->getHealth() < zoneHealth
            && attack.hpRemovedMilli > attackReward.hpRemovedMilli
            && defence.hpRemovedMilli > defenceReward.hpRemovedMilli
            && zone->garrisonShots_ >= shotsBefore + 2 && cooldownObserved && reloadSamples > 0;
        return both && (ai || defence.kills > defenceReward.kills);
    }), f.label + ": real army attack and repeated credited counterfire/kill did not both occur");
    if(bot) require(!bot->switchedOff() && bot->initialMilitaryValue >= 0,
                    f.label + ": no live QuantBot pass ran during the army response");
    record(name, "industrial=1 police=1 fog=1 range=3 real_mode_or_ai=1 attack_damage=1 counter_damage=1 repeated_fire=1 native_reload=1 capture_refused=1");
}

void checkGarrisonBuildingFire(bool enabled, int targetItem, bool unitsFirst = false, bool west = false) {
    const std::string name = std::string("garrison_buildings_") + (enabled ? "on_" : "off_")
        + std::to_string(targetItem) + (unitsFirst ? "_units_first" : "") + (west ? "_west_edge" : "");
    const auto control = gModOptions;
    GameOptionsWindow rules(gModOptions);
    auto& button = rules.turretsFireOnBuildingsCheckbox;
    require(button.isVisible() && button.isEnabled()
            && button.getTooltipText().find("garrisons") != std::string::npos,
            name + ": Game Rules does not offer/explain building fire");
    if(button.isChecked() != enabled) press(button);
    press(rules.okbutton);
    require(rules.getGameOptions().turretsFireOnBuildings == enabled,
            name + ": the actual checkbox/OK did not choose the arm");
    gModOptions = rules.getGameOptions();
    Fixture f(name);
    gModOptions = control;
    require(f.game->getGameInitSettings().getGameOptions().turretsFireOnBuildings == enabled,
            name + ": the live game lost the chosen option");
    auto* host = f.zone(f.own, Structure_ZoneIndustrial, 30, 30, 3);
    auto* soldier = f.unit(f.own, Unit_Soldier, 29, 30, STOP);
    require(soldier->getWeaponRange() == 3, name + ": default city Soldier range changed");
    f.run(1);
    require(captureByPlayer(f, {soldier}, host) == 1
            && f.runUntil(5, [&] { return host->getGarrisonSize() == 1; }),
            name + ": real Capture widget/map click did not put the soldier inside");
    require(hidden(soldier), name + ": the shooter is not actually contained");

    const Coord at = west ? Coord(26, 30) : Coord(unitsFirst ? 33 : 34, 30);
    auto* target = f.enemy->placeStructure(NONE_ID, targetItem, at.x, at.y, true, true);
    auto* ownBuilding = f.own->placeStructure(NONE_ID, Structure_WindTrap, 30, 26, true, true);
    auto* allyBuilding = f.ally->placeStructure(NONE_ID, Structure_WindTrap, 30, 34, true, true);
    require(target && ownBuilding && allyBuilding, name + ": cannot place in-range building targets");
    const FixPoint targetHealth = target->getHealth();
    const FixPoint ownHealth = ownBuilding->getHealth(), allyHealth = allyBuilding->getHealth();
    const auto reward = f.own->getCombatReward(Unit_Soldier);
    const int shots = host->garrisonShots_;
    UnitBase* priority = unitsFirst ? f.unit(f.enemy, Unit_Harvester, 33, 33, STOP) : nullptr;
    const FixPoint unitHealth = priority ? priority->getHealth() : 0;
    if(enabled) {
        require(f.runUntil(10, [&] {
            return host->garrisonShots_ >= shots + 2
                && (priority ? priority->getHealth() < unitHealth : target->getHealth() < targetHealth);
        }), name + ": no repeated real projectile damage from the contained soldier");
        require(f.own->getCombatReward(Unit_Soldier).hpRemovedMilli > reward.hpRemovedMilli,
                name + ": building/unit damage was not credited to the actual occupant");
        if(priority) require(host->garrisonTargetID_ == priority->getObjectID()
                             && target->getHealth() == targetHealth,
                             name + ": the closer building took priority over the enemy unit");
    } else {
        f.run(10);
        require(host->garrisonShots_ == shots && target->getHealth() == targetHealth
                && f.own->getCombatReward(Unit_Soldier).hpRemovedMilli == reward.hpRemovedMilli,
                name + ": OFF still shot or damaged an enemy building");
    }
    require(ownBuilding->getHealth() == ownHealth && allyBuilding->getHealth() == allyHealth,
            name + ": a friendly/allied building was damaged");
    require(hidden(soldier) && host->getGarrisonSize() == 1 && target->getOwner() == f.enemy,
            name + ": shooting released the soldier or captured the target");
    if(enabled && !unitsFirst && !west && targetItem == Structure_WindTrap) {
        require(f.runUntil(2, [] { return bulletList.empty(); }),
                name + ": the real building volley did not finish before the unit arrived");
        const FixPoint beforeUnit = target->getHealth();
        const int beforeShots = host->garrisonShots_;
        auto* arriving = f.unit(f.enemy, Unit_Harvester, 33, 33, STOP);
        const FixPoint arrivingHealth = arriving->getHealth();
        require(f.runUntil(10, [&] {
            return host->garrisonShots_ > beforeShots && arriving->getHealth() < arrivingHealth;
        }), name + ": an arriving enemy unit did not receive the next real volley");
        require(host->garrisonTargetID_ == arriving->getObjectID() && target->getHealth() == beforeUnit,
                name + ": a cached building was not preempted by the arriving unit");
        record(name + "_arriving_unit", "unit_damage=1 cached_building_preempted=1");
    }
    const int fired = host->garrisonShots_ - shots;
    const int removed = (targetHealth - target->getHealth()).lround();
    auto* panel = selectZone(f, host);
    require(panel->evacuateButton.isVisible() && panel->evacuateButton.isEnabled(),
            name + ": the real Evacuate button is unavailable");
    const int queuedBefore = queued(*f.game, CMD_ZONE_EVACUATE);
    press(panel->evacuateButton);
    require(queued(*f.game, CMD_ZONE_EVACUATE) == queuedBefore + 1
            && f.runUntil(5, [&] { return !host->isGarrisoned(); })
            && !hidden(soldier) && soldier->isRespondable(),
            name + ": the real Evacuate button did not release the occupant");
    record(name, "shots=" + std::to_string(fired) + " building_hp_removed=" + std::to_string(removed)
           + " units_first=" + std::to_string(unitsFirst) + " real_capture_evacuation=1");
}

void checkOccupiedCaptureLock() {
    checkOccupiedCaptureHealth(false);
    checkOccupiedCaptureHealth(true);
    checkOccupiedCaptureExisting();
    checkCaptureOwnerChangedOutcomes();
    checkOccupiedCaptureLegacy(false);
    checkOccupiedCaptureLegacy(true);
    checkOccupiedCaptureHunt();
    checkOccupiedZoneCombat(GUARD, false);
    checkOccupiedZoneCombat(HUNT, false);
    checkOccupiedZoneCombat(AREAGUARD, false);
    checkOccupiedZoneCombat(GUARD, true);
    checkOccupiedCaptureAlly();
    checkOccupiedCaptureMixedFriendly();
    for(const bool enabled : {false, true}) {
        checkGarrisonBuildingFire(enabled, Structure_WindTrap);
        checkGarrisonBuildingFire(enabled, Structure_ZoneResidential);
    }
    checkGarrisonBuildingFire(true, Structure_WindTrap, true);
    checkGarrisonBuildingFire(true, Structure_WindTrap, false, true);
}
