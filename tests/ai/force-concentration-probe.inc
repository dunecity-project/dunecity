#include <misc/IMemoryStream.h>
#include <misc/OMemoryStream.h>

// Real-engine QuantBot force concentration policies (docs/formations.md, "Concentrating force").
// Included only by run-campaign-balance.py --force-probe; never linked into the game.
//
// Drives the production QuantBot::concentrateForces(), checkAllUnits() and launchGroundHunt() on
// a Custom Hard house against real units and structures on the real map:
//   1. Explicit fixture configuration enables focus fire, convergence, bundling and 60% readiness;
//      Custom Medium/Hard/Brutal consume it, Easy does not, and the duel override replaces it.
//   2. Focus fire: every hunting tank with a damaged enemy quad in reach shoots it (fighters
//      before buildings, fewest hit points first), the same for a reversed unit list.
//   3. Converge: a wave member that is not fighting walks (hunt-toward) to a fight of its army
//      13 tiles away; one 35 tiles away and a home reserve keep their orders.
//   4. Wave size: a ready army worth 80% of the difficulty's wave readiness attacks with the
//      configured 60% threshold and waits with the override 0's 100% threshold.
//   5. Override 0 turns focus fire and converging off.
//   6. Bundling: idle reserve tanks get at most 12 bundle orders a pass, farthest first, the
//      same units for a reversed unit list, and gather at the bundle over real cycles; the
//      bundle point keeps for 30 s; a ready wave waits for the bundle, launches after 60 s at
//      most, and launches from the bundle once 70% stand there; an attack on a building pulls
//      defenders out of the bundle; save/load mid-gather and while the gate waits restores the
//      bundle exactly and re-saves the same bytes; a 9862 save has no bundle.
//   7. Round 5: the remembered enemy army (seen, kept out of sight, the dead and the long unseen
//      forgotten), outnumbered 9 tanks against 2 garrisons with perimeter turrets wanted, in a
//      free-for-all the threat is the strongest enemy team (two tanks each of two enemy houses on
//      different teams do not outnumber our two, allied they do), the perimeter lies beyond the
//      base towards the observed enemy and is the garrison's anchor, the attack check is held,
//      the memory and musters survive save/load, and worker raids are sized or declined.
//   8. Planned sites and the army (the footprint rule): our own tank on a site does not make it
//      unplaceable for the AI's site search, another house's unit does; holding/bundle slots skip
//      a planned site; an idle tank on it is sent to a free tile beside it and leaves; a building
//      finished while a tank stands on its site waits (site and reservation kept), the tank is
//      asked off, and the building is then placed exactly on its planned site.
void runForceConcentrationProbe(Game& game) {
    auto require=[](bool ok,const char* why){
        if(!ok){SDL_Log("FORCE_PROBE_FAIL: %s",why);throw std::runtime_error(why);}
    };
    auto* owner=game.getHouse(HOUSE_HARKONNEN);
    auto* enemy=game.getHouse(HOUSE_ATREIDES);
    require(owner && enemy,"Force fixture missing houses");
    QuantBot* bot=nullptr;
    for(const auto& player:owner->getPlayerList())
        if(auto* candidate=dynamic_cast<QuantBot*>(player.get()))bot=candidate;
    require(bot,"Force fixture missing bot");

    game.gameType=GameType::CustomGame;
    bot->gameMode=QuantBot::GameMode::Custom;
    bot->role=AIRole::Both;
    bot->difficulty=QuantBot::Difficulty::Hard;
    bot->manualUnitOrders.clear();
    bot->defenceAssignments.clear();
    bot->armyPosture=ArmyPosturePolicy::Posture::Offensive;
    bot->forceVariantOverride=QuantBot::kNoForceOverride;
    const bool savedRecovery=getQuantBotConfig().recovery.enabled;
    const int savedLimit=bot->militaryValueLimit;

    // ---- 1. Configured policy and difficulty gates ------------------------------------------
    struct RestoreForce {
        QuantBotConfig::ForceSettings saved=getQuantBotConfig().force;
        ~RestoreForce() { getQuantBotConfig().force=saved; }
    } restoreForce;
    auto& force=getQuantBotConfig().force;
    force.focusFire=true;
    force.converge=true;
    force.waveReadinessPercent=60;
    force.bundle=true;
    force.launchFromBundle=true;
    force.perimeterTurrets=true;
    force.sizedDefence=true;
    force.openingReadiness=true;
    force.finishWhenLeading=true;
    force.turretPriority=false;
    force.pressOn=false;
    force.finishWeakest=false;
    force.fortifiedWaves=false;
    force.sonicClearLane=false;
    force.spendAtCap=false;
    force.siegeStandoff=false;
    force.massAssault=false;
    force.closingMountainScope=0;
    force.convergeChokepointScope=0;
    force.openingOpenMapScope=0;
    force.cityBoomWorkers=false;
    force.cityBoomRefineries=false;
    force.cityBoomGreedy=false;
    force.cityBoomShortTax=false;
    force.cityBoomReactive=false;
    force.openingCombatBudget=false;
    force.vanillaGreedyBoom=false;
    force.vanillaFfaFullWaves=false;
    force.mediumClassic=0;
    require(bot->forceBits()==(QuantBot::kForceFocusFire|QuantBot::kForceConverge|QuantBot::kForceBundle
            |QuantBot::kForceBundleGate|QuantBot::kForceThreatTurrets
            |QuantBot::kForceSizedDefence|QuantBot::kForceOpeningReadiness|QuantBot::kForceFinishLeading)
            && bot->waveReadinessPercent()==60,
        "Custom Hard does not use the configured force rules");
    // Custom Medium is an autonomous custom army (docs/ai-scenario-matrix.md, "Difficulty ladder").
    bot->difficulty=QuantBot::Difficulty::Medium;
    require(bot->forceVariant(QuantBot::kForceFocusFire) && bot->waveReadinessPercent()==60,
        "Custom Medium does not use the configured force rules");
    bot->difficulty=QuantBot::Difficulty::Easy;
    require(!bot->forceVariant(QuantBot::kForceFocusFire) && bot->waveReadinessPercent()==100,
        "Custom Easy uses the Medium/Hard/Brutal force rules");
    bot->difficulty=QuantBot::Difficulty::Brutal;
    require(bot->forceVariant(QuantBot::kForceConverge) && bot->waveReadinessPercent()==60,
        "Custom Brutal does not use the configured force rules");
    bot->difficulty=QuantBot::Difficulty::Hard;
    bot->forceVariantOverride=0;
    require(bot->forceBits()==0 && bot->waveReadinessPercent()==100,"The duel override 0 did not turn the rules off");
    bot->forceVariantOverride=QuantBot::kForceSmallWaves|QuantBot::kForceFocusFire;
    require(bot->forceBits()==(QuantBot::kForceSmallWaves|QuantBot::kForceFocusFire) && bot->waveReadinessPercent()==60,
        "The duel override is not exactly its bits");
    bot->forceVariantOverride=QuantBot::kNoForceOverride;

    // ---- Free ground: 60 x 24 tiles without objects or mountains, no enemy within 14 tiles ----
    constexpr int kWidth=60, kHeight=24;
    std::vector<Coord> enemyThings;
    for(const auto* structure:structureList)
        if(structure->getOwner()->getTeamID()!=owner->getTeamID()) enemyThings.push_back(structure->getLocation());
    for(const auto* unit:unitList)
        if(unit->getOwner()->getTeamID()!=owner->getTeamID() && unit->getLocation().isValid())
            enemyThings.push_back(unit->getLocation());
    // The first such area \a width tiles wide, at least 14 tiles from the 60 x 24 area at \a avoid
    // (the earlier fixture, whose dead enemy units stay attackable until the engine collects
    // them) when that is valid.
    auto clearArea=[&](Coord avoid,int width) {
        Coord found=Coord::Invalid();
        for(int y=2;y+kHeight<currentGameMap->getSizeY() && found.isInvalid();++y)
            for(int x=2;x+width<currentGameMap->getSizeX() && found.isInvalid();++x) {
                if(avoid.isValid()) {
                    const int dx=std::max({x-(avoid.x+kWidth-1),0,avoid.x-(x+width-1)});
                    const int dy=std::max({y-(avoid.y+kHeight-1),0,avoid.y-(y+kHeight-1)});
                    if(std::max(dx,dy)<14) continue;
                }
                bool clear=true;
                for(const Coord& at:enemyThings) {
                    const int dx=std::max({x-at.x,0,at.x-(x+width-1)}), dy=std::max({y-at.y,0,at.y-(y+kHeight-1)});
                    if(std::max(dx,dy)<14) {clear=false;break;}
                }
                for(int dy=0;dy<kHeight && clear;++dy)for(int dx=0;dx<width && clear;++dx) {
                    const auto* tile=currentGameMap->getTile(x+dx,y+dy);
                    if(tile->hasAGroundObject() || tile->isMountain())clear=false;
                }
                if(clear)found=Coord(x,y);
            }
        return found;
    };
    Coord origin=clearArea(Coord::Invalid(),kWidth);
    require(origin.isValid(),"Force fixture needs a clear 60x24 area away from the enemy");

    std::vector<UnitBase*> roster;
    std::map<const UnitBase*,Uint32> rosterIds;
    std::vector<Uint32> fixtureStructureIds;
    const auto savedUnits=unitList;
    auto alive=[&](const UnitBase* unit){
        return currentGame->getObjectManager().getObject(rosterIds.at(unit))==unit && unit->getHealth()>0;
    };
    auto publish=[&](bool reversed=false) {
        roster.erase(std::remove_if(roster.begin(),roster.end(),[&](UnitBase* unit) {
            return currentGame->getObjectManager().getObject(rosterIds.at(unit))!=unit;
        }),roster.end());
        unitList.clear();
        if(reversed) for(auto it=roster.rbegin();it!=roster.rend();++it) unitList.push_back(*it);
        else for(auto* unit:roster) unitList.push_back(unit);
    };
    auto spawn=[&](House* house,Uint32 item,Coord offset) {
        auto* unit=house->createUnit(item);
        require(unit,"Force fixture unit creation failed");
        unit->deploy(origin+offset);
        unit->setVisible(owner->getTeamID(),true);
        unit->setVisible(enemy->getTeamID(),true);
        roster.push_back(unit);
        rosterIds[unit]=unit->getObjectID();
        return unit;
    };
    auto retireAll=[&] {
        for(auto* unit:roster) if(alive(unit)) unit->setHealth(0);
        game.processObjects();++game.gameCycleCount;
        roster.clear();
        publish();
        bot->customWave.members.clear();
    };
    auto place=[&](House* house,Uint32 item,Coord offset) {
        auto* structure=house->placeStructure(NONE_ID,item,origin.x+offset.x,origin.y+offset.y,true,true);
        if(structure) {
            structure->setVisible(owner->getTeamID(),true);
            structure->setVisible(enemy->getTeamID(),true);
            fixtureStructureIds.push_back(structure->getObjectID());
        }
        return structure;
    };
    auto cleanupStructures=[&] {
        for(const Uint32 id:fixtureStructureIds)
            if(auto* s=dynamic_cast<StructureBase*>(currentGame->getObjectManager().getObject(id)))
                if(s->getHealth()>0) s->setHealth(0);
    };
    auto hunt=[&](UnitBase* unit) {
        // A plain move to where it stands ends any hunt-toward walk; then engine Hunt, unforced.
        bot->doMove2Pos(unit,unit->getX(),unit->getY(),false);
        bot->doSetAttackMode(unit,HUNT);
        unit->setForced(false);
    };

    try {
        getQuantBotConfig().recovery.enabled=false;
        require(place(enemy,Structure_ConstructionYard,Coord(40,1)),"Fixture enemy yard placement failed");

        // ---- 2. Focus fire -------------------------------------------------------------------
        {
            std::vector<UnitBase*> tanks;
            for(const Coord at:{Coord(10,10),Coord(10,11),Coord(11,10),Coord(11,11),Coord(10,12),Coord(12,10)})
                tanks.push_back(spawn(owner,Unit_Tank,at));
            auto* healthy=spawn(enemy,Unit_Quad,Coord(13,12));
            auto* damaged=spawn(enemy,Unit_Quad,Coord(13,11));
            damaged->setHealth(damaged->getMaxHealth()*3/10);
            auto targets=[&](bool reversed) {
                publish(reversed);
                for(auto* tank:tanks) { hunt(tank); tank->setTarget(nullptr); }
                bot->forceStats=QuantBot::ForceStats();
                bot->concentrateForces();
                std::vector<Uint32> chosen;
                for(auto* tank:tanks) chosen.push_back(currentGame->getObjectManager().getObject(tank->target.getObjectID()) ? currentGame->getObjectManager().getObject(tank->target.getObjectID())->getObjectID() : NONE_ID);
                return chosen;
            };
            const auto first=targets(false);
            int inReach=0;
            for(size_t i=0;i<tanks.size();++i) {
                if(!tanks[i]->isInWeaponRange(damaged)) continue;
                ++inReach;
                require(first[i]==damaged->getObjectID(),"A hunting tank in reach did not focus the damaged fighter");
            }
            require(inReach>=4,"Focus fixture: too few tanks in reach of the damaged quad");
            require(bot->forceStats.focusSwitches>=inReach,"Focus fire switches were not counted");
            require(targets(true)==first,"Focus fire depends on the order of the unit list");
            // Override 0: nobody is given a target.
            bot->forceVariantOverride=0;
            const auto off=targets(false);
            bot->forceVariantOverride=QuantBot::kNoForceOverride;
            for(const Uint32 id:off) require(id==NONE_ID,"Override 0 still focused fire");
            SDL_Log("FORCE_PROBE: focus in_reach=%d target=%u healthy=%u",inReach,damaged->getObjectID(),healthy->getObjectID());
            retireAll();
        }

        // ---- 3. Converge ---------------------------------------------------------------------
        {
            auto* fighter=spawn(owner,Unit_Tank,Coord(20,4));
            auto* quad=spawn(enemy,Unit_Quad,Coord(22,4));
            auto* near=spawn(owner,Unit_Tank,Coord(20,17));
            auto* far=spawn(owner,Unit_Tank,Coord(57,22));
            auto* reserve=spawn(owner,Unit_Tank,Coord(24,17));
            auto run=[&](bool reversed) {
                publish(reversed);
                for(auto* unit:{fighter,near,far}) { hunt(unit); unit->setTarget(nullptr); }
                bot->doSetAttackMode(reserve,AREAGUARD);
                bot->doMove2Pos(reserve,reserve->getX(),reserve->getY(),false);
                bot->doAttackObject(fighter,quad,false);
                bot->customWave.members={near->getObjectID(),far->getObjectID(),fighter->getObjectID()};
                bot->forceStats=QuantBot::ForceStats();
                bot->concentrateForces();
                return std::make_tuple(near->isHuntingToward(),near->getDestination(),far->isHuntingToward(),
                    reserve->getAttackMode(),bot->forceStats.converges);
            };
            require(fighter->isInWeaponRange(quad),"Converge fixture: the fighter cannot reach its quad");
            const auto first=run(false);
            require(std::get<0>(first),"A wave member 13 tiles from a fight did not converge on it");
            require(blockDistance(std::get<1>(first),quad->getLocation()).lround()<=ForceConcentrationPolicy::kConvergeSameGoalTiles,
                "The converging member does not walk to the fight");
            require(!std::get<2>(first),"A wave member 35 tiles from the fight converged");
            require(std::get<3>(first)==AREAGUARD,"Converging re-ordered a home reserve");
            require(std::get<4>(first)==1,"Converge orders were not counted once");
            require(run(true)==first,"Converging depends on the order of the unit list");
            SDL_Log("FORCE_PROBE: converge near_dest=%d,%d fight=%d,%d",std::get<1>(first).x,std::get<1>(first).y,
                quad->getLocation().x,quad->getLocation().y);
            retireAll();
        }

        // ---- 4. Wave size --------------------------------------------------------------------
        {
            require(place(owner,Structure_RepairYard,Coord(1,1)),"Fixture repair yard placement failed");
            std::vector<UnitBase*> army;
            for(int i=0;i<12;++i) army.push_back(spawn(owner,Unit_Tank,Coord(6+2*(i%6),14+2*(i/6))));
            int value=0;
            for(auto* unit:army) value+=std::max(100,currentGame->objectData.data[unit->getItemID()][unit->getOriginalHouseID()].price);
            const float threshold=getQuantBotConfig().getSettings(static_cast<int>(QuantBot::Difficulty::Hard)).attackThresholdPercent;
            // The difficulty's readiness at 125% of the army: 60% of it is 75% of the army.
            bot->militaryValueLimit=int(value*125/(threshold*100))+1;
            auto launch=[&](int override) {
                publish();
                for(auto* unit:army) { bot->doSetAttackMode(unit,GUARD); unit->setForced(false); }
                bot->customWave.members.clear();
                bot->forceVariantOverride=override;
                // No bundle yet: the launch gate stands aside (section 6 covers it).
                bot->bundlePoint=Coord::Invalid();
                bot->bundleCentre=Coord::Invalid();
                bot->bundleGateSince=0;
                bot->launchGroundHunt();
                int hunters=0;
                for(auto* unit:army) if(unit->getAttackMode()==HUNT) ++hunters;
                return hunters;
            };
            require(launch(0)==0,"The 100% readiness override launched an army below it");
            // With opening readiness enabled, a Construction Yard start holds its
            // first ground wave for full readiness; from then on, 60%.
            const int savedInitial=bot->initialMilitaryValue;
            const Uint32 savedLaunched=bot->customWave.launched;
            bot->initialMilitaryValue=0;
            bot->customWave.launched=0;
            require(launch(QuantBot::kNoForceOverride)==0,"The opening readiness launched a first wave below full readiness");
            bot->initialMilitaryValue=value;
            require(launch(QuantBot::kNoForceOverride)==int(army.size()),"A starting army able to strike did not launch at 60%");
            bot->initialMilitaryValue=0;
            bot->customWave.launched=std::max<Uint32>(1,savedLaunched);
            require(launch(QuantBot::kNoForceOverride)==int(army.size()),"The configured 60% threshold did not launch the ready army");
            bot->initialMilitaryValue=savedInitial;
            bot->forceVariantOverride=QuantBot::kNoForceOverride;
            SDL_Log("FORCE_PROBE: waves value=%d limit=%d threshold=%.2f",value,bot->militaryValueLimit,threshold);
            retireAll();
        }

        // ---- 6. Bundling the reserve and launching from the bundle -----------------------------
        {
            bot->forceVariantOverride=QuantBot::kNoForceOverride;
            bot->customWave.members.clear();
            bot->defenceAssignments.clear();
            bot->defenceResponseCycles.clear();
            // Fresh ground: Area Guard tanks would otherwise go for the earlier sections' dead
            // enemy units and their yard, which stay attackable until the engine collects them.
            const Coord firstArea=origin;
            origin=clearArea(firstArea,40);
            require(origin.isValid(),"Bundle fixture needs a second clear 40x24 area");
            std::vector<UnitBase*> reserve;
            for(const int x:{2,4,6,8}) for(const int y:{8,11,14,17}) reserve.push_back(spawn(owner,Unit_Tank,Coord(x,y)));
            const Coord bundle=origin+Coord(24,14);
            auto tiles=[](Coord a,Coord b){ return blockDistance(a,b).lround(); };
            // The bundle is pinned for the fixture (its 30 s clock renewed each pass): the house's
            // real forward rally lies near its real base, far from this ground.
            auto pin=[&]{ bot->bundlePoint=bundle; bot->bundleCentre=Coord::Invalid(); bot->bundleCycle=game.getGameCycleCount(); };
            auto idle=[&]{
                for(auto* unit:reserve) {
                    if(!alive(unit)) continue;
                    bot->doSetAttackMode(unit,GUARD);
                    bot->doMove2Pos(unit,unit->getX(),unit->getY(),false);
                    unit->setForced(false);
                    unit->setTarget(nullptr);
                }
                bot->customWave.members.clear();
            };
            auto tick=[&]{
                game.processObjects();++game.gameCycleCount;
                if(game.getGameCycleCount()%50==0) { publish(); pin(); bot->checkAllUnits(); }
            };
            auto inBundle=[&](const UnitBase* unit,int slack){
                return tiles(unit->getLocation(),bundle)<=ForceConcentrationPolicy::bundleRadius(int(reserve.size()))+slack;
            };
            // A save and load of the whole bot restores the bundle exactly and re-saves the same
            // bytes; a 9862 save carries no bundle.
            auto saveRoundTrip=[&](const char* when) {
                OMemoryStream out; out.open();
                bot->save(out);
                const std::string bytes(out.getData(),out.getDataLength());
                const Uint32 savedVersion=currentGame->loadedSavegameVersion;
                currentGame->loadedSavegameVersion=SAVEGAMEVERSION;
                IMemoryStream in(bytes.data(),bytes.size());
                QuantBot restored(in,owner);
                require(restored.bundlePoint==bot->bundlePoint && restored.bundleCentre==bot->bundleCentre
                    && restored.bundleCycle==bot->bundleCycle && restored.bundleGateSince==bot->bundleGateSince,
                    "A save and load changed the bundle or the launch gate's wait");
                OMemoryStream again; again.open();
                restored.save(again);
                require(std::string(again.getData(),again.getDataLength())==bytes,
                    "Re-saving a loaded bundle produced different bytes");
                currentGame->loadedSavegameVersion=9862;
                IMemoryStream legacyIn(bytes.data(),bytes.size());
                QuantBot legacy(legacyIn,owner);
                require(legacy.bundlePoint.isInvalid() && legacy.bundleCentre.isInvalid()
                    && legacy.bundleCycle==std::numeric_limits<Uint32>::max() && legacy.bundleGateSince==0,
                    "A 9862 save invented a bundle");
                currentGame->loadedSavegameVersion=savedVersion;
                SDL_Log("FORCE_PROBE: bundle save_load=%s point=%d,%d cycle=%u gate_since=%u bytes=%zu",when,
                    bot->bundlePoint.x,bot->bundlePoint.y,bot->bundleCycle,bot->bundleGateSince,bytes.size());
            };

            // The fixture runs at the start of the game; the clock checks below look back 30 s
            // and 60 s, so move the game clock past them (nothing is simulated in between).
            game.gameCycleCount+=MILLI2CYCLES(120000);
            // The 30 s throttle: the same point inside 30 s, a fresh choice after it.
            pin();
            require(bot->forwardBundlePoint(ForceConcentrationPolicy::kBundleClearMinTiles)==bundle,
                "The bundle point changed inside its 30 s");
            bot->bundleCycle=game.getGameCycleCount()-MILLI2CYCLES(30000);
            bot->forwardBundlePoint(ForceConcentrationPolicy::kBundleClearMinTiles);
            require(bot->bundleCycle==game.getGameCycleCount(),"The bundle point was not re-chosen after 30 s");

            // One pass: 12 orders, the farthest reserve units first, the same for either list order.
            auto onePass=[&](bool reversed) {
                idle();
                publish(reversed);
                pin();
                bot->forceStats=QuantBot::ForceStats();
                bot->checkAllUnits();
                std::set<Uint32> ordered;
                const int radius=ForceConcentrationPolicy::bundleRadius(int(reserve.size()));
                for(auto* unit:reserve) {
                    // Posted at the bundle: the guard point is the bundle, or the slot in it a
                    // walk was ordered to.
                    require(unit->getAttackMode()==AREAGUARD && tiles(unit->getGuardPoint(),bundle)<=radius,
                        "A reserve tank is not posted at the bundle");
                    if(unit->getDestination().isValid() && unit->getDestination()!=unit->getLocation()
                        && tiles(unit->getDestination(),bundle)<=radius)
                        ordered.insert(unit->getObjectID());
                }
                int pending=0, moving=0;
                for(auto* unit:reserve) { pending+=unit->hasPendingPathRequest(); moving+=unit->isMoving(); }
                SDL_Log("FORCE_PROBE: bundle pass reversed=%d orders=%d ordered=%zu point=%d,%d bundle=%d,%d queue=%d"
                    " pending=%d moving=%d",
                    int(reversed),bot->forceStats.bundleOrders,ordered.size(),bot->bundlePoint.x,bot->bundlePoint.y,
                    bundle.x,bundle.y,int(currentGame->getPathRequestQueueSize()),pending,moving);
                require(bot->forceStats.bundleOrders==ForceConcentrationPolicy::kBundleOrdersPerPass
                    && int(ordered.size())==ForceConcentrationPolicy::kBundleOrdersPerPass,
                    "One pass did not give exactly the capped number of bundle orders");
                return ordered;
            };
            const auto forward=onePass(false);
            require(onePass(true)==forward,"The bundle orders depend on the order of the unit list");
            std::vector<UnitBase*> byDistance(reserve);
            std::sort(byDistance.begin(),byDistance.end(),[&](const UnitBase* a,const UnitBase* b){
                return ForceConcentrationPolicy::bundleOrderFirst(tiles(a->getLocation(),bundle),a->getObjectID(),
                    tiles(b->getLocation(),bundle),b->getObjectID());
            });
            for(int i=0;i<ForceConcentrationPolicy::kBundleOrdersPerPass;++i)
                require(forward.count(byDistance[i]->getObjectID()),"A nearer reserve tank got a bundle order before a farther one");

            // A ready wave scattered at home waits for the bundle (re-checked in 5 s) ...
            int value=0;
            for(auto* unit:reserve) value+=std::max(100,currentGame->objectData.data[unit->getItemID()][unit->getOriginalHouseID()].price);
            const float threshold=getQuantBotConfig().getSettings(static_cast<int>(QuantBot::Difficulty::Hard)).attackThresholdPercent;
            // Readiness (60%) at 30% of the army, so the wave is ready with or without defenders.
            bot->militaryValueLimit=int(value*50/(threshold*100))+1;
            auto hunters=[&]{ int n=0; for(auto* unit:reserve) if(alive(unit) && unit->getAttackMode()==HUNT) ++n; return n; };
            idle();
            publish();
            pin();
            bot->bundleGateSince=0;
            bot->attackTimer=MILLI2CYCLES(90000);
            bot->forceStats=QuantBot::ForceStats();
            bot->launchGroundHunt();
            require(hunters()==0 && bot->forceStats.gateHolds==1 && bot->bundleGateSince!=0,
                "A ready wave outside the bundle did not wait for it");
            require(bot->attackTimer<=Sint32(MILLI2CYCLES(ForceConcentrationPolicy::kBundleRecheckMs)),
                "The launch gate did not re-check within 5 s");
            saveRoundTrip("gate_waiting");
            // ... at most 60 s.
            bot->bundleGateSince=std::max<Uint32>(1,game.getGameCycleCount()-MILLI2CYCLES(ForceConcentrationPolicy::kBundleGateMaxMs));
            bot->launchGroundHunt();
            require(hunters()==int(reserve.size()) && bot->forceStats.gateTimeouts==1 && bot->bundleGateSince==0,
                "A wave held 60 s for the bundle did not launch");

            // Real cycles: the reserve gathers at the bundle.
            idle();
            publish();
            bool savedMid=false;
            int gathered=0, cycles=0;
            const int limit=MILLI2CYCLES(120000);
            for(;cycles<limit;++cycles) {
                tick();
                gathered=0;
                for(auto* unit:reserve) if(inBundle(unit,0)) ++gathered;
                if(!savedMid && gathered>=4) { saveRoundTrip("mid_gather"); savedMid=true; }
                if(gathered==int(reserve.size())) break;
            }
            SDL_Log("FORCE_PROBE: bundle gathered=%d/%zu seconds=%d orders=%d",gathered,reserve.size(),
                cycles/MILLI2CYCLES(1000),bot->forceStats.bundleOrders);
            require(savedMid,"The bundle save/load mid-gather never ran");
            require(gathered*10>=int(reserve.size())*9,"The idle reserve did not gather at the bundle");
            for(auto* unit:reserve)
                require(unit->getAttackMode()==AREAGUARD
                    && tiles(unit->getGuardPoint(),bundle)<=ForceConcentrationPolicy::bundleRadius(int(reserve.size())),
                    "A bundled tank is not on Area Guard at the bundle");

            // An attack on a building pulls defenders out of the bundle; the rest stay bundled.
            auto* post=place(owner,Structure_WindTrap,Coord(29,19));
            require(post,"Fixture wind trap placement failed");
            auto* raider=spawn(enemy,Unit_Tank,Coord(33,20));
            publish();
            raider->doAttackObject(post,true);
            bot->defenceResponseCycles.clear();
            bot->onDamage(post,40,raider->getObjectID());
            std::vector<UnitBase*> defenders, bundled;
            for(auto* unit:reserve) (bot->defenceAssignments.count(unit->getObjectID()) ? defenders : bundled).push_back(unit);
            SDL_Log("FORCE_PROBE: bundle defence defenders=%zu bundled=%zu",defenders.size(),bundled.size());
            require(!defenders.empty(),"An attack on a building did not pull defenders out of the bundle");
            for(auto* unit:defenders) require(unit->getAttackMode()==HUNT,"A defender from the bundle is not hunting the attack");
            publish();
            pin();
            bot->checkAllUnits();
            for(auto* unit:defenders)
                require(unit->getAttackMode()==HUNT && bot->defenceAssignments.count(unit->getObjectID()),
                    "Bundling took a defender back to the bundle");
            raider->setHealth(0);
            publish();

            // A ready wave in the bundle launches from it: every bundled tank hunts.
            bot->customWave.members.clear();
            bot->bundleGateSince=0;
            bot->forceStats=QuantBot::ForceStats();
            std::vector<UnitBase*> launchedFrom;
            for(auto* unit:bundled) if(inBundle(unit,2)) launchedFrom.push_back(unit);
            require(launchedFrom.size()*10>=bundled.size()*7,"Too few tanks in the bundle to test the launch from it");
            bot->launchGroundHunt();
            int launched=0;
            for(auto* unit:bundled) if(unit->getAttackMode()==HUNT) ++launched;
            SDL_Log("FORCE_PROBE: bundle launch launched=%d bundled=%zu holds=%d",launched,bundled.size(),
                bot->forceStats.gateHolds);
            require(bot->forceStats.gateHolds==0 && launched==int(bundled.size()) && bot->bundleGateSince==0,
                "A ready wave standing in the bundle did not launch from it");
            bot->defenceAssignments.clear();
            retireAll();
        }

        // ---- 7. Round 5: the remembered enemy army, the perimeter hold and turrets, sized defence --
        {
            namespace Force=ForceConcentrationPolicy;
            bot->forceVariantOverride=QuantBot::kNoForceOverride;
            bot->customWave.members.clear();
            bot->defenceAssignments.clear();
            bot->defenceResponseCycles.clear();
            bot->enemySightings.clear();
            bot->musters.clear();
            const Coord bundleArea=origin;
            origin=clearArea(bundleArea,40);
            require(origin.isValid(),"Round 5 fixture needs a third clear 40x24 area");
            auto step=[&]{ game.processObjects(); ++game.gameCycleCount; publish(); };
            std::vector<UnitBase*> ours, theirs;
            for(const int y:{6,9}) ours.push_back(spawn(owner,Unit_Tank,Coord(3,y)));
            for(int i=0;i<10;++i) theirs.push_back(spawn(enemy,Unit_Tank,Coord(28+2*(i%5),4+3*(i/5))));
            publish();

            // The memory: everything seen is remembered, also once out of sight; the dead are
            // forgotten at once and the unseen after kSightingMemoryMs.
            bot->updateEnemySightings();
            require(bot->enemySightings.size()==theirs.size(),"The visible enemy army was not remembered");
            theirs[0]->setVisible(owner->getTeamID(),false);
            bot->updateEnemySightings();
            require(bot->enemySightings.count(theirs[0]->getObjectID()),"An enemy out of sight was forgotten at once");
            theirs[1]->setHealth(0);
            step();
            bot->updateEnemySightings();
            require(bot->enemySightings.size()==theirs.size()-1 && !bot->enemySightings.count(rosterIds.at(theirs[1])),
                "A dead enemy was still remembered");
            game.gameCycleCount+=MILLI2CYCLES(Force::kSightingMemoryMs)+1;
            bot->updateEnemySightings();
            require(!bot->enemySightings.count(theirs[0]->getObjectID()) && bot->enemySightings.size()==theirs.size()-2,
                "An enemy unseen for the whole memory was still remembered");
            theirs[0]->setVisible(owner->getTeamID(),true);
            bot->updateEnemySightings();
            SDL_Log("FORCE_PROBE: memory remembered=%zu estimate=%lld own=%lld",bot->enemySightings.size(),
                (long long)bot->enemyThreatEstimate(),(long long)bot->ownGroundArmyValue());

            // Outnumbered (9 tanks against 2): perimeter turrets wanted; no garrison (the perimeter
            // hold V was removed in protocol 84, only the test-only G holds).
            ++game.gameCycleCount;
            require(bot->outnumberedByEstimate() && !bot->garrisoned(),"Nine remembered tanks against two did not outnumber us");
            const int goal=bot->perimeterTurretGoal();
            require(goal>0 && goal==Force::perimeterTurretGoal(bot->ownGroundArmyValue(),bot->enemyThreatEstimate()),
                "The perimeter turret goal does not follow the enemy's lead");
            // A free-for-all (docs/formations.md, "Free-for-all: the army deploys"): the threat is
            // the strongest enemy team, not every enemy summed. Two remembered tanks of the enemy
            // and two of a third house on its own team do not outnumber our two (the 1.0.847 sum,
            // four against two, did and held every FFA house at home); allied, the four do.
            {
                auto* third=game.getHouse(HOUSE_ORDOS);
                require(third && third!=owner && third!=enemy,"Force fixture missing a third house");
                const auto savedSightings=bot->enemySightings;
                const Uint8 savedTeam=third->teamID;
                third->teamID=7;
                std::vector<UnitBase*> extra{spawn(third,Unit_Tank,Coord(30,12)),spawn(third,Unit_Tank,Coord(32,12))};
                publish();
                for(auto* unit:extra) unit->setVisible(owner->getTeamID(),true);
                bot->updateEnemySightings();
                const std::set<Uint32> kept{theirs[2]->getObjectID(),theirs[3]->getObjectID(),
                                            extra[0]->getObjectID(),extra[1]->getObjectID()};
                for(auto it=bot->enemySightings.begin();it!=bot->enemySightings.end();)
                    it=kept.count(it->first) ? std::next(it) : bot->enemySightings.erase(it);
                require(bot->enemySightings.size()==4,"The four tanks of two enemy houses were not remembered");
                int64_t sum=0;
                for(const auto& [id,sighting]:bot->enemySightings) sum+=sighting.value;
                ++game.gameCycleCount;
                const int64_t split=bot->enemyThreatEstimate();
                const bool splitOutnumbered=bot->outnumberedByEstimate();
                SDL_Log("FORCE_PROBE: ffa threat own=%lld sum=%lld strongest_team=%lld outnumbered=%d",
                    (long long)bot->ownGroundArmyValue(),(long long)sum,(long long)split,int(splitOutnumbered));
                require(split*2==sum && Force::outnumbered(bot->ownGroundArmyValue(),sum) && !splitOutnumbered
                    && bot->perimeterTurretGoal()==0,
                    "Two enemy houses fighting each other outnumbered us by their sum");
                third->teamID=enemy->getTeamID();
                ++game.gameCycleCount;
                require(bot->enemyThreatEstimate()==sum && bot->outnumberedByEstimate(),
                    "Two allied enemy houses did not outnumber us together");
                third->teamID=savedTeam;
                for(auto* unit:extra) unit->setHealth(0);
                step();
                bot->enemySightings=savedSightings;
                ++game.gameCycleCount;
                require(bot->outnumberedByEstimate(),"The FFA check did not restore the remembered enemy army");
            }

            // The perimeter: towards the observed enemy base, beyond the outermost own building.
            const auto savedBases=bot->visibleEnemyBases;
            bot->visibleEnemyBases={bot->findBaseCentre(enemy->getHouseID())};
            ++game.gameCycleCount;
            const QuantBot::Perimeter perimeter=bot->perimeter();
            require(perimeter.length>0 && perimeter.point.isValid(),"No perimeter towards the observed enemy base");
            auto along=[&](Coord at){ return int((int64_t(at.x-perimeter.anchor.x)*perimeter.forward.x
                + int64_t(at.y-perimeter.anchor.y)*perimeter.forward.y)/perimeter.length); };
            auto across=[&](Coord at){ return int((int64_t(at.y-perimeter.anchor.y)*perimeter.forward.x
                - int64_t(at.x-perimeter.anchor.x)*perimeter.forward.y)/perimeter.length); };
            for(const auto* structure:structureList)
                if(structure->getOwner()==owner && structure->getHealth()>0
                    && blockDistance(structure->getLocation(),perimeter.anchor).lround()<=Force::kPerimeterBaseTiles)
                    require(along(structure->getLocation())<=perimeter.depth,"A building stands beyond the perimeter depth");
            require(along(perimeter.point)>=perimeter.depth-Force::kPerimeterInnerTiles
                && !currentGameMap->getTile(perimeter.point)->hasAStructure(),
                "The perimeter point is not on the enemy-facing edge of the base");
            // A city's streets around that point (a DuneCity base spreads lots and roads well beyond
            // kPerimeterBaseTiles): the point walks on along the front until no road or own
            // building is within kPerimeterClearTiles; without the streets it is back where it was.
            {
                std::vector<Coord> streets;
                for(int dy=-4;dy<=4;++dy) for(int dx=-4;dx<=4;++dx) {
                    const Coord p=perimeter.point+Coord(dx,dy);
                    if(currentGameMap->tileExists(p) && !currentGameMap->getTile(p)->isRoad()) {
                        currentGameMap->getTile(p)->setRoad(true); streets.push_back(p);
                    }
                }
                ++game.gameCycleCount;
                const Coord out=bot->perimeter().point;
                const bool clear=out.isValid() && bot->builtUpDistance(out,Force::kPerimeterClearTiles)>=Force::kPerimeterClearTiles;
                SDL_Log("FORCE_PROBE: perimeter streets point=%d,%d out=%d,%d along=%d->%d clear=%d",perimeter.point.x,
                    perimeter.point.y,out.x,out.y,along(perimeter.point),out.isValid()?along(out):-1,int(clear));
                require(clear && along(out)>along(perimeter.point),"The perimeter point stayed among the base's streets");
                for(const Coord p:streets) currentGameMap->getTile(p)->setRoad(false);
                ++game.gameCycleCount;
                require(bot->perimeter().point==perimeter.point,"Without the streets the perimeter point moved");
            }
            // The outnumbered reserve no longer holds the perimeter (V removed): with the posture
            // machine on and the house offensive it forms up at the offensive staging point, in
            // the vanilla game and the city simulation alike.
            getQuantBotConfig().recovery.enabled=true;
            bot->armyPosture=ArmyPosturePolicy::Posture::Offensive;
            bot->localSquadWithdraw=false;
            const bool savedCitySim=game.citySimEnabled_;
            game.citySimEnabled_=false;
            const Coord vanillaAnchor=bot->armyAssemblyAnchor();
            game.citySimEnabled_=true;
            const Coord cityAnchor=bot->armyAssemblyAnchor();
            game.citySimEnabled_=savedCitySim;
            const Coord staging=bot->offensiveStagingLocation();
            require(!bot->garrisoned() && !bot->reserveHeldHome() && staging.isValid()
                && vanillaAnchor==staging && cityAnchor==staging,
                "The outnumbered reserve did not form up at the offensive staging point");
            getQuantBotConfig().recovery.enabled=false;
            // A perimeter turret site: on the band and legal, and none when the band has no
            // legal ground at all (rock that is free and in build range).
            int legalBand=0;
            for(int y=perimeter.anchor.y-40;y<=perimeter.anchor.y+40;++y)
                for(int x=perimeter.anchor.x-40;x<=perimeter.anchor.x+40;++x)
                    if(currentGameMap->tileExists(x,y)
                        && Force::onPerimeterBand(along(Coord(x,y)),across(Coord(x,y)),perimeter.depth)
                        && currentGameMap->okayToPlaceStructure(x,y,1,1,false,owner,false,Structure_RocketTurret)) ++legalBand;
            const Coord site=bot->findPerimeterTurretLocation();
            SDL_Log("FORCE_PROBE: perimeter anchor=%d,%d forward=%d,%d depth=%d point=%d,%d site=%d,%d legal_band=%d goal=%d",
                perimeter.anchor.x,perimeter.anchor.y,perimeter.forward.x,perimeter.forward.y,perimeter.depth,
                perimeter.point.x,perimeter.point.y,site.x,site.y,legalBand,goal);
            if(site.isValid())
                require(Force::onPerimeterBand(along(site),across(site),perimeter.depth)
                    && currentGameMap->okayToPlaceStructure(site.x,site.y,1,1,false,owner,false,Structure_RocketTurret),
                    "The perimeter turret site is off the band or not legal");
            else require(legalBand==0,"No perimeter turret site although the band has legal ground");
            // The attack check is not held by a garrison while outnumbered (V removed).
            if(owner->getNumItems(Structure_RepairYard)==0)
                require(place(owner,Structure_RepairYard,Coord(10,16)),"Fixture repair yard placement failed");
            bot->militaryValueLimit=1000;
            bot->forceStats=QuantBot::ForceStats();
            bot->attack(1000000);
            require(bot->forceStats.garrisonHolds==0,"The outnumbered attack check was held by a garrison");

            // Save/load carries the memory and the musters byte for byte; 9862 has neither.
            QuantBot::Muster muster;
            muster.building=theirs[2]->getObjectID();
            muster.point=origin+Coord(12,8);
            muster.since=game.getGameCycleCount();
            muster.members={ours[0]->getObjectID()};
            bot->musters.push_back(muster);
            {
                OMemoryStream out; out.open();
                bot->save(out);
                const std::string bytes(out.getData(),out.getDataLength());
                const Uint32 savedVersion=currentGame->loadedSavegameVersion;
                currentGame->loadedSavegameVersion=SAVEGAMEVERSION;
                IMemoryStream in(bytes.data(),bytes.size());
                QuantBot restored(in,owner);
                bool same=restored.enemySightings.size()==bot->enemySightings.size() && restored.musters.size()==1
                    && restored.musters[0].building==muster.building && restored.musters[0].point==muster.point
                    && restored.musters[0].since==muster.since && restored.musters[0].members==muster.members;
                for(const auto& [id,sighting]:bot->enemySightings) {
                    const auto found=restored.enemySightings.find(id);
                    same=same && found!=restored.enemySightings.end() && found->second.value==sighting.value
                        && found->second.cycle==sighting.cycle;
                }
                require(same,"A save and load changed the remembered enemy army or the musters");
                OMemoryStream again; again.open();
                restored.save(again);
                require(std::string(again.getData(),again.getDataLength())==bytes,
                    "Re-saving the loaded memory and musters produced different bytes");
                // A 9863 save as 1.0.844 wrote it: the same QuantBot block without the 9864
                // trailer (the memory and the musters), the 9865 strategy and the 9866 starting
                // ratios written after it. It loads with the bundle and neither, and the loaded bot
                // re-saves as a current save that loads again.
                OMemoryStream trailer; trailer.open();
                bot->saveDefenceMemory(trailer);
                constexpr size_t kStrategyBytes=3+20; // 9865: picked flag, mix, tempo; 9868: 10 x Uint16 ratios
                constexpr size_t kFamilyBytes = sizeof(Uint32) * (Unit_TameSandworm - Structure_LastID);
                constexpr size_t kRepairPressureBytes = 2 * sizeof(Uint32); // 9885: yard and start cycle
                // Every variable-length tail from the Carryall manoeuvres (9894) on is newer
                // than 9863; remove them all when constructing an older block.
                OMemoryStream laterState; laterState.open();
                bot->saveTailsAfter(laterState, 9863);
                constexpr size_t kFixedTails = kStrategyBytes + kFamilyBytes + kRepairPressureBytes;
                const size_t kLaterTails = kFixedTails + laterState.getDataLength();
                require(trailer.getDataLength()+kLaterTails<bytes.size(),"The 9864 trailer is not part of the save");
                const std::string bytes9863=bytes.substr(0,bytes.size()-trailer.getDataLength()-kLaterTails);
                currentGame->loadedSavegameVersion=9863;
                IMemoryStream oldIn(bytes9863.data(),bytes9863.size());
                QuantBot old(oldIn,owner);
                require(oldIn.getRemainingLength()==0,"A 9863 QuantBot block lost stream alignment");
                require(old.enemySightings.empty() && old.musters.empty() && old.bundlePoint==bot->bundlePoint
                    && old.bundleCycle==bot->bundleCycle && old.bundleGateSince==bot->bundleGateSince,
                    "A 9863 (1.0.844) save did not load with its bundle and no enemy memory");
                OMemoryStream upgraded; upgraded.open();
                old.save(upgraded);
                currentGame->loadedSavegameVersion=SAVEGAMEVERSION;
                IMemoryStream upgradedIn(upgraded.getData(),upgraded.getDataLength());
                QuantBot reloaded(upgradedIn,owner);
                // An old bot re-saves with its own empty/default later-version state.
                OMemoryStream oldLaterState; oldLaterState.open();
                old.saveTailsAfter(oldLaterState, 9863);
                require(old.airliftJobs.empty() && !old.airliftDrop.point.isValid() && !old.airliftRaid.point.isValid(),
                    "A 9863 save invented a Carryall manoeuvre");
                require(upgradedIn.getRemainingLength()==0
                    && reloaded.enemySightings.empty() && reloaded.musters.empty() && reloaded.bundlePoint==bot->bundlePoint
                    && upgraded.getDataLength()==bytes9863.size()+8+kFixedTails+oldLaterState.getDataLength(),
                    "A loaded 9863 save did not re-save as a current save with an empty memory");
                currentGame->loadedSavegameVersion=9862;
                OMemoryStream forceTrailer; forceTrailer.open();
                bot->saveForceState(forceTrailer);
                const std::string bytes9862=bytes9863.substr(0,bytes9863.size()-forceTrailer.getDataLength());
                IMemoryStream legacyIn(bytes9862.data(),bytes9862.size());
                QuantBot legacy(legacyIn,owner);
                require(legacyIn.getRemainingLength()==0,"A 9862 QuantBot block lost stream alignment");
                require(legacy.enemySightings.empty() && legacy.musters.empty(),"A 9862 save invented an enemy memory");
                currentGame->loadedSavegameVersion=savedVersion;
                SDL_Log("FORCE_PROBE: memory save_load sightings=%zu musters=1 bytes=%zu",bot->enemySightings.size(),bytes.size());
            }
            bot->musters.clear();

            // A worker raid the troops in reach cannot match gets nobody; one they can gets 1.5x.
            auto* harvester=spawn(owner,Unit_Harvester,Coord(8,18));
            for(int i=2;i<10;++i) { theirs[i]->setHealth(0); }
            step();
            std::vector<UnitBase*> raiders;
            for(int i=0;i<4;++i) raiders.push_back(spawn(enemy,Unit_Tank,Coord(12+i,20)));
            publish();
            for(auto* raider:raiders) raider->doAttackObject(harvester,true);
            bot->forceStats=QuantBot::ForceStats();
            bot->defenceResponseCycles.clear();
            bot->scrambleUnitsAndDefend(raiders[0],false,harvester);
            for(auto* unit:ours) require(!bot->defenceAssignments.count(unit->getObjectID()),"A lost cause was answered piecemeal");
            require(bot->forceStats.declinedResponses==1,"A worker raid out of reach of a match was not declined");
            for(int i=1;i<4;++i) raiders[i]->setHealth(0);
            step();
            bot->defenceResponseCycles.clear();
            bot->scrambleUnitsAndDefend(raiders[0],false,harvester);
            int answered=0;
            for(auto* unit:ours) answered+=bot->defenceAssignments.count(unit->getObjectID());
            SDL_Log("FORCE_PROBE: sized worker declined=%d answered=%d",bot->forceStats.declinedResponses,answered);
            require(answered==2 && bot->forceStats.sizedResponses==2,
                "A worker raid the troops can match did not get 1.5x the threat");
            bot->visibleEnemyBases=savedBases;
            bot->defenceAssignments.clear();
            bot->enemySightings.clear();
            retireAll();
        }

        // ---- 8. Planned sites and the army (the footprint rule) ------------------------------
        {
            bot->forceVariantOverride=QuantBot::kNoForceOverride;
            bot->customWave.members.clear();
            bot->defenceAssignments.clear();
            // Clear rock for a yard and the wind trap beside it (with a tile of margin), no enemy
            // within 14 tiles: the fixture uses origin + (3..9, 7..10).
            origin=Coord::Invalid();
            for(int y=0;y+12<currentGameMap->getSizeY() && origin.isInvalid();++y)
                for(int x=0;x+11<currentGameMap->getSizeX() && origin.isInvalid();++x) {
                    bool clear=true;
                    for(const Coord& at:enemyThings)
                        if(std::max(std::abs(at.x-(x+6)),std::abs(at.y-(y+8)))<14) { clear=false; break; }
                    for(int dy=6;dy<=11 && clear;++dy) for(int dx=2;dx<=10 && clear;++dx) {
                        const auto* tile=currentGameMap->getTile(x+dx,y+dy);
                        if(!tile->isRock() || tile->isMountain() || tile->hasAGroundObject()
                            || tile->hasCityZone() || tile->isRoad()) clear=false;
                    }
                    if(clear) origin=Coord(x,y);
                }
            require(origin.isValid(),"Footprint fixture needs clear rock away from the enemy");
            // Without required concrete the finished building has no reason to prefer a prepared
            // footprint elsewhere: it goes exactly where it was planned, or waits.
            const bool savedConcrete=game.getGameInitSettings().getGameOptions().concreteRequired;
            auto setConcrete=[&](bool required) {
                auto options=game.getGameInitSettings().getGameOptions();
                options.concreteRequired=required;
                game.gameInitSettings.setGameOptions(options);
            };
            setConcrete(false);
            try {
                auto* yard=dynamic_cast<ConstructionYard*>(place(owner,Structure_ConstructionYard,Coord(4,8)));
                require(yard,"Fixture construction yard placement failed");
                const Coord site=origin+Coord(7,8);
                const Coord size=getStructureSize(Structure_WindTrap);
                auto onSite=[&](Coord p){ return p.x>=site.x && p.x<site.x+size.x && p.y>=site.y && p.y<site.y+size.y; };
                auto idleHere=[&](UnitBase* unit){
                    bot->doSetAttackMode(unit,AREAGUARD);
                    bot->doMove2Pos(unit,unit->getX(),unit->getY(),false);
                    unit->setForced(false);
                };
                auto* tank=spawn(owner,Unit_Tank,Coord(8,9));
                publish();

                // The site search: our own tank is traffic, another house's unit is not.
                require(!currentGameMap->okayToPlaceStructure(site.x,site.y,size.x,size.y,false,owner,false,Structure_WindTrap)
                    && bot->placeableAmongOwnUnits(site.x,site.y,size.x,size.y,Structure_WindTrap),
                    "Our own tank standing on a site made it unplaceable for the AI");
                auto* intruder=spawn(enemy,Unit_Trooper,Coord(7,8));
                publish();
                require(!bot->placeableAmongOwnUnits(site.x,site.y,size.x,size.y,Structure_WindTrap),
                    "Another house's unit on a site did not block it");
                intruder->setHealth(0);
                game.processObjects(); ++game.gameCycleCount; publish();

                // Planned: holding, bundle and muster slots skip the footprint.
                bot->reservedStructures[yard->getObjectID()]={Structure_WindTrap,site};
                require(bot->onPlannedSite(site) && bot->onPlannedSite(site+Coord(1,1))
                    && !bot->onPlannedSite(site+Coord(2,0)) && !bot->onPlannedSite(site+Coord(0,-1)),
                    "The planned site is not the wind trap's footprint");
                {
                    std::set<int64_t> taken;
                    for(int i=0;i<12;++i) {
                        const Coord slot=bot->huntPartySlot(tank,site+Coord(1,1),2,taken);
                        require(slot.isInvalid() || !onSite(slot),"A holding or bundle slot was put on a planned site");
                    }
                }

                // An idle tank on it is sent to a free tile beside it and leaves.
                idleHere(tank);
                bot->keepPlannedSitesClear();
                require(tank->wasForced() && tank->getDestination().isValid() && !onSite(tank->getDestination()),
                    "An idle tank on a planned site was not sent off it");
                int cycles=0;
                for(;cycles<MILLI2CYCLES(20000) && (onSite(tank->getLocation()) || tank->isMoving());++cycles) {
                    game.processObjects(); ++game.gameCycleCount;
                }
                require(!onSite(tank->getLocation()),"The tank never left the planned site");
                SDL_Log("FORCE_PROBE: footprint idle tank left the site in %d cycles to %d,%d",cycles,
                    tank->getX(),tank->getY());

                // The building is finished while another tank stands on the site: it waits and the
                // tank is asked off; once the tank has left it is placed exactly where it was planned.
                bot->doProduceItem(yard,Structure_WindTrap);
                for(cycles=0;cycles<MILLI2CYCLES(180000) && !yard->isWaitingToPlace();++cycles) {
                    game.processObjects(); ++game.gameCycleCount;
                }
                require(yard->isWaitingToPlace() && yard->getCurrentProducedItem()==Structure_WindTrap,
                    "The fixture wind trap did not finish");
                auto* blocker=spawn(owner,Unit_Tank,Coord(7,8));
                publish();
                idleHere(blocker);
                bot->reservedStructures[yard->getObjectID()]={Structure_WindTrap,site};
                auto& planned=bot->builderPlaceLocations[yard->getObjectID()];
                planned.assign(1,site);
                bot->build(bot->militaryUnitValue());
                require(!currentGameMap->getTile(site)->hasAStructure() && yard->isWaitingToPlace(),
                    "The finished wind trap did not wait for our tank on its site");
                require(!planned.empty() && planned.front()==site
                    && bot->reservedStructures.count(yard->getObjectID())
                    && bot->reservedStructures.at(yard->getObjectID()).location==site,
                    "The waiting wind trap lost its planned site");
                require(blocker->wasForced() && blocker->getDestination().isValid() && !onSite(blocker->getDestination()),
                    "The tank on the finished building's site was not sent off it");
                for(cycles=0;cycles<MILLI2CYCLES(20000) && (onSite(blocker->getLocation()) || blocker->isMoving());++cycles) {
                    game.processObjects(); ++game.gameCycleCount;
                }
                require(!onSite(blocker->getLocation()),"The tank never left the finished building's site");
                publish();
                bot->build(bot->militaryUnitValue());
                const auto* placed=currentGameMap->getTile(site)->getGroundObject();
                require(placed && placed->isAStructure() && placed->getItemID()==Structure_WindTrap
                    && placed->getOwner()==owner && placed->getLocation()==site,
                    "The wind trap was not placed on its planned site");
                fixtureStructureIds.push_back(placed->getObjectID());
                SDL_Log("FORCE_PROBE: footprint wind trap placed on plan at %d,%d after the tank left (%d cycles)",
                    site.x,site.y,cycles);
                bot->reservedStructures.erase(yard->getObjectID());
                bot->builderPlaceLocations.erase(yard->getObjectID());
                retireAll();
            } catch(...) { setConcrete(savedConcrete); throw; }
            setConcrete(savedConcrete);
        }

        // ---- 9. StrikeStaging (docs/formations.md "Strike staging") ------------------------------
        // Never in a campaign game; the pool's home point stands outside our streets; the real
        // updateStrike scores a strike from its losses and the enemy structures its members
        // destroyed (the hook credits members only) and sizes the next: x1.5 of its size after a
        // failure whatever left with it, at most 70% of the limit, 10% off after two successes in a
        // row; a crowded pool joins the strike that is out; the size, the streak and the strike that
        // is out survive save/load, and a QuantBot stream from before SAVEGAMEVERSION_STRIKE_STAGING
        // reads no strike state.
        {
            namespace Force=ForceConcentrationPolicy;
            force.strikeStaging=true;
            force.strikeStagingMaxPercent=70;
            force.strikeStagingGrowth=1.5f;
            getQuantBotConfig().recovery.enabled=true;
            bot->armyPosture=ArmyPosturePolicy::Posture::Offensive;
            bot->localSquadWithdraw=false;
            bot->forceVariantOverride=QuantBot::kNoForceOverride;
            require(bot->strikeStaging(),"StrikeStaging is off for a Custom Hard house with the switch on");
            const GameType savedType=game.gameType;
            for(const GameType type:{GameType::Campaign,GameType::CampaignCoop,GameType::Skirmish,GameType::SkirmishCoop}) {
                game.gameType=type;
                require(!bot->strikeStaging(),"StrikeStaging is on in a campaign game or single campaign mission");
            }
            game.gameType=savedType;
            bot->gameMode=QuantBot::GameMode::Campaign;
            require(!bot->strikeStaging(),"StrikeStaging is on for a house in campaign mode");
            bot->gameMode=QuantBot::GameMode::Custom;
            bot->duneCityCampaignGameCache=true;
            require(!bot->strikeStaging(),"StrikeStaging is on in the Dune City campaign");
            bot->duneCityCampaignGameCache.reset();
            getQuantBotConfig().recovery.enabled=false;
            require(!bot->strikeStaging(),"StrikeStaging is on without the army posture");
            getQuantBotConfig().recovery.enabled=true;
            require(bot->strikeStaging(),"StrikeStaging did not come back on");

            const int clear=Force::kBundleClearMinTiles;
            const Coord anchor=bot->armyAssemblyAnchor(), home=bot->strikeHomePoint(clear);
            require(anchor.isValid() && home.isValid(),"The strike pool has no home point");
            require(home==anchor || bot->builtUpDistance(home,clear)>=clear,"The strike pool's home point stands in our streets");

            bot->militaryValueLimit=100000;
            bot->customWave.members.clear();
            auto* first=spawn(owner,Unit_Tank,Coord(30,4));
            auto* second=spawn(owner,Unit_Tank,Coord(31,4));
            publish();
            const int tankPrice=std::max(100,currentGame->objectData.data[Unit_Tank][first->getProductionHouseID()].price);
            game.gameCycleCount+=MILLI2CYCLES(Force::kStrikeMaxMs);
            auto out=[&](Sint32 size,Sint32 successes,Sint32 value,Sint32 gatheredFor) {
                bot->strike=QuantBot::Strike{};
                bot->strike.size=size;
                bot->strike.successes=successes;
                bot->strike.launched=game.getGameCycleCount();
                bot->strike.value=value;
                bot->strike.gatheredFor=gatheredFor;
                bot->strike.start=8750;
                bot->strike.members={first->getObjectID(),second->getObjectID()};
            };
            bot->forceStats=QuantBot::ForceStats();
            // Spent (nobody still attacks), nothing destroyed: a failure, one growth step from the size
            // it gathered for, whatever left (Main, 2026-11-30, on Stefan's save notattacking: "no jump
            // from 8,750 straight to 70,000 after failures; grow gradually").
            out(0,0,25000,8750);
            bot->updateStrike();
            require(!bot->strike.out() && bot->strike.size==13125 && bot->strike.successes==0
                && bot->forceStats.strikesScored==1 && bot->forceStats.strikeSuccesses==0,
                "A failed strike gathered for 8750 that left worth 25000 did not size the next at 13125");
            out(37500,0,40000,37500);
            bot->updateStrike();
            require(bot->strike.size==56250,"A failed strike of size 37500 did not size the next at 56250");
            out(60000,0,60000,60000);
            bot->updateStrike();
            require(bot->strike.size==70000,"A failed strike of 60000 did not stop at the 70% cap");
            out(70000,0,70000,70000);
            bot->updateStrike();
            require(bot->strike.size==70000 && bot->forceStats.strikeSize==70000,"A failed strike at the cap grew past it");
            // A crowded house's pool joins the strike that is out: its value and ground members grow.
            out(13125,0,2*tankPrice,13125);
            auto* third=spawn(owner,Unit_Tank,Coord(32,4));
            publish();
            bot->joinStrike({third->getObjectID()},tankPrice);
            require(bot->strike.out() && bot->strike.value==3*tankPrice && bot->strike.members.size()==3
                && bot->strike.members.count(third->getObjectID()),
                "A pool joining the strike that is out did not add its value and members");
            // A strike still attacking at full value is not scored; recalled by the posture it is.
            out(13125,0,2*tankPrice,13125);
            bot->customWave.members={first->getObjectID(),second->getObjectID()};
            bot->updateStrike();
            require(bot->strike.out(),"A strike still attacking at full value was scored");
            bot->armyPosture=ArmyPosturePolicy::Posture::Withdrawing;
            bot->updateStrike();
            bot->armyPosture=ArmyPosturePolicy::Posture::Offensive;
            require(!bot->strike.out() && bot->strike.size==19687,
                "A recalled strike that lost nothing but reached nothing was not a failure");
            // Expired: kStrikeMaxMs after it left, still attacking.
            out(13125,0,2*tankPrice,13125);
            bot->strike.launched=game.getGameCycleCount()-MILLI2CYCLES(Force::kStrikeMaxMs);
            bot->updateStrike();
            require(!bot->strike.out() && bot->strike.size==19687,"A strike out for kStrikeMaxMs was not scored");
            // The hook credits the strike with the structures its members destroy, and only those.
            out(70000,0,2*tankPrice,70000);
            const int yardPrice=std::max(0,currentGame->objectData.data[Structure_ConstructionYard][HOUSE_ATREIDES].price);
            bot->onHostileStructureDestroyed(Structure_ConstructionYard,HOUSE_ATREIDES,NONE_ID);
            require(bot->strike.destroyed==0,"A structure destroyed by a non-member was credited to the strike");
            bot->onHostileStructureDestroyed(Structure_ConstructionYard,HOUSE_ATREIDES,first->getObjectID());
            require(yardPrice>0 && bot->strike.destroyed==yardPrice,"A member's destroyed structure was not credited to the strike");
            bot->updateStrike();
            require(bot->strike.out(),"A strike still attacking at full value was scored");
            bot->customWave.members.clear();
            bot->updateStrike();
            require(!bot->strike.out() && bot->strike.size==70000 && bot->strike.successes==1
                && bot->forceStats.strikeSuccesses==1,"A strike whose kills paid for it was not a success");
            out(70000,1,2*tankPrice,70000);
            bot->strike.reached=true;
            bot->updateStrike();
            require(bot->strike.size==63000 && bot->strike.successes==0,"Two successes in a row did not take 10% off");

            // Save/load: the size, the streak and the strike that is out, byte for byte; an older
            // stream (without the StrikeStaging tail) reads nothing and starts from the readiness.
            out(44295,1,30000,44295);
            bot->strike.target=first->getObjectID();
            bot->strike.targetAt=first->getLocation().isValid() ? first->getLocation() : Coord(1,1);
            bot->strike.reached=true;
            bot->strike.destroyed=777;
            {
                OMemoryStream full; full.open();
                bot->save(full);
                const std::string bytes(full.getData(),full.getDataLength());
                OMemoryStream tail; tail.open();
                bot->saveTailsAfter(tail,SAVEGAMEVERSION_STRIKE_STAGING-1);
                const Uint32 savedVersion=currentGame->loadedSavegameVersion;
                bool same=false, legacyEmpty=false;
                currentGame->loadedSavegameVersion=SAVEGAMEVERSION;
                {
                    IMemoryStream in(bytes.data(),bytes.size());
                    QuantBot restored(in,owner);
                    const auto& a=restored.strike;
                    const auto& b=bot->strike;
                    same=in.getRemainingLength()==0 && a.size==b.size && a.successes==b.successes && a.launched==b.launched
                        && a.value==b.value && a.gatheredFor==b.gatheredFor && a.start==b.start && a.members==b.members
                        && a.target==b.target && a.targetAt==b.targetAt && a.reached==b.reached && a.destroyed==b.destroyed;
                    OMemoryStream again; again.open();
                    restored.save(again);
                    same=same && std::string(again.getData(),again.getDataLength())==bytes;
                }
                currentGame->loadedSavegameVersion=SAVEGAMEVERSION_STRIKE_STAGING-1;
                {
                    IMemoryStream legacyIn(bytes.data(),bytes.size()-tail.getDataLength());
                    QuantBot legacy(legacyIn,owner);
                    legacyEmpty=legacyIn.getRemainingLength()==0 && legacy.strike.size==0 && legacy.strike.successes==0
                        && !legacy.strike.out() && legacy.strike.members.empty() && legacy.strike.destroyed==0;
                }
                currentGame->loadedSavegameVersion=savedVersion;
                require(same,"A save and load changed the strike size, the streak or the strike that is out");
                require(legacyEmpty,"A pre-StrikeStaging QuantBot stream read or invented StrikeStaging state");
                SDL_Log("FORCE_PROBE: strike staging gate=1 home=%d,%d anchor=%d,%d ladder=13125,56250,70000,70000 join=1 "
                        "recalled=19687 expired=19687 credited=%d decay=63000 tail_bytes=%zu save_load=1 legacy_empty=1",
                        home.x,home.y,anchor.x,anchor.y,yardPrice,size_t(tail.getDataLength()));
            }
            bot->strike=QuantBot::Strike{};
            bot->customWave.members.clear();
            force.strikeStaging=false;
            getQuantBotConfig().recovery.enabled=false;
            retireAll();
        }
    } catch(...) {
        getQuantBotConfig().recovery.enabled=savedRecovery;
        bot->forceVariantOverride=QuantBot::kNoForceOverride;
        bot->militaryValueLimit=savedLimit;
        cleanupStructures(); unitList=savedUnits; throw;
    }
    getQuantBotConfig().recovery.enabled=savedRecovery;
    bot->militaryValueLimit=savedLimit;
    cleanupStructures();
    unitList=savedUnits;
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=force_concentration outcome=passed");
}
