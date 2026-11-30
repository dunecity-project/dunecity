// Real-engine continuation of the city whose overdue Palace consumed every yard decision.
// Disk saves intentionally rebuild strategic timers: restore the overdue condition explicitly,
// rather than letting a reset timer make the unfixed planner appear to pass.
void runStrategicSiteProbe(Game& game) {
    auto require=[](bool ok,const char* why) {
        if (!ok) { SDL_Log("STRATEGIC_SITE_FAIL: %s",why); throw std::runtime_error(why); }
    };
    auto* house=game.getHouse(HOUSE_ATREIDES);
    require(house && game.isCitySimEnabled(),"Siting fixture needs the saved Atreides city");
    QuantBot* bot=nullptr;
    for (const auto& player:house->getPlayerList())
        if (auto* candidate=dynamic_cast<QuantBot*>(player.get())) bot=candidate;
    require(bot && bot->gameMode==QuantBot::GameMode::Custom,"Siting fixture lost its Custom QuantBot");
    require(game.getGameCycleCount()==MILLI2CYCLES(35*60000),"Siting fixture is not at minute 35");
    SDL_Log("STRATEGIC_SITE_SETUP: site_guards=%d", int(bot->botConfig().strategicSiteGuards));
    require(house->getNumItems(Structure_HeavyFactory)>0 && house->getNumItems(Structure_LightFactory)>0,
        "Siting fixture lost the Palace prerequisites");

    // The physical no-site condition set up below has to last the six minutes. City planes
    // undo it: a plane's bombs, and in 1.0.877 its crash when it is shot down (a Death Hand
    // blast; 16 to 22 crashes in this fixture's six minutes, up to five buildings each), destroy
    // lots, and every destroyed lot is bare rock again. The legacy arm then found a Palace site
    // in its second minute, placed two Palaces and never starved. This test is about siting, so
    // both arms play without the two rules that make planes destroy buildings: nothing bombs,
    // and nothing is shot down over the city.
    {
        auto rules=game.getGameInitSettings().getGameOptions();
        rules.cityPlaneBombing=false;
        rules.cityPlaneDefence=false;
        game.gameInitSettings.setGameOptions(rules);
        require(!game.getGameInitSettings().getGameOptions().cityPlaneBombing
            && !game.getGameInitSettings().getGameOptions().cityPlaneDefence,
            "Siting fixture could not switch the city plane rules off");
    }

    // Road repair and priority zoning bypass Palace arbitration, so their incidental batches
    // can mask the legacy deadlock. Rocket Turret rules run ahead of the Palace and site a 1x1
    // emplacement wherever the military picture asks for one: once 396bc43eb's Trooper capture
    // reserve changed that picture, the legacy arm ordered four between its idle spells and
    // idled two minutes at most (1920ecf8 qualifier: five completions, four of them turrets).
    // Both arms retain every existing road, city lot and turret, and their real city growth,
    // but this bounded construction-siting fixture orders none of them.
    const Uint32 unrelated[] = {Structure_Road, Structure_ZoneResidential,
        Structure_ZoneCommercial, Structure_ZoneIndustrial, Structure_RocketTurret};
    for (Uint32 item : unrelated)
        game.objectData.data[item][house->getHouseID()].enabled=false;
    std::vector<BuilderBase*> yards;
    for (auto* structure:structureList)
        if (structure->getOwner()==house && structure->getItemID()==Structure_ConstructionYard)
            yards.push_back(static_cast<BuilderBase*>(structure));
    require(!yards.empty(),"Siting fixture has no yard");
    bool available=false;
    for (auto* yard:yards) {
        while (yard->getProductionQueueSize()) yard->doCancelItem(yard->getCurrentProducedItem());
        yard->upgrading=false;
        yard->updateBuildList();
        available|=yard->isAvailableToBuild(Structure_Palace);
        for (Uint32 item : unrelated)
            require(!yard->isAvailableToBuild(item),
                "Siting fixture did not exclude unrelated road, zoning and turret batches");
    }
    require(available,"Siting fixture cannot build a Palace for reasons other than siting");
    SDL_Log("STRATEGIC_SITE_FIXTURE: road_buildable=0 zone_buildable=0 rocket_turret_buildable=0 power=%d/%d",
        house->getProducedPower(),house->getPowerRequirement());
    bot->builderPlaceLocations.clear();
    bot->reservedStructures.clear();
    // A disk load rebuilds placement plans, so the historical map can regain a Palace site
    // before its overdue condition is restored. Make the *physical* no-site condition explicit:
    // Fragment only bare rock/slab rows. Never open mountain paths, alter spice or change roads'
    // underlying terrain; existing buildings and city lots are preserved too. The real placement
    // assertion below remains authoritative: an untouched Palace site must fail this setup.
    for (int y=0;y<currentGameMap->getSizeY();y+=3)
        for (int x=0;x<currentGameMap->getSizeX();++x) {
            auto* tile=currentGameMap->getTile(x,y);
            const int terrain=tile->getType();
            if ((terrain==Terrain_Rock || terrain==Terrain_Slab)
                && !tile->hasAStructure() && !tile->hasCityZone() && !tile->isRoad())
                tile->setType(Terrain_Sand);
        }
    for (const auto* yard:yards) {
        bot->planningBuilder=yard->getObjectID();
        bot->clearPlacementCache();
        require(bot->findPlaceLocation(Structure_Palace).isInvalid(),
            "Siting fixture unexpectedly has a Palace site; it would not reproduce starvation");
    }
    bot->planningBuilder=NONE_ID;
    bot->clearPlacementCache();
    std::vector<Uint32> yardIds;
    for (const auto* yard:yards) yardIds.push_back(yard->getObjectID());
    const Uint32 start=game.getGameCycleCount();
    bot->palaceEligibleSinceCycle=start-MILLI2CYCLES(120000);
    // Start at the real storage ceiling, not an unbounded starting-credit grant. A working
    // city must invest rather than keep its yards empty and throw away arriving tax income.
    house->startingCredits=0;
    house->storedCredits=house->getCapacity();
    house->cityCredits=0;
    auto built=[&]() {
        int total=0;
        for (int item=Structure_FirstID;item<=ItemID_LastID;++item)
            if (isStructure(item)) total+=house->getNumBuiltItems(item);
        return total;
    };
    const int before=built();
    const Uint32 minute=MILLI2CYCLES(60000);
    int cappedRun=0, longestCapped=0, idleRun=0, longestIdle=0;
    Uint32 idleSince=start, longestIdleCycles=0;
    bool sawOverdue=false;
    for (Uint32 cycle=0;cycle<6*minute;++cycle) {
        game.updateGameState();
        // Observe eligibility after real AI passes, not just the timer injected before tick one.
        sawOverdue|=cycle>=minute && bot->palaceEligibleSinceCycle!=std::numeric_limits<Uint32>::max()
            && game.getGameCycleCount()-bot->palaceEligibleSinceCycle>=Uint32(MILLI2CYCLES(45000));
        bool busy=false;
        for (const Uint32 id:yardIds)
            if (const auto* yard=dynamic_cast<const BuilderBase*>(game.getObjectManager().getObject(id)))
                busy|=yard->getProductionQueueSize()>0 || yard->isUpgrading();
        const Uint32 now=game.getGameCycleCount();
        if (busy) idleSince=now;
        else longestIdleCycles=std::max(longestIdleCycles,now-idleSince);
        if ((cycle+1)%minute) continue;
        const int completed=built();
        idleRun=busy ? 0 : int((now-idleSince)/minute);
        const bool capped=house->getCapacity()>0
            && int64_t(house->getCredits())*100>=int64_t(house->getCapacity())*99;
        cappedRun=capped ? cappedRun+1 : 0;
        longestCapped=std::max(longestCapped,cappedRun);
        SDL_Log("STRATEGIC_SITE_SAMPLE: minute=%u credits=%d capacity=%d completed=%d busy=%d capped_run=%d idle_run=%d idle_seconds=%u",
            (game.getGameCycleCount()-start)/minute,house->getCredits(),house->getCapacity(),
            completed-before,int(busy),cappedRun,idleRun,(now-idleSince)/MILLI2CYCLES(1000));
    }
    // Round only the final witness up: 2 minutes plus one tick already violates the bound.
    longestIdle=int((longestIdleCycles+minute-1)/minute);
    require(sawOverdue,"Siting probe never exercised the overdue Palace rule");
    // The yard-starvation symptom is checked first, so the legacy arm reports it even when it also completes
    // nothing (as it did once Launcher rockets aimed at building centres, protocol 255; Main, 2026-11-30).
    require(longestIdle<=2,"Unsiteable Palace kept every Construction Yard idle for over two minutes");
    require(built()>before,"Unsiteable Palace starved every other completed structure");
    require(longestCapped<=2,"Unsiteable Palace left credits at the storage cap for over two minutes");
    SDL_Log("STRATEGIC_SITE_PASS: completed=%d longest_idle=%d longest_capped=%d",built()-before,longestIdle,longestCapped);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=strategic_site outcome=passed");
}
