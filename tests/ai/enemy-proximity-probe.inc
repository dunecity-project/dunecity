// Building next to enemy buildings (Stefan, 2026-11-29: "penalise a little like pollution for building near enemy
// buildings. but you can build next to enemy buildings see the save noman. they dont build near each other but
// turrets cant target buildings anyway so they should be fine to"). Enemy Gun and Rocket Turrets never make a
// building site dangerous, for every AI and whether or not they can fire on buildings (Stefan, asked "Should the
// AI build under turrets that can fire on buildings?": "yes"; then "turn it on by default i dont need an option
// for it - i want it on for the ai"). EnemyProximitySoftPenalty (QuantBot switch, default off) adds the penalty.
// TacticalSafetyPolicy::enemyProximityPenalty and QuantBot::buildingSiteDanger have the rules.
//
// A Residential zone site next to an enemy Wind Trap, inside the reach of two enemy Rocket Turrets, is the only
// site the search can take (danger elsewhere comes from other enemy fire, which every AI keeps):
//  1. ON and OFF score that site exactly the penalty for touching an enemy building apart (no turrets yet).
//  2. With the turrets, OFF and ON both take it, with match rule Turrets Can Fire On Buildings off and on.
//  3. A stale tactical picture, taken with two enemy Tanks and no turrets, then two turrets appear before the
//     next refresh: OFF and ON still count the Tanks' fire in full (the new turrets cancel nothing).
//  4. The real yard path, switch OFF, with turrets that can fire on buildings (the Dune City default): a
//     finished zone is placed on that site, touching the enemy building.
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

    // 2. Two enemy Rocket Turrets whose reach covers the site: heavy fire, from turrets alone.
    std::vector<StructureBase*> turrets;
    const Coord one=getStructureSize(Structure_RocketTurret);
    for(int radius=3;radius<=6 && turrets.size()<2;++radius)
        for(int y=site.y-radius;y<=site.y+span.y-1+radius && turrets.size()<2;++y)
            for(int x=site.x-radius;x<=site.x+span.x-1+radius && turrets.size()<2;++x) {
                if(CityPlacementPolicy::footprintDistance(x,y,one.x,one.y,site.x,site.y,span.x,span.y)!=radius) continue;
                if(!free2x2(Coord(x,y),Structure_RocketTurret)) continue;
                StructureBase* placed=enemy->placeStructure(NONE_ID,Structure_RocketTurret,x,y,false,true);
                if(!placed) continue;
                placed->setVisible(team,true);
                refresh();
                if(search(true,nullptr)!=site) { sell(placed); continue; }   // took the site's last exit or road
                turrets.push_back(placed);
            }
    require(turrets.size()==2,"No room for two enemy Rocket Turrets around the site");
    refresh();
    const int danger=bot->dangerAt(site,span);
    require(danger>=2*TacticalSafetyPolicy::kLightFire,"The turrets do not put the site under heavy fire");
    for(const bool firing:{false,true}) {
        rules.turretsFireOnBuildings=firing;
        refresh();
        require(bot->dangerAt(site,span)==danger,"The fire-on-buildings rule changed the turrets' tactical danger");
        for(const bool on:{false,true}) {
            setSwitch(on);
            const auto siteDanger=bot->buildingSiteDanger();
            require(bot->siteDangerAt(site,span,item,siteDanger.get())==0,"A building site still counts the enemy turrets");
            int score=0;
            const Coord at=search(on,&score);
            SDL_Log("ENEMY_PROXIMITY_SITE: site=(%d,%d) danger=%d fire_on_buildings=%d switch=%d took=(%d,%d) score=%d",
                site.x,site.y,danger,int(firing),int(on),at.x,at.y,score);
            require(at==site && touching(at),"The AI refused the site under the enemy turrets");
        }
    }
    rules.turretsFireOnBuildings=false;

    // 3b. Stale tactical picture: Tanks in it, turrets not yet.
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
    for(auto* tank:tanks) tank->destroy();
    refresh();
    require(bot->siteDangerAt(site,span,item)==0,"The site counts the turrets once the Tanks are gone");

    // 4. The real yard path, switch OFF, under turrets that can fire on buildings: a finished zone is placed on
    //    the site touching the enemy building.
    rules.turretsFireOnBuildings=true;
    while(yard->getProductionQueueSize())yard->doCancelItem(yard->getCurrentProducedItem());
    yard->upgrading=false;
    if(!yard->getBuildItem(item)) yard->buildList.push_back(BuildItem(item,100));
    house->addCredits(10000);
    yard->doProduceItem(item,false);
    require(yard->getCurrentProducedItem()==item,"Fixture zone did not enter production");
    yard->productionProgress=yard->getBuildItem(item)->price;yard->setWaitingToPlace();
    require(yard->isWaitingToPlace(),"Fixture zone is not finished");
    const int zonesBefore=house->getNumItems(item);
    bot->planningBuilder=NONE_ID;
    setSwitch(false);
    refresh();
    bot->build(0);
    require(!yard->isWaitingToPlace() && house->getNumItems(item)==zonesBefore+1,
        "The AI did not place the zone under turrets that can fire on buildings");
    bool atSite=false;
    for(auto* building:structureList)
        if(building->getOwner()==house && building->getItemID()==item && building->getLocation()==site) atSite=true;
    require(atSite,"The AI placed the zone somewhere else");
    other.clear();
    rules.turretsFireOnBuildings=false;
    SDL_Log("ENEMY_PROXIMITY_PASS: zone=(%d,%d) touches enemy Wind Trap (%d,%d) under %d turret danger, turrets fire "
        "on buildings, switch off",site.x,site.y,wind->getLocation().x,wind->getLocation().y,danger);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=enemy_proximity outcome=passed");
}
