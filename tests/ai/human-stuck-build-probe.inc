// Stuck builds are cancelled for people too (Stefan, 2026-11-29, asked whether stuck-build cancel should
// also apply to human build items: "after a while yes"; a game rule, no switch). Through the real game
// loop and command path: a human-only house's finished Silo that is never placed is held past the AI's
// AiCancelStuckBuild timeout and cancelled, refunded and reported on the ticker only once it has waited
// StuckBuild::kHumanTimeoutCycles (the wait survives a disk save); finished Wind Traps that the player
// places before the timeout are never cancelled, though their waits add up to more than it; and an AI
// house's finished building is left to its AI however long it waits. The runner checks the refund
// against the HUMAN_STUCK_BUILD line.
#include <structures/ConstructionYard.h>
#include <structures/StuckBuildPolicy.h>
#include <Command.h>
#include <FileClasses/TextManager.h>
#include <misc/format.h>

void runHumanStuckBuildProbe(std::unique_ptr<Game>& game) {
    using PreplaceProbe::advance;
    using PreplaceProbe::advanceUntil;
    auto require=[](bool ok,const std::string& why){if(!ok){SDL_Log("HUMAN_STUCK_BUILD_FAIL: %s",why.c_str());throw std::runtime_error(why);}};
    const Uint32 timeout=StuckBuild::kHumanTimeoutCycles;
    require(StuckBuild::kHumanTimeoutSeconds==3*StuckBuild::kAiTimeoutSeconds && timeout==MILLI2CYCLES(180000)
        && QuantBotConfig().force.aiCancelStuckBuildSeconds==StuckBuild::kAiTimeoutSeconds,
        "The human timeout is not three times the AI's");
    House* house=pLocalHouse;
    require(house!=nullptr && game->isCitySimEnabled(),"Probe needs the dunecity mod and a local house");
    require(!house->isAI() && !house->getPlayerList().empty() && std::all_of(house->getPlayerList().begin(),
        house->getPlayerList().end(),[](const auto& p){return dynamic_cast<HumanPlayer*>(p.get())!=nullptr;}),
        "The local house is not played by people alone");

    // Fixture: a clear patch of plain rock away from everything, the human's own yard in its corner.
    const int W=10,H=6,M=3;
    Coord origin=Coord::Invalid();
    for(int y=M;y+H+M<currentGameMap->getSizeY() && origin.isInvalid();++y)
        for(int x=M;x+W+M<currentGameMap->getSizeX() && origin.isInvalid();++x) {
            bool clear=true;
            for(int dy=-M;dy<H+M && clear;++dy)for(int dx=-M;dx<W+M && clear;++dx) {
                const Tile* tile=currentGameMap->getTile(x+dx,y+dy);
                clear=!tile->hasAGroundObject() && !tile->hasCityZone() && tile->getOwner()!=house->getHouseID();
            }
            if(clear)origin=Coord(x,y);
        }
    require(origin.isValid(),"No clear fixture area");
    for(int dy=0;dy<H;++dy)for(int dx=0;dx<W;++dx) {
        Tile* tile=currentGameMap->getTile(origin.x+dx,origin.y+dy);
        tile->setType(Terrain_Rock);tile->setRoad(false);tile->setOwner(NONE_ID);
    }
    auto at=[&](int dx,int dy){return Coord(origin.x+dx,origin.y+dy);};
    auto* yard=dynamic_cast<ConstructionYard*>(house->placeStructure(NONE_ID,Structure_ConstructionYard,origin.x,origin.y,true,true));
    require(yard!=nullptr,"Could not place the fixture yard");
    const Uint32 yardID=yard->getObjectID();
    for(Uint32 item:{Structure_WindTrap,Structure_Silo}) {
        auto& data=game->objectData.data[item][house->getHouseID()];
        data.enabled=true;data.builder=Structure_ConstructionYard;data.techLevel=1;data.upgradeLevel=0;
        data.prerequisiteStructuresSet.reset();
        data.buildtime=8;   // 120 cycles
    }
    yard->updateBuildList();
    require(yard->getBuildItem(Structure_WindTrap) && yard->getBuildItem(Structure_Silo),"Fixture items are not in the yard's list");
    // Exempt starting cash only, so the refund comes back whole whatever the silos can hold.
    house->storedCredits=0;house->cityCredits=0;house->startingCredits=40000;house->enforceCreditCeiling();
    auto order=[&](Uint32 item){
        game->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(),CMD_BUILDER_PRODUCEITEM,yardID,item,0u));
    };
    auto place=[&](Coord plot){
        game->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(),CMD_PLACE_STRUCTURE,yardID,
            static_cast<Uint32>(plot.x),static_cast<Uint32>(plot.y)));
    };
    // Runs until the finished building has waited `cycles` (its counted wait), failing on any cancel.
    auto waitHeld=[&](Uint32 item,Uint32 cycles,const char* why){
        const bool reached=advanceUntil(*game,int(timeout)+10,[&]{
            return yard->stuckPlacementWaitCycles>=cycles || !yard->isWaitingToPlace() || yard->getCurrentProducedItem()!=item;
        });
        require(reached && yard->stuckPlacementWaitCycles==cycles && yard->isWaitingToPlace()
            && yard->getCurrentProducedItem()==item,why);
    };

    // Unstuck: each finished Wind Trap the player places before the timeout is never cancelled, though
    // the two waits add up to more than it; the wait starts again with each building.
    order(Structure_WindTrap);order(Structure_WindTrap);
    require(advanceUntil(*game,600,[&]{return yard->isWaitingToPlace();}),"The first Wind Trap did not finish");
    const Uint32 firstDone=game->getGameCycleCount();
    waitHeld(Structure_WindTrap,timeout-10,"The first Wind Trap was cancelled before the timeout");
    const Coord firstPlot=at(2,0),secondPlot=at(4,0);
    place(firstPlot);
    require(advanceUntil(*game,10,[&]{return PreplaceProbe::structureAt(house,Structure_WindTrap,firstPlot)!=nullptr;}),
        "The player could not place the first Wind Trap");
    require(yard->stuckPlacementWaitCycles==0 && yard->getProductionQueueSize()==1,"Placing the Wind Trap did not end its wait");
    require(advanceUntil(*game,600,[&]{return yard->isWaitingToPlace();}),"The second Wind Trap did not finish");
    waitHeld(Structure_WindTrap,timeout-10,"The second Wind Trap was cancelled on the first one's wait");
    require(game->getGameCycleCount()-firstDone>timeout,"The two waits do not add up to the timeout");
    place(secondPlot);
    require(advanceUntil(*game,10,[&]{return PreplaceProbe::structureAt(house,Structure_WindTrap,secondPlot)!=nullptr;}),
        "The player could not place the second Wind Trap");
    require(yard->getProductionQueueSize()==0 && yard->stuckPlacementWaitCycles==0,"The placed Wind Traps left a wait");
    SDL_Log("HUMAN_STUCK_BUILD_UNSTUCK: house=%d yard=%u placed=2 waited_cycles=%u timeout_cycles=%u",
        house->getHouseID(),yardID,game->getGameCycleCount()-firstDone,timeout);

    // Stuck: a finished Silo nobody places, a Wind Trap queued behind it.
    order(Structure_Silo);order(Structure_WindTrap);
    require(advanceUntil(*game,600,[&]{return yard->isWaitingToPlace();}),"The Silo did not finish");
    require(yard->getCurrentProducedItem()==Structure_Silo && yard->getProductionQueueSize()==2
        && yard->stuckPlacementWaitCycles==1,"The finished Silo did not start its wait");
    const FixPoint price=yard->getProductionProgress();
    // Past the AI's timeout: a person is given three times as long.
    waitHeld(Structure_Silo,MILLI2CYCLES(Uint32(StuckBuild::kAiTimeoutSeconds)*1000)+1,"The Silo was cancelled on the AI's timeout");
    waitHeld(Structure_Silo,timeout/2,"The Silo was cancelled before the save");

    // A disk save carries the wait.
    const std::string path="human-stuck-build.sav";
    require(game->saveGame(path),"Cannot save the stuck-build fixture");
    const Uint32 savedCycle=game->getGameCycleCount();
    game.reset();currentGame=nullptr;pLocalPlayer=nullptr;pLocalHouse=nullptr;
    game=std::make_unique<Game>();currentGame=game.get();
    game->bReplay=true;game->initGame(GameInitSettings(path));game->bReplay=false;
    game->initializeGameLoop();game->bPause=false;
    require(game->getGameCycleCount()==savedCycle && pLocalHouse!=nullptr,"The save changed its cycle or lost the local house");
    house=pLocalHouse;
    yard=dynamic_cast<ConstructionYard*>(game->getObjectManager().getObject(yardID));
    require(yard && yard->getOwner()==house,"The save lost the fixture yard");
    require(yard->stuckPlacementWaitCycles==timeout/2 && yard->isWaitingToPlace() && yard->getCurrentProducedItem()==Structure_Silo
        && yard->getProductionQueueSize()==2 && yard->getProductionProgress()==price,"The save lost the Silo's wait");

    // A cycle before the timeout it is still held; on the timeout it is cancelled and refunded.
    waitHeld(Structure_Silo,timeout-1,"The Silo was cancelled before the timeout");
    const std::string message=fmt::sprintf(_("%s cancelled: stuck waiting to be placed"),resolveItemName(Structure_Silo));
    require(!PreplaceProbe::tickerHas(*game,message),"The cancel was announced early");
    const int creditsBefore=house->getCredits();
    advance(*game,1);
    require(!yard->isWaitingToPlace() && yard->getCurrentProducedItem()==Structure_WindTrap && yard->getProductionQueueSize()==1
        && yard->stuckPlacementWaitCycles==0,"The stuck Silo was not cancelled on the timeout");
    require(!yard->getBuildItem(Structure_Silo) || yard->getBuildItem(Structure_Silo)->num==0,"The Silo order was kept");
    require(house->getCredits()>creditsBefore,"The cancelled Silo was not refunded");
    require(PreplaceProbe::tickerHas(*game,message),"The player was not told: "+message);
    require(advanceUntil(*game,600,[&]{return yard->isWaitingToPlace();}),"The yard did not go on with its queue");
    SDL_Log("HUMAN_STUCK_BUILD_STUCK: house=%d yard=%u cancelled=%u price=%d next=%u message=\"%s\"",house->getHouseID(),yardID,
        unsigned(Structure_Silo),price.lround(),yard->getCurrentProducedItem(),message.c_str());

    // AI unchanged: an AI house's finished building waits for its AI however long, never cancelled here.
    ConstructionYard* aiYard=nullptr;
    for(auto* building:structureList)
        if(building->getItemID()==Structure_ConstructionYard && building->getOwner()->isAI() && !aiYard)
            aiYard=dynamic_cast<ConstructionYard*>(building);
    require(aiYard!=nullptr,"Missing an AI construction yard");
    while(aiYard->getProductionQueueSize())aiYard->doCancelItem(aiYard->getCurrentProducedItem());
    aiYard->upgrading=false;
    if(!aiYard->getBuildItem(Structure_Silo))aiYard->buildList.push_back(BuildItem(Structure_Silo,100));
    aiYard->doProduceItem(Structure_Silo,false);
    const FixPoint aiPrice=aiYard->getBuildItem(Structure_Silo)->price;
    aiYard->productionProgress=aiPrice;aiYard->setWaitingToPlace();
    require(aiYard->isWaitingToPlace(),"The AI fixture Silo is not finished");
    // The yard alone, so its AI does not place the Silo meanwhile.
    for(Uint32 i=0;i<timeout+10;++i)aiYard->update();
    require(aiYard->isWaitingToPlace() && aiYard->getCurrentProducedItem()==Structure_Silo && aiYard->getProductionQueueSize()==1
        && aiYard->getProductionProgress()==aiPrice && aiYard->stuckPlacementWaitCycles==0,"An AI house's finished building was cancelled");
    SDL_Log("HUMAN_STUCK_BUILD_AI: house=%d yard=%u held_cycles=%u",aiYard->getOwner()->getHouseID(),aiYard->getObjectID(),timeout+10);
    SDL_Log("HUMAN_STUCK_BUILD_PASS: house=%d timeout_s=%d ai_timeout_s=%d",house->getHouseID(),
        StuckBuild::kHumanTimeoutSeconds,StuckBuild::kAiTimeoutSeconds);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=human_stuck_build outcome=passed");
}
