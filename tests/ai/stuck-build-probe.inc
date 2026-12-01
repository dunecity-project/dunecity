// AiCancelStuckBuild (Stefan, 2026-11-29: "if a building is stuck on waiting for too long, cancel it"),
// through the real build pass. A finished Stadium with no legal site anywhere (every free tile turned
// to mountain) and a Wind Trap queued behind it. Switch off: the yard holds the Stadium for good, as
// before (the wait is only counted). Switch on: once it has waited AiCancelStuckBuildSeconds it is
// cancelled through the player's cancel, refunded in full, and the Wind Trap goes into production.
// The wait is network checkpoint state: a spectator checkpoint restores it exactly, and a disk save
// starts it again on every peer alike (no save layout change).
void runStuckBuildProbe(std::unique_ptr<Game>& game) {
    auto require=[](bool ok,const char* why){if(!ok){SDL_Log("STUCK_BUILD_FAIL: %s",why);throw std::runtime_error(why);}};
    require(game->isCitySimEnabled(),"Run the stuck-build fixture with the Dune City mod");
    const Uint32 item=Structure_Stadium,next=Structure_WindTrap;
    QuantBot* bot=nullptr;BuilderBase* yard=nullptr;
    for(auto* building:structureList) if(building->getItemID()==Structure_ConstructionYard && !yard)
        for(const auto& player:building->getOwner()->getPlayerList())
            if(auto* candidate=dynamic_cast<QuantBot*>(player.get())) {
                bot=candidate;yard=dynamic_cast<BuilderBase*>(building);break;
            }
    require(bot && yard,"Missing QuantBot construction yard");
    const Uint32 yardID=yard->getObjectID();
    House* house=const_cast<House*>(bot->getHouse());
    while(yard->getProductionQueueSize())yard->doCancelItem(yard->getCurrentProducedItem());
    yard->upgrading=false;
    if(!yard->getBuildItem(item))yard->buildList.push_back(BuildItem(item,3000));
    if(!yard->getBuildItem(next))yard->buildList.push_back(BuildItem(next,300));
    house->addCredits(10000);
    yard->doProduceItem(item,false);
    yard->doProduceItem(next,false);
    require(yard->getCurrentProducedItem()==item && yard->getProductionQueueSize()==2,"Fixture orders did not queue");
    const FixPoint price=yard->getBuildItem(item)->price;
    yard->productionProgress=price;
    // Paid from exempt starting cash: the refund comes back whole whatever the silos can hold.
    yard->productionProgressFromStartingCredits=price;
    yard->setWaitingToPlace();
    require(yard->isWaitingToPlace(),"Fixture Stadium is not finished");

    // No legal site anywhere, threatened or not.
    for(int y=0;y<currentGameMap->getSizeY();++y)for(int x=0;x<currentGameMap->getSizeX();++x) {
        auto* tile=currentGameMap->getTile(x,y);
        if(!tile->hasAGroundObject())tile->setType(Terrain_Mountain);
    }
    bot->planningBuilder=yardID;bot->clearPlacementCache();
    require(bot->findPlaceLocation(item).isInvalid(),"Fixture has a Stadium site");
    bot->placementToleratesThreat=true;
    require(bot->findPlaceLocation(item).isInvalid(),"Fixture has a threatened Stadium site");
    bot->placementToleratesThreat=false;
    bot->planningBuilder=NONE_ID;

    auto config=std::make_shared<QuantBotConfig>(bot->botConfig());
    config->force.aiCancelStuckBuild=false;
    config->force.aiCancelStuckBuildSeconds=60;
    bot->configOverride=config;
    const Uint32 timeout=MILLI2CYCLES(60000);
    require(bot->stuckBuildTimeout()==timeout,"AiCancelStuckBuildSeconds=60 is not a minute of cycles");
    auto stillHeld=[&](const char* why) {
        require(yard->isWaitingToPlace() && yard->getCurrentProducedItem()==item
            && yard->getProductionQueueSize()==2 && yard->getProductionProgress()==price,why);
    };

    // Off: the wait is dated and counted, and the Stadium is held for good, as before the switch.
    Uint32 now=game->getGameCycleCount();
    bot->build(0);
    auto stuck=bot->stuckBuilds.find(yardID);
    require(stuck!=bot->stuckBuilds.end() && stuck->second.item==item && stuck->second.since==now
        && !stuck->second.reported,"The finished Stadium did not start its wait");
    stuck->second.since=now-10*timeout;
    bot->heldWithoutSiteSince[yardID]=now-10*timeout;
    bot->build(0);
    stillHeld("Switch off: the stuck Stadium was not held as before");
    stuck=bot->stuckBuilds.find(yardID);
    require(stuck!=bot->stuckBuilds.end() && stuck->second.reported,"Switch off: the stuck Stadium was not counted");
    SDL_Log("STUCK_BUILD_OFF: yard=%u item=%u held_cycles=%u",yardID,item,now-stuck->second.since);

    // On: a fresh wait is not cancelled before the timeout.
    config->force.aiCancelStuckBuild=true;
    bot->stuckBuilds.clear();bot->heldWithoutSiteSince.clear();
    bot->build(0);
    stillHeld("Switch on: a fresh wait was cancelled");
    stuck=bot->stuckBuilds.find(yardID);
    require(stuck!=bot->stuckBuilds.end() && stuck->second.since==now,"Switch on: the wait did not start");
    stuck->second.since=now-(timeout-1);
    // A spectator checkpoint carries the wait exactly.
    const auto checkpoint=game->saveObserverRuntime();
    bot->stuckBuilds.clear();
    game->loadObserverRuntime(checkpoint);
    stuck=bot->stuckBuilds.find(yardID);
    require(bot->stuckBuilds.size()==1 && stuck!=bot->stuckBuilds.end() && stuck->second.item==item
        && stuck->second.since==now-(timeout-1) && !stuck->second.reported,"A spectator checkpoint lost the wait");
    bot->build(0);
    stillHeld("Switch on: cancelled a cycle before the timeout");

    // A disk save starts the wait again: the Stadium is held a further minute after the load.
    const std::string path="stuck-build.sav";
    require(game->saveGame(path),"Cannot save the stuck-build fixture");
    game.reset();currentGame=nullptr;pLocalPlayer=nullptr;pLocalHouse=nullptr;
    game=std::make_unique<Game>();currentGame=game.get();
    game->bReplay=true;game->initGame(GameInitSettings(path));game->bReplay=false;
    game->initializeGameLoop();game->bPause=false;
    require(game->getGameCycleCount()==now,"The save changed its cycle");
    yard=dynamic_cast<BuilderBase*>(game->getObjectManager().getObject(yardID));
    require(yard && yard->getItemID()==Structure_ConstructionYard,"The save lost the stuck yard");
    bot=nullptr;
    for(const auto& player:yard->getOwner()->getPlayerList())
        if(auto* candidate=dynamic_cast<QuantBot*>(player.get())) bot=candidate;
    require(bot,"The save lost the yard's QuantBot");
    house=const_cast<House*>(bot->getHouse());
    bot->configOverride=config;
    require(bot->stuckBuilds.empty(),"A disk load kept the wait");
    stillHeld("The save lost the finished Stadium or its queue");
    bot->build(0);
    stillHeld("Cancelled on the old wait after a disk load");
    stuck=bot->stuckBuilds.find(yardID);
    require(stuck!=bot->stuckBuilds.end() && stuck->second.since==now,"The wait did not start again after the load");

    // At the timeout: cancelled through the player's cancel, refunded, and the yard goes on.
    stuck->second.since=now-timeout;
    const int creditsBefore=house->getCredits(),refund=price.lround();
    bot->build(0);
    require(!yard->isWaitingToPlace() && yard->getCurrentProducedItem()==next && yard->getProductionQueueSize()==1,
        "Switch on: the stuck Stadium still blocks its yard");
    require(house->getCredits()>=creditsBefore+refund,"Switch on: the cancelled Stadium was not refunded");
    require(!bot->stuckBuilds.count(yardID) && !bot->heldWithoutSiteSince.count(yardID)
        && !bot->reservedStructures.count(yardID) && bot->builderPlaceLocations[yardID].empty(),
        "Switch on: the cancel left the Stadium's wait or site plans");
    bot->build(0);
    require(yard->getCurrentProducedItem()==next && !yard->isWaitingToPlace(),"The yard did not go on with its queue");
    SDL_Log("STUCK_BUILD_PASS: house=%d yard=%u cancelled=%u refund=%d credits=%d->%d next=%u",house->getHouseID(),
        yardID,item,refund,creditsBefore,house->getCredits(),yard->getCurrentProducedItem());
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=stuck_build outcome=passed");
}
