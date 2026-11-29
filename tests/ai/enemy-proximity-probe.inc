// Building next to enemy buildings (Stefan, 2026-11-29: "penalise a little like pollution for building near enemy
// buildings. but you can build next to enemy buildings see the save noman. they dont build near each other but
// turrets cant target buildings anyway so they should be fine to"). Enemy Rocket Turret range, every AI, no switch
// (Stefan, 2026-11-29, replacing 245: "ok so don't build buildings in range of enemy rocket turrets. apart from
// rocket turrets. you can build rocket turrets offensively - our creeping maginot line"). EnemyProximitySoftPenalty
// (QuantBot switch, default off) adds the proximity penalty. TacticalSafetyPolicy.h and QuantBot::buildingSiteDanger
// have the rules.
//
// A Residential zone site next to an enemy Wind Trap is the only site the search can take (danger elsewhere comes
// from other enemy fire, which every AI keeps):
//  1. ON and OFF score that site exactly the penalty for touching an enemy building apart (no turrets yet).
//  2. Two enemy Rocket Turrets with the site inside their range: refused, switch OFF and ON, match rule Turrets
//     Can Fire On Buildings off and on, although the turrets add no site danger. A Rocket Turret may not stand
//     where both reach (Stefan: "but place rocket turrets only where you can only be hit by one enemy rocket
//     turret, not more than one").
//  3. Two enemy Gun Turrets covering the site: heavy fire, refused, as before 245.
//  4. Two enemy Rocket Turrets whose stamp covers the site but whose range does not reach it: taken (before 245
//     their heavy fire refused it).
//  5. A stale tactical picture, taken with two enemy Tanks and no turrets, then the outside-range turrets appear
//     before the next refresh: OFF and ON still count the Tanks' fire in full.
//  6. The real yard path, switch OFF, turrets firing on buildings (the Dune City default): a finished zone planned
//     on the site inside Rocket Turret range is not placed there; a finished Rocket Turret planned on a buildable
//     tile both enemy turrets reach is not placed there, and once one of them is gone it is placed on that tile,
//     where a zone or Gun Turret is still banned; with only the outside-range turrets the zone is placed on the site.
void runEnemyProximityProbe(Game& game) {
    auto require=[](bool ok,const char* why){if(!ok){SDL_Log("ENEMY_PROXIMITY_FAIL: %s",why);throw std::runtime_error(why);}};
    require(game.isCitySimEnabled(),"Run the enemy-proximity fixture with the Dune City mod");
    QuantBot* bot=nullptr;BuilderBase* yard=nullptr;
    for(auto* building:structureList) if(building->getItemID()==Structure_ConstructionYard && !yard)
        for(const auto& player:building->getOwner()->getPlayerList())
            if(auto* candidate=dynamic_cast<QuantBot*>(player.get())) {
                bot=candidate;yard=dynamic_cast<BuilderBase*>(building);break;
            }
    require(bot && yard,"Missing QuantBot construction yard");
    House* enemy=nullptr;
    for(int h=0;h<NUM_HOUSES && !enemy;++h) {
        House* house=game.getHouse(h);
        if(house && house!=bot->getHouse() && house->getTeamID()!=bot->getHouse()->getTeamID()) enemy=house;
    }
    require(enemy,"Fixture has no enemy house");
    auto* house=const_cast<House*>(bot->getHouse());
    const int team=house->getTeamID();
    auto& rules=const_cast<SettingsClass::GameOptionsClass&>(game.getGameInitSettings().getGameOptions());
    rules.turretsFireOnBuildings=false;
    const int width=currentGameMap->getSizeX(),height=currentGameMap->getSizeY();
    const Uint32 item=Structure_ZoneResidential;
    const Coord span=getStructureSize(item);
    require(TacticalSafetyPolicy::enemyProximityPenalty(1)==100 && TacticalSafetyPolicy::enemyProximityPenalty(5)==20
        && TacticalSafetyPolicy::enemyProximityPenalty(6)==0,"Penalty is not 20 a tile within 5 tiles");

    auto setSwitch=[&](bool on){
        auto config=std::make_shared<QuantBotConfig>(bot->botConfig());
        config->force.enemyProximitySoftPenalty=on;
        bot->configOverride=config;
    };
    // A fixed tactical picture for this cycle: refreshTacticalDanger() does not run again until refresh().
    std::vector<int> other;   // danger from enemy fire other than the fixture's turrets, kept outside the site
    Coord site=Coord::Invalid();
    auto refresh=[&]{
        bot->dangerUpdated=std::numeric_limits<Uint32>::max();
        bot->refreshTacticalDanger();
        bot->dangerUpdated=game.getGameCycleCount();
        if(other.size()==bot->tacticalDanger.size())
            for(size_t i=0;i<other.size();++i) bot->tacticalDanger[i]+=other[i];
        bot->factoryEnemyClearanceStale=true;
        bot->lossDanger.assign(bot->tacticalDanger.size(),0);
        bot->recentStructureLosses.clear();
        bot->clearPlacementCache();
    };
    // Heavy non-turret fire everywhere but one footprint: the search has that single candidate.
    auto mask=[&](Coord open){
        other.assign(size_t(width)*height,2*TacticalSafetyPolicy::kLightFire);
        for(int dy=0;dy<span.y;++dy) for(int dx=0;dx<span.x;++dx) other[(open.y+dy)*width+open.x+dx]=0;
        refresh();
    };
    auto search=[&](bool on,int* score){
        setSwitch(on);
        bot->clearPlacementCache();
        const Coord found=bot->findPlaceLocation(item);
        if(score) {
            const std::string details=bot->placementScoreDetails[item].json();
            const auto at=details.find("\"score\":");
            *score=at==std::string::npos ? std::numeric_limits<int>::min() : std::atoi(details.c_str()+at+8);
        }
        return found;
    };
    auto free2x2=[&](Coord at,Uint32 what){
        const Coord size=getStructureSize(what);
        if(at.x<0 || at.y<0 || at.x+size.x>width || at.y+size.y>height) return false;
        if(!currentGameMap->okayToPlaceStructure(at.x,at.y,size.x,size.y,false,nullptr,false,what)) return false;
        for(int dy=0;dy<size.y;++dy) for(int dx=0;dx<size.x;++dx)   // placing clears a road
            if(currentGameMap->getTile(at.x+dx,at.y+dy)->isRoad()) return false;
        return true;
    };
    auto sell=[](StructureBase* s){ s->selling_=true; s->destroy(); };
    bot->planningBuilder=yard->getObjectID();

    // 1. A legal zone site with an enemy Wind Trap touching it (Chebyshev 1). The search's own sites are
    //    tried in its order of preference: each tried site is put under other enemy fire, so the next
    //    search answers the next site. Every Wind Trap position touching the site is tried.
    const Coord trap=getStructureSize(Structure_WindTrap);
    StructureBase* wind=nullptr;
    int offScore=0,onScore=0,tried=0,corners=0,offRefused=0,onRefused=0;
    std::vector<Coord> blocked;
    auto block=[&]{
        other.assign(size_t(width)*height,0);
        for(const Coord b:blocked)
            for(int dy=0;dy<span.y;++dy) for(int dx=0;dx<span.x;++dx)
                other[(b.y+dy)*width+b.x+dx]=2*TacticalSafetyPolicy::kLightFire;
        refresh();
    };
    for(int attempt=0;attempt<60 && site.isInvalid();++attempt) {
        block();
        const Coord candidate=search(false,nullptr);
        if(candidate.isInvalid()) break;
        blocked.push_back(candidate);
        mask(candidate);
        if(search(false,nullptr)!=candidate) continue;   // legal only beside another site
        ++tried;
        std::vector<Coord> around;
        for(int y=candidate.y-trap.y;y<=candidate.y+span.y;++y)
            for(int x=candidate.x-trap.x;x<=candidate.x+span.x;++x)
                if(CityPlacementPolicy::footprintDistance(x,y,trap.x,trap.y,candidate.x,candidate.y,span.x,span.y)==1)
                    around.push_back(Coord(x,y));
        for(const Coord corner:around) {
            if(!free2x2(corner,Structure_WindTrap)) continue;
            ++corners;
            StructureBase* placed=enemy->placeStructure(NONE_ID,Structure_WindTrap,corner.x,corner.y,false,true);
            if(!placed) continue;
            placed->setVisible(team,true);
            refresh();
            const Coord offAt=search(false,&offScore);
            const std::string offDetails=bot->placementScoreDetails[item].json();
            const Coord onAt=search(true,&onScore);
            const bool offTook=offAt==candidate, onTook=onAt==candidate;
            if(!offTook || !onTook) {
                if(offRefused+onRefused==0)
                    SDL_Log("ENEMY_PROXIMITY_REFUSED: site=(%d,%d) trap=(%d,%d) off=(%d,%d) on=(%d,%d) off_details=%s on_details=%s",
                        candidate.x,candidate.y,corner.x,corner.y,offAt.x,offAt.y,onAt.x,onAt.y,offDetails.c_str(),
                        bot->placementScoreDetails[item].json().c_str());
                offRefused+=!offTook; onRefused+=!onTook; sell(placed); refresh(); continue;
            }
            wind=placed; site=candidate; break;
        }
    }
    SDL_Log("ENEMY_PROXIMITY_FIXTURE: sites=%d legal_alone=%d free_touching=%d off_refused=%d on_refused=%d site=(%d,%d)",
        int(blocked.size()),tried,corners,offRefused,onRefused,site.x,site.y);
    require(site.isValid() && wind,"No legal zone site takes a touching enemy Wind Trap");
    auto touching=[&](Coord at){
        return CityPlacementPolicy::footprintDistance(at.x,at.y,span.x,span.y,wind->getLocation().x,wind->getLocation().y,
            trap.x,trap.y)==1;
    };
    require(touching(site),"Fixture site does not touch the enemy Wind Trap");
    require(offScore-onScore==TacticalSafetyPolicy::enemyProximityPenalty(1),
        "ON and OFF do not differ by the penalty for touching an enemy building");
    SDL_Log("ENEMY_PROXIMITY_SCORE: site=(%d,%d) tried=%d off_score=%d on_score=%d",site.x,site.y,tried,offScore,onScore);

    // 2. Two enemy Rocket Turrets with the site inside their range.
    const Coord one=getStructureSize(Structure_RocketTurret);
    const int rocketRange=game.objectData.data[Structure_RocketTurret][enemy->getHouseID()].weaponrange;
    auto closest=[&](Coord at){ return Coord(std::clamp(at.x,site.x,site.x+span.x-1),std::clamp(at.y,site.y,site.y+span.y-1)); };
    auto reachesSite=[&](Coord at){ return blockDistance(at,closest(at))<=rocketRange; };
    // Enemy turrets of `what` on tiles `fits` accepts, footprint distance 2..maxRadius from the site, nearest first.
    auto placeTurrets=[&](Uint32 what,int maxRadius,auto fits){
        std::vector<StructureBase*> placedTurrets;
        for(int radius=2;radius<=maxRadius && placedTurrets.size()<2;++radius)
            for(int y=site.y-radius;y<=site.y+span.y-1+radius && placedTurrets.size()<2;++y)
                for(int x=site.x-radius;x<=site.x+span.x-1+radius && placedTurrets.size()<2;++x) {
                    if(CityPlacementPolicy::footprintDistance(x,y,one.x,one.y,site.x,site.y,span.x,span.y)!=radius) continue;
                    if(!fits(Coord(x,y)) || !free2x2(Coord(x,y),what)) continue;
                    StructureBase* placed=enemy->placeStructure(NONE_ID,what,x,y,false,true);
                    if(!placed) continue;
                    placed->setVisible(team,true);
                    placedTurrets.push_back(placed);
                }
        refresh();
        return placedTurrets;
    };
    std::vector<StructureBase*> turrets=placeTurrets(Structure_RocketTurret,6,[&](Coord at){ return reachesSite(at); });
    require(turrets.size()==2,"No room for two enemy Rocket Turrets in range of the site");
    std::vector<Coord> inRangeAt;
    for(auto* turret:turrets) inRangeAt.push_back(turret->getLocation());
    for(const bool firing:{false,true}) {
        rules.turretsFireOnBuildings=firing;
        refresh();
        for(const bool on:{false,true}) {
            setSwitch(on);
            const auto siteDanger=bot->buildingSiteDanger();
            require(bot->siteDangerAt(site,span,item,siteDanger.get())==0,"Rocket Turrets added site danger");
            require(bot->rocketTurretRangeBans(site,span,item,siteDanger.get()),"The site is not banned inside Rocket Turret range");
            const Coord at=search(on,nullptr);
            SDL_Log("ENEMY_PROXIMITY_ROCKET_RANGE: site=(%d,%d) range=%d fire_on_buildings=%d switch=%d took=(%d,%d)",
                site.x,site.y,rocketRange,int(firing),int(on),at.x,at.y);
            require(at!=site,"The AI took a site inside enemy Rocket Turret range");
        }
    }
    rules.turretsFireOnBuildings=false;
    // A Rocket Turret may stand where exactly one enemy Rocket Turret reaches it, not where two do (Stefan: "but
    // place rocket turrets only where you can only be hit by one enemy rocket turret, not more than one"). A free
    // tile off the site and its edge, where the house may build at all (beside its own buildings), in range of both
    // turrets; step 6 orders a Rocket Turret there under both, then under one.
    Coord crossfire=Coord::Invalid();
    {
        const auto cover=bot->buildingSiteDanger();
        require(cover!=nullptr,"No site danger grids");
        for(int y=site.y-rocketRange-6;y<=site.y+span.y+rocketRange+6 && crossfire.isInvalid();++y)
            for(int x=site.x-rocketRange-6;x<=site.x+span.x+rocketRange+6 && crossfire.isInvalid();++x) {
                const Coord at(x,y);
                if(CityPlacementPolicy::footprintDistance(x,y,one.x,one.y,site.x,site.y,span.x,span.y)<3) continue;
                if(!free2x2(at,Structure_RocketTurret)
                    || !currentGameMap->okayToPlaceStructure(x,y,one.x,one.y,false,house,false,Structure_RocketTurret)
                    || !bot->placeableAmongOwnUnits(x,y,one.x,one.y,Structure_RocketTurret)) continue;
                if(cover->rocketCover(at,one)>=2) crossfire=at;
            }
    }
    require(crossfire.isValid(),"No buildable tile in range of two enemy Rocket Turrets");
    require(bot->rocketTurretRangeBans(crossfire,one,Structure_RocketTurret),
        "A Rocket Turret is allowed where two enemy Rocket Turrets reach it");
    SDL_Log("ENEMY_PROXIMITY_ROCKET_CROSSFIRE: two_turrets=(%d,%d)",crossfire.x,crossfire.y);
    for(auto* turret:turrets) sell(turret);
    turrets.clear();
    refresh();
    require(search(true,nullptr)==site && search(false,nullptr)==site,"The site is not legal without the turrets");

    // 3. Two enemy Gun Turrets covering the site keep their danger, as before 245.
    {
        const int gunRadius=TacticalSafetyPolicy::tacticalThreatRadius(Structure_GunTurret,
            game.objectData.data[Structure_GunTurret][enemy->getHouseID()].weaponrange);
        auto guns=placeTurrets(Structure_GunTurret,gunRadius,[&](Coord){ return true; });
        require(guns.size()==2,"No room for two enemy Gun Turrets around the site");
        const int gunDanger=bot->dangerAt(site,span);
        require(gunDanger>=2*TacticalSafetyPolicy::kLightFire,"The Gun Turrets do not put the site under heavy fire");
        for(const bool on:{false,true}) {
            setSwitch(on);
            require(bot->siteDangerAt(site,span,item)==gunDanger,"A building site left out enemy Gun Turret fire");
            const Coord at=search(on,nullptr);
            SDL_Log("ENEMY_PROXIMITY_GUN: site=(%d,%d) danger=%d switch=%d took=(%d,%d)",site.x,site.y,gunDanger,int(on),at.x,at.y);
            require(at!=site,"The AI took a site under two enemy Gun Turrets");
        }
        for(auto* gun:guns) sell(gun);
        refresh();
    }

    // 4. Outside Rocket Turret range: two turrets whose stamp (range + 2) covers the site, out of reach of it.
    turrets=placeTurrets(Structure_RocketTurret,rocketRange+2,[&](Coord at){
        return !reachesSite(at) && CityPlacementPolicy::footprintDistance(at.x,at.y,one.x,one.y,site.x,site.y,span.x,span.y)
            <=TacticalSafetyPolicy::tacticalThreatRadius(Structure_RocketTurret,rocketRange); });
    require(turrets.size()==2,"No room for two enemy Rocket Turrets just outside range of the site");
    require(search(true,nullptr)==site,"An outside-range turret took the site's exit or road");
    const int danger=bot->dangerAt(site,span);
    require(danger>=2*TacticalSafetyPolicy::kLightFire,"The outside-range turrets do not put the site under heavy fire");
    for(const bool firing:{false,true}) {
        rules.turretsFireOnBuildings=firing;
        refresh();
        for(const bool on:{false,true}) {
            setSwitch(on);
            const auto siteDanger=bot->buildingSiteDanger();
            require(!bot->rocketTurretRangeBans(site,span,item,siteDanger.get()),"The site is banned outside Rocket Turret range");
            require(bot->siteDangerAt(site,span,item,siteDanger.get())==0,"Rocket Turrets out of range added site danger");
            const Coord at=search(on,nullptr);
            SDL_Log("ENEMY_PROXIMITY_SITE: site=(%d,%d) danger=%d fire_on_buildings=%d switch=%d took=(%d,%d)",
                site.x,site.y,danger,int(firing),int(on),at.x,at.y);
            require(at==site && touching(at),"The AI refused a site outside enemy Rocket Turret range");
        }
    }
    rules.turretsFireOnBuildings=false;

    // 5. Stale tactical picture: Tanks in it, turrets not yet.
    std::vector<Coord> turretAt;
    for(auto* turret:turrets){turretAt.push_back(turret->getLocation());sell(turret);}
    turrets.clear();
    std::vector<UnitBase*> tanks;
    for(int radius=2;radius<=4 && tanks.size()<2;++radius)
        for(int y=site.y-radius;y<=site.y+span.y-1+radius && tanks.size()<2;++y)
            for(int x=site.x-radius;x<=site.x+span.x-1+radius && tanks.size()<2;++x) {
                if(CityPlacementPolicy::footprintDistance(x,y,1,1,site.x,site.y,span.x,span.y)!=radius) continue;
                if(!currentGameMap->tileExists(x,y) || currentGameMap->getTile(x,y)->isRoad()) continue;
                if(UnitBase* tank=enemy->placeUnit(Unit_Tank,x,y)){tank->setVisible(team,true);tanks.push_back(tank);}
            }
    require(tanks.size()==2,"No room for two enemy Tanks around the site");
    refresh();
    const int tankDanger=bot->dangerAt(site,span);
    require(tankDanger>=2*TacticalSafetyPolicy::kLightFire,"The Tanks do not put the site under heavy fire");
    for(const Coord at:turretAt)
        if(StructureBase* placed=enemy->placeStructure(NONE_ID,Structure_RocketTurret,at.x,at.y,false,true)){
            placed->setVisible(team,true);turrets.push_back(placed);
        }
    require(turrets.size()==2,"The enemy Rocket Turrets did not come back");
    require(bot->dangerAt(site,span)==tankDanger,"The tactical picture is not stale");
    for(const bool on:{false,true}) {
        setSwitch(on);
        const int staleDanger=bot->siteDangerAt(site,span,item);
        require(staleDanger==tankDanger,"Turrets missing from a stale picture cancelled the Tanks' fire");
        const Coord staleAt=search(on,nullptr);
        require(staleAt!=site,"The AI took the site under the Tanks' heavy fire");
        SDL_Log("ENEMY_PROXIMITY_STALE: switch=%d tanks=%d tank_danger=%d site_danger=%d took=(%d,%d)",
            int(on),int(tanks.size()),tankDanger,staleDanger,staleAt.x,staleAt.y);
    }
    // The Tanks go, and so does any crew a destroyed Tank may bail out (UnitBase::destroy spawns a
    // Soldier at random): only the turrets stay.
    for(std::vector<UnitBase*> hostile;;hostile.clear()) {
        for(auto* unit:unitList) if(unit->getOwner() && unit->getOwner()->getTeamID()!=team) hostile.push_back(unit);
        if(hostile.empty()) break;
        for(auto* unit:hostile) unit->destroy();
    }
    refresh();
    require(bot->siteDangerAt(site,span,item)==0,"The site counts the turrets once the Tanks are gone");

    // 6. The real yard path, switch OFF, turrets firing on buildings.
    rules.turretsFireOnBuildings=true;
    setSwitch(false);
    bot->planningBuilder=NONE_ID;
    auto finish=[&](Uint32 what){
        while(yard->getProductionQueueSize())yard->doCancelItem(yard->getCurrentProducedItem());
        yard->upgrading=false;
        if(!yard->getBuildItem(what)) yard->buildList.push_back(BuildItem(what,100));
        house->addCredits(10000);
        yard->doProduceItem(what,false);
        require(yard->getCurrentProducedItem()==what,"Fixture building did not enter production");
        yard->productionProgress=yard->getBuildItem(what)->price;yard->setWaitingToPlace();
        require(yard->isWaitingToPlace(),"Fixture building is not finished");
    };
    auto standsAt=[&](Uint32 what,Coord at){
        for(auto* building:structureList)
            if(building->getOwner()==house && building->getItemID()==what && building->getLocation()==at) return true;
        return false;
    };
    for(auto* turret:turrets) sell(turret);   // the outside-range pair comes back for the last placement
    turrets.clear();
    std::vector<StructureBase*> inRange;
    for(const Coord at:inRangeAt)
        if(StructureBase* placed=enemy->placeStructure(NONE_ID,Structure_RocketTurret,at.x,at.y,false,true)){
            placed->setVisible(team,true);inRange.push_back(placed);
        }
    require(inRange.size()==2,"The in-range enemy Rocket Turrets did not come back");
    refresh();
    const int zonesBefore=house->getNumItems(item);
    finish(item);
    bot->builderPlaceLocations[yard->getObjectID()]={site};
    bot->build(0);
    require(!standsAt(item,site),"The AI placed a zone inside enemy Rocket Turret range");
    require(house->getNumItems(item)==zonesBefore,"The AI placed the zone elsewhere under heavy fire");
    finish(Structure_RocketTurret);
    bot->builderPlaceLocations[yard->getObjectID()]={crossfire};
    refresh();
    bot->build(0);
    require(!standsAt(Structure_RocketTurret,crossfire),"The AI placed a Rocket Turret where two enemy Rocket Turrets reach it");
    // One of the pair goes: the same tile is now in range of exactly one enemy Rocket Turret.
    sell(inRange.back());
    inRange.pop_back();
    refresh();
    const Coord creep=crossfire;
    require(!bot->rocketTurretRangeBans(creep,one,Structure_RocketTurret),
        "A Rocket Turret is banned where one enemy Rocket Turret reaches it");
    require(bot->rocketTurretRangeBans(creep,one,item) && bot->rocketTurretRangeBans(creep,getStructureSize(Structure_GunTurret),
        Structure_GunTurret),"A zone or Gun Turret is allowed inside Rocket Turret range");
    finish(Structure_RocketTurret);
    bot->builderPlaceLocations[yard->getObjectID()]={creep};
    refresh();
    bot->build(0);
    require(standsAt(Structure_RocketTurret,creep),
        "The AI did not place its Rocket Turret where one enemy Rocket Turret reaches it");
    for(auto* turret:inRange) sell(turret);
    for(const Coord at:turretAt)
        if(StructureBase* placed=enemy->placeStructure(NONE_ID,Structure_RocketTurret,at.x,at.y,false,true)){
            placed->setVisible(team,true);turrets.push_back(placed);
        }
    require(turrets.size()==2,"The outside-range enemy Rocket Turrets did not come back");
    finish(item);
    refresh();
    bot->build(0);
    require(!yard->isWaitingToPlace() && house->getNumItems(item)==zonesBefore+1 && standsAt(item,site),
        "The AI did not place the zone outside enemy Rocket Turret range");
    other.clear();
    rules.turretsFireOnBuildings=false;
    SDL_Log("ENEMY_PROXIMITY_PASS: zone=(%d,%d) refused inside Rocket Turret range %d, placed beside enemy Wind Trap (%d,%d) "
        "with outside-range turret danger %d; own Rocket Turret refused at (%d,%d) in two turrets' range, placed there in one's",
        site.x,site.y,rocketRange,wind->getLocation().x,wind->getLocation().y,danger,crossfire.x,crossfire.y);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=enemy_proximity outcome=passed");
}
