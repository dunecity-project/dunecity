// AI repair under fire (Stefan, 2026-11-29: "i think the ais are spending all their money building under turret
// fire and also repairing under fire"; Main: an unconditional AI rule, Rocket Turrets included). An AI house's
// structure hit within the last 5 s (StructureBase::kAiRepairHoldCycles) neither pays for nor gains repair; its
// repair stays switched on and resumes once it has gone 5 s without a hit. Human auto-repair is unchanged.
// Hits are real Rocket Turret impacts through Map::damage, the path every weapon takes. An AI and a human Wind Trap
// at 40% health take a hit every second for 6 s: StructureBase::update, driven for those two structures alone so
// each tick's charge is exact, leaves the AI one unpaid and unhealed on every tick while its repair stays on, and
// charges and heals the human one on every tick. After the last hit the AI one stays held until exactly 5 s have
// passed, then pays and heals. The last hit survives a disk save: after the reload the real game loop holds the
// AI structure until 5 s after that hit and then repairs it. The runner checks the REPAIR_UNDER_FIRE lines.
#include <structures/StructureBase.h>
#include <limits>

void runRepairUnderFireProbe(std::unique_ptr<Game>& game) {
    using PreplaceProbe::advanceUntil;
    using PreplaceProbe::totalCredits;
    auto require=[](bool ok,const std::string& why){if(!ok){SDL_Log("REPAIR_UNDER_FIRE_FAIL: %s",why.c_str());throw std::runtime_error(why);}};
    const Uint32 hold=StructureBase::kAiRepairHoldCycles;
    const Uint32 second=MILLI2CYCLES(1000);
    require(hold==MILLI2CYCLES(5000) && hold>4*second,"The hold is not 5 s");
    House* human=pLocalHouse;
    require(human!=nullptr && !human->isAI(),"The local house is not played by a person");
    House* ai=nullptr;
    for(int h=0;h<NUM_HOUSES && !ai;++h)
        if(House* house=game->getHouse(h); house && house!=human && house->isAI()) ai=house;
    require(ai!=nullptr,"Missing an AI house");

    // Fixture: a clear patch of plain rock away from everything, one Wind Trap per house, far enough apart that a
    // hit on one never reaches the other.
    const int W=16,H=4,M=3;
    Coord origin=Coord::Invalid();
    for(int y=M;y+H+M<currentGameMap->getSizeY() && origin.isInvalid();++y)
        for(int x=M;x+W+M<currentGameMap->getSizeX() && origin.isInvalid();++x) {
            bool clear=true;
            for(int dy=-M;dy<H+M && clear;++dy)for(int dx=-M;dx<W+M && clear;++dx) {
                const Tile* tile=currentGameMap->getTile(x+dx,y+dy);
                clear=!tile->hasAnObject() && !tile->hasCityZone()
                    && tile->getOwner()!=human->getHouseID() && tile->getOwner()!=ai->getHouseID();
            }
            if(clear)origin=Coord(x,y);
        }
    require(origin.isValid(),"No clear fixture area");
    for(int dy=0;dy<H;++dy)for(int dx=0;dx<W;++dx) {
        Tile* tile=currentGameMap->getTile(origin.x+dx,origin.y+dy);
        tile->setType(Terrain_Rock);tile->setRoad(false);tile->setOwner(NONE_ID);
    }
    auto place=[&](House* house,int dx){
        auto* s=house->placeStructure(NONE_ID,Structure_WindTrap,origin.x+dx,origin.y+1,true,true);
        require(s!=nullptr,"Could not place a fixture Wind Trap");
        // Fixture only: no power or foundation decay, so every health change below is a hit or a repair.
        s->powerDamageTimer=std::numeric_limits<int>::max()/2;s->foundationDegrades=false;
        s->setHealth(FixPoint(s->getMaxHealth()*2/5));
        return s;
    };
    StructureBase* aiTrap=place(ai,1);
    StructureBase* humanTrap=place(human,W-3);
    const Uint32 aiID=aiTrap->getObjectID(),humanID=humanTrap->getObjectID();
    require(!aiTrap->isRepairing() && !humanTrap->isRepairing(),"A fixture Wind Trap started out repairing");
    human->setAutoRepairEnabled(true);
    for(House* house:{ai,human}){house->storedCredits=0;house->cityCredits=0;house->startingCredits=40000;house->enforceCreditCeiling();}
    const int damage=4;
    // A real Rocket Turret impact on the structure's centre from the other house.
    auto hit=[&](StructureBase* s,House* by){
        const Coord centre=s->getLocation()*TILESIZE+s->getStructureSize()*TILESIZE/2;
        const FixPoint before=s->getHealth();
        currentGameMap->damage(NONE_ID,by,centre,Bullet_TurretRocket,FixPoint(damage),TILESIZE/2,false,false);
        require(s->getHealth()<before && s->getLastDamageCycle()==game->getGameCycleCount(),"A Rocket Turret hit did not land");
    };
    struct Tick{FixPoint healed,paid;};
    // StructureBase::update for one structure at the current cycle: what it healed and what its house paid.
    auto update=[&](StructureBase* s){
        const FixPoint health=s->getHealth(),credits=totalCredits(s->getOwner());
        s->update();
        return Tick{s->getHealth()-health,credits-totalCredits(s->getOwner())};
    };
    auto nextCycle=[&]{++game->gameCycleCount;};

    // Under fire: a hit every second for 6 s.
    int aiHeld=0,humanCharged=0,hits=0;
    FixPoint humanPaid=0,humanHealed=0;
    Uint32 lastHit=0;
    for(Uint32 t=0;t<6*second;++t) {
        if(t%second==0){hit(aiTrap,human);hit(humanTrap,ai);lastHit=game->getGameCycleCount();++hits;}
        const Tick a=update(aiTrap),h=update(humanTrap);
        require(aiTrap->isRepairing(),"The AI structure's repair is not on under fire");
        require(a.healed==0 && a.paid==0,"An AI structure hit in the last 5 s was repaired or charged");
        require(aiTrap->isRepairHeldUnderFire(),"The AI structure's repair was not held under fire");
        ++aiHeld;
        require(humanTrap->isRepairing() && !humanTrap->isRepairHeldUnderFire() && h.healed>0 && h.paid>0,
            "Human auto-repair under fire changed");
        ++humanCharged;humanPaid+=h.paid;humanHealed+=h.healed;
        nextCycle();
    }
    require(humanTrap->getHealth()<humanTrap->getMaxHealth(),"The human structure reached full health; the fixture is too weak");
    SDL_Log("REPAIR_UNDER_FIRE_AI: house=%d object=%u hits=%d held_ticks=%d paid=0 healed=0 repairing=1",
        ai->getHouseID(),aiID,hits,aiHeld);
    SDL_Log("REPAIR_UNDER_FIRE_HUMAN: house=%d object=%u hits=%d charged_ticks=%d paid=%.2f healed=%.2f auto_repair=1",
        human->getHouseID(),humanID,hits,humanCharged,humanPaid.toDouble(),humanHealed.toDouble());

    // No more hits: held until exactly 5 s after the last one, then paid and healed.
    while(game->getGameCycleCount()-lastHit<hold) {
        const Tick a=update(aiTrap);
        require(aiTrap->isRepairing() && a.healed==0 && a.paid==0,"The AI structure was repaired before 5 s without a hit");
        nextCycle();
    }
    const Uint32 resumed=game->getGameCycleCount();
    const Tick first=update(aiTrap);
    require(aiTrap->isRepairing() && !aiTrap->isRepairHeldUnderFire() && first.healed>0 && first.paid>0,
        "The AI structure's repair did not resume 5 s after the last hit");
    nextCycle();
    SDL_Log("REPAIR_UNDER_FIRE_RESUME: house=%d object=%u resumed_after_cycles=%u hold_cycles=%u paid=%.3f healed=%.3f",
        ai->getHouseID(),aiID,resumed-lastHit,hold,first.paid.toDouble(),first.healed.toDouble());

    // A disk save carries the last hit: hit both again, save, reload, and let the real game loop run.
    hit(aiTrap,human);hit(humanTrap,ai);
    const Uint32 savedHit=game->getGameCycleCount();
    const FixPoint aiHealth=aiTrap->getHealth();
    const std::string path="repair-under-fire.sav";
    require(game->saveGame(path),"Cannot save the repair-under-fire fixture");
    game.reset();currentGame=nullptr;pLocalPlayer=nullptr;pLocalHouse=nullptr;
    game=std::make_unique<Game>();currentGame=game.get();
    game->bReplay=true;game->initGame(GameInitSettings(path));game->bReplay=false;
    game->initializeGameLoop();game->bPause=false;
    require(game->getGameCycleCount()==savedHit,"The save changed its cycle");
    aiTrap=dynamic_cast<StructureBase*>(game->getObjectManager().getObject(aiID));
    humanTrap=dynamic_cast<StructureBase*>(game->getObjectManager().getObject(humanID));
    require(aiTrap && humanTrap && aiTrap->getOwner()->isAI() && !humanTrap->getOwner()->isAI(),"The save lost a fixture Wind Trap");
    require(aiTrap->getLastDamageCycle()==savedHit && humanTrap->getLastDamageCycle()==savedHit,"The save lost the last hits");
    require(aiTrap->isRepairing() && aiTrap->isRepairHeldUnderFire() && aiTrap->getHealth()==aiHealth,
        "The reloaded AI structure is not held");
    // The real game loop: no repair for 5 s after the hit, then repair.
    int loopHeld=0;
    while(game->getGameCycleCount()-savedHit<hold) {
        const FixPoint health=aiTrap->getHealth();
        game->updateGameState();
        require(game->getObjectManager().getObject(aiID)==aiTrap && aiTrap->isRepairing() && aiTrap->getHealth()<=health,
            "The game loop repaired the reloaded AI structure within 5 s of its last hit");
        ++loopHeld;
    }
    require(aiTrap->getLastDamageCycle()==savedHit,"The AI fixture was hit again in the game loop");
    const FixPoint beforeResume=aiTrap->getHealth();
    require(advanceUntil(*game,int(second),[&]{return aiTrap->getHealth()>beforeResume;}),
        "The game loop did not resume the AI structure's repair after 5 s without a hit");
    SDL_Log("REPAIR_UNDER_FIRE_SAVE: house=%d object=%u last_hit=%u loop_held_cycles=%u resumed_cycle=%u",
        aiTrap->getOwner()->getHouseID(),aiID,savedHit,unsigned(loopHeld),game->getGameCycleCount());
    SDL_Log("REPAIR_UNDER_FIRE_PASS: ai_house=%d human_house=%d hold_cycles=%u",aiTrap->getOwner()->getHouseID(),
        humanTrap->getOwner()->getHouseID(),hold);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=repair_under_fire outcome=passed");
}
