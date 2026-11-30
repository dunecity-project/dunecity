// Included only by campaign-balance-probe.inc, never by the shipped game.
//
// Required AI Silo recovery (protocol 212, save 9916). Stefan, playing a shared house on the
// Air (2026-11-29): "the ai needs to build silos when it is at capacity. it doesn't seem to - i
// manually built them". With income flowing, earned spice and city tax at 80% of the physical
// store latch QuantBot::storageOverflowRecovery; the latched AI orders a Silo ahead of its
// optional pacing holds until the store is below 60%.
//
// The measured house is the human's own, shared with a QuantBot partner as in Stefan's game. In a campaign the
// opponent QuantBot is measured too (Stefan, 2026-11-29: campaign enemies get the rule).
// Decisions run the real build pass (QuantBot::build -> buildProducer -> queueFoundedStructure);
// the Silo is then paid for, produced and placed by ordinary game updates. Fixture funding sets
// the earned pools directly, as the other storage fixtures do; nothing marks an order done.
#include <players/HumanPlayer.h>
#include <misc/IMemoryStream.h>
#include <misc/OMemoryStream.h>
#include <structures/BuilderBase.h>
#include <structures/StructureBase.h>
#include <dunecity/RefineryPlacement.h>

void runSiloRecoveryProbe(Game& game) {
    auto require=[](bool ok,const char* why) {
        if(!ok) {SDL_Log("SILO_RECOVERY_FAIL: %s",why);throw std::runtime_error(why);}
    };
    House* house=pLocalHouse;
    require(house!=nullptr,"Missing the shared human house");
    QuantBot* bot=nullptr;
    bool human=false;
    for(const auto& player:house->getPlayerList()) {
        if(auto* candidate=dynamic_cast<QuantBot*>(player.get())) {if(!bot) bot=candidate;}
        else if(dynamic_cast<HumanPlayer*>(player.get())) human=true;
    }
    require(bot && human,"The measured house must be shared by a human and a QuantBot partner");
    require(!bot->fighterOnly() && !bot->isCampaignEnemy(),"The partner must be a building ally");
    const int houseID=house->getHouseID();
    const auto& data=game.objectData.data;
    const int siloCapacity=data[Structure_Silo][houseID].capacity;
    require(siloCapacity>0,"This mod's Silo stores nothing");

    // A custom map starts from an MCV; the partner deploys it on its ordinary path.
    auto yards=[&] {
        std::vector<BuilderBase*> found;
        for(auto* structure:structureList)
            if(structure->getOwner()==house && structure->getItemID()==Structure_ConstructionYard)
                found.push_back(static_cast<BuilderBase*>(structure));
        return found;
    };
    // Stefan: "building placement algorithm look at current logs and save 'place by sand' - refineries don't need road between them and the sand - save space place BY THE FUCKING SAND".
    // Silo recovery needs a harvesting base, not an inland-refinery exception.
    // Put the starting MCV beside EXISTING reachable shore; the partner still
    // has to deploy it normally, and every Silo behaviour assertion stays.
    if (yards().empty()) {
        UnitBase* mcv = nullptr;
        for (auto* unit : unitList)
            if (unit->getOwner() == house && unit->getItemID() == Unit_MCV) { mcv = unit; break; }
        require(mcv != nullptr, "Custom Silo fixture has no starting MCV");
        const Coord cySize = getStructureSize(Structure_ConstructionYard);
        const Coord refSize = getStructureSize(Structure_Refinery);
        Coord chosen = Coord::Invalid();
        int closest = std::numeric_limits<int>::max();
        for (int y = 0; y + refSize.y <= currentGameMap->getSizeY(); ++y)
            for (int x = 0; x + refSize.x <= currentGameMap->getSizeX(); ++x) {
                const unsigned sides = RefineryPlacement::roadFreeSandSides(*currentGameMap,
                    x, y, refSize.x, refSize.y);
                if (!sides || !currentGameMap->okayToPlaceStructure(x, y, refSize.x, refSize.y, false, nullptr)
                    || bot->siteDangerAt(Coord(x, y), refSize, Structure_Refinery) > 0
                    || bot->rocketTurretRangeBans(Coord(x, y), refSize, Structure_Refinery)) continue;
                if (game.isCitySimEnabled() && !RefineryPlacement::cityFrontage(*currentGameMap,
                        x, y, refSize.x, refSize.y, sides)) continue;
                const Coord candidates[] = {Coord(x - cySize.x - 1, y), Coord(x + refSize.x + 1, y),
                    Coord(x, y - cySize.y - 1), Coord(x, y + refSize.y + 1)};
                for (const Coord at : candidates) {
                    if (!currentGameMap->okayToPlaceStructure(at.x, at.y, cySize.x, cySize.y, false, nullptr)
                        || bot->siteDangerAt(at, cySize, Structure_ConstructionYard) > 0
                        || bot->rocketTurretRangeBans(at, cySize, Structure_ConstructionYard)) continue;
                    const int distance = std::abs(at.x - mcv->getLocation().x) + std::abs(at.y - mcv->getLocation().y);
                    if (distance < closest) { closest = distance; chosen = at; }
                }
            }
        require(chosen.isValid(), "Silo fixture has no safe natural shore for its harvesting base");
        mcv->setLocation(chosen);
        SDL_Log("SILO_RECOVERY_SETUP: house=%d mcv=%u x=%d y=%d natural_shore=1",
            houseID, mcv->getObjectID(), chosen.x, chosen.y);
    }
    const Uint32 yardDeadline=game.getGameCycleCount()+MILLI2CYCLES(60000);
    do game.updateGameState(); while(yards().empty() && game.getGameCycleCount()<yardDeadline && !game.finished);
    require(!yards().empty(),"The partner never deployed a Construction Yard");

    // The income premise and the Silo's prerequisites: a Windtrap and a powered refinery with a
    // harvester. Missing buildings are placed on the partner's own chosen sites; a missing
    // harvester stands beside the refinery, as the engine's free delivery would leave it.
    auto placeAt=[&](Uint32 item) {
        bot->clearPlacementCache();
        const Coord site=bot->findPlaceLocation(item);
        require(site.isValid(),"No fixture site for a base building");
        auto* placed=house->placeStructure(NONE_ID,item,site.x,site.y,false,true);
        require(placed!=nullptr,"Fixture base building placement failed");
        return placed;
    };
    if(house->getNumItems(Structure_WindTrap)==0) placeAt(Structure_WindTrap);
    StructureBase* refinery=nullptr;
    for(auto* structure:structureList)
        if(structure->getOwner()==house && structure->getItemID()==Structure_Refinery) {refinery=structure;break;}
    if(!refinery) refinery=placeAt(Structure_Refinery);
    for(int traps=0;traps<4 && !house->hasPower();++traps) placeAt(Structure_WindTrap);
    require(house->hasPower(),"Fixture base has no power");
    if(house->getNumItems(Unit_Harvester)==0) {
        const Coord at=refinery->getLocation();
        bool placed=false;
        for(int r=1;r<=6 && !placed;++r)
            for(int dy=-r;dy<=r+2 && !placed;++dy)
                for(int dx=-r;dx<=r+3 && !placed;++dx) {
                    const int x=at.x+dx,y=at.y+dy;
                    if(!currentGameMap->tileExists(x,y)) continue;
                    const auto* tile=currentGameMap->getTile(x,y);
                    if(tile->hasAnObject() || tile->isMountain()) continue;
                    placed=house->placeUnit(Unit_Harvester,x,y)!=nullptr;
                }
    }
    for(auto* builder:yards()) builder->updateBuildList();
    for(int cycle=0;cycle<MILLI2CYCLES(5000) && !game.finished;++cycle) game.updateGameState();
    SDL_Log("SILO_RECOVERY_FIXTURE: house=%d yards=%zu refineries=%d harvesters=%d windtraps=%d power=%d capacity=%d cycle=%u",
        houseID,yards().size(),house->getNumItems(Structure_Refinery),house->getNumItems(Unit_Harvester),
        house->getNumItems(Structure_WindTrap),int(house->hasPower()),house->getCapacity(),game.getGameCycleCount());
    require(house->getNumItems(Unit_Harvester)>0 && house->getNumItems(Structure_Refinery)>0,
        "Fixture house has no spice income");
    require(yards().front()->isAvailableToBuild(Structure_Silo),"The partner's yard does not offer a Silo");

    auto clearOrders=[&] {
        for(auto* structure:structureList) if(structure->getOwner()==house && structure->isABuilder()) {
            auto* builder=static_cast<BuilderBase*>(structure);
            while(builder->getProductionQueueSize()) builder->doCancelItem(builder->getCurrentProducedItem());
            builder->upgrading=false;
        }
        bot->builderPlaceLocations.clear();bot->reservedStructures.clear();bot->clearPlacementCache();
    };
    auto fill=[&](int percent) {
        house->startingCredits=0;house->cityCredits=0;
        house->storedCredits=FixPoint(house->getCapacity()*percent)/100;
    };
    auto siloOrders=[&] {
        int silos=0;
        for(auto* builder:yards()) for(const auto& order:builder->getProductionQueue())
            silos+=order.itemID==Structure_Silo;
        return silos;
    };
    // One real build pass at the given fill of the actual store.
    auto decide=[&](int percent) {
        clearOrders();fill(percent);
        bot->build(bot->militaryUnitValue());
        return siloOrders();
    };
    // Each yard's view of the recovery Silo, logged before a missing-order failure.
    auto requireOrder=[&](bool ok,const char* why) {
        if(ok) return;
        const bool latched=bot->storageOverflowRecovery;
        clearOrders();
        QuantBot::BuildPass pass(0);
        bot->resetBuildPass();bot->planBuildInventory(pass);bot->planBuildBudget(pass);
        for(auto* builder:yards()) {
            bot->planningBuilder=builder->getObjectID();bot->clearPlacementCache();
            const Coord site=bot->findPlaceLocation(Structure_Silo);
            const Uint32 storage=bot->storageExpansionItem(pass,builder);
            QuantBot::BuilderTurn turn(pass.money);turn.pBuilder=builder;turn.pStructure=builder;
            const bool queued=bot->queueFoundedStructure(pass,turn,Structure_Silo,__LINE__,"silo_recovery_diagnosis");
            SDL_Log("SILO_RECOVERY_DIAG: yard=%u available=%d campaign_available=%d power=%d money=%d cost=%d "
                "site=%d danger=%d latched=%d storage_item=%u founded=%d price=%d campaign=%d builder_only=%d "
                "vanilla_economy=%d tech_savings=%d beeline=%d",builder->getObjectID(),
                int(builder->isAvailableToBuild(Structure_Silo)),int(bot->campaignAvailableToBuild(builder,Structure_Silo)),
                int(house->hasPower()),pass.money,bot->buildingCapitalCost(pass,Structure_Silo),int(site.isValid()),
                site.isValid() ? bot->dangerAt(site,getStructureSize(Structure_Silo)) : -1,int(latched),storage,
                int(queued),data[Structure_Silo][houseID].price,int(bot->campaignPolicyApplies()),
                int(bot->builderOnly()),int(pass.vanillaEconomy),int(pass.techSavings),int(pass.campaignHelperBeeline));
        }
        require(false,why);
    };

    // --- Hysteresis: 80% starts recovery, it continues through the middle band, below 60% ends it.
    bot->storageOverflowRecovery=false;
    decide(70);
    require(!bot->storageOverflowRecovery,"A 70% bank started required recovery without reaching 80%");
    requireOrder(decide(90)==1 && bot->storageOverflowRecovery,"A 90% bank with flowing income ordered no Silo");
    const int latchedOrders=decide(70);
    require(bot->storageOverflowRecovery && latchedOrders==1,
        "Recovery stopped in the 60-80% band before the bank fell below 60%");
    decide(59);
    require(!bot->storageOverflowRecovery,"Recovery stayed latched below 60%");
    decide(70);
    require(!bot->storageOverflowRecovery,"Recovery restarted at 70% without reaching 80% again");
    SDL_Log("SILO_RECOVERY_HYSTERESIS_PASS: house=%d capacity=%d start=80 middle_orders=%d clear=60",
        houseID,house->getCapacity(),latchedOrders);

    // --- The latch is game state: it survives a save, an older save has none, and peers hash it.
    require(decide(90)==1 && bot->storageOverflowRecovery,"Recovery did not latch again at 90%");
    {
        const auto previous=game.loadedSavegameVersion;
        game.loadedSavegameVersion=SAVEGAMEVERSION;
        OMemoryStream full;full.open();bot->save(full);
        OMemoryStream tail;tail.open();bot->saveTailsAfter(tail,SAVEGAMEVERSION_STORAGE_OVERFLOW_RECOVERY-1);
        bool restoredLatched=false,restoredWhole=false,legacyClear=false,legacyWhole=false;
        {
            IMemoryStream input(full.getData(),full.getDataLength());
            QuantBot restored(input,house);
            restoredWhole=input.getRemainingLength()==0;restoredLatched=restored.storageOverflowRecovery;
        }
        game.loadedSavegameVersion=SAVEGAMEVERSION_STORAGE_OVERFLOW_RECOVERY-1;
        {
            IMemoryStream legacyInput(full.getData(),full.getDataLength()-tail.getDataLength());
            QuantBot legacy(legacyInput,house);
            legacyWhole=legacyInput.getRemainingLength()==0;legacyClear=!legacy.storageOverflowRecovery;
        }
        game.loadedSavegameVersion=previous;
        require(tail.getDataLength()>0,"The current save wrote no recovery latch");
        require(restoredWhole && restoredLatched,"A reload lost the latched storage recovery");
        require(legacyWhole && legacyClear,"An older QuantBot stream read or invented a recovery latch");
        const auto latched=game.computeStateDigest();
        bot->storageOverflowRecovery=false;
        const auto clear=game.computeStateDigest();
        bot->storageOverflowRecovery=true;
        require(latched.houseHash!=clear.houseHash,"Peers cannot see a diverged recovery latch");
        SDL_Log("SILO_RECOVERY_SAVE_PASS: version=%d legacy=%d tail_bytes=%d restored=1 legacy_clear=1 digest_mixed=1",
            int(SAVEGAMEVERSION),int(SAVEGAMEVERSION_STORAGE_OVERFLOW_RECOVERY-1),int(tail.getDataLength()));
    }

    // --- No income, no emergency: a bank that is not filling is not overflowing.
    if(!game.isCitySimEnabled()) {
        const int savedSpice=bot->lastCalculatedSpice;
        bot->storageOverflowRecovery=false;
        bot->lastCalculatedSpice=0;
        decide(90);
        bot->lastCalculatedSpice=savedSpice;
        require(!bot->storageOverflowRecovery,"Recovery latched without any spice or tax income");
    }

    // --- Ahead of the optional rules and holds: StorageCapacity off, EconomyFirst A (the Air dev
    //     build's switch), both CityCapitalPacing levels and no SiloFillPercent backstop.
    {
        const auto savedConfig=bot->configOverride;
        auto config=std::make_shared<QuantBotConfig>(bot->botConfig());
        bot->configOverride=config;
        try {
            struct Arm {const char* name; bool storage; bool economyFirst; int pacing;};
            for(const Arm arm:{Arm{"storage_off",false,false,2},Arm{"economy_first_a",true,true,2},
                    Arm{"storage_off_economy_first_a",false,true,1},Arm{"pacing_off",true,false,0}}) {
                config->force.storageCapacity=arm.storage;
                config->force.economyFirst=arm.economyFirst;
                config->force.economyFirstUnitPacing=0;config->force.economyFirstTurrets=false;
                config->force.cityCapitalPacing=arm.pacing;config->force.siloFillPercent=0;
                bot->storageOverflowRecovery=false;
                const int orders=decide(90);
                SDL_Log("SILO_RECOVERY_ARM: name=%s silo_orders=%d latched=%d",arm.name,orders,
                    int(bot->storageOverflowRecovery));
                require(orders==1 && bot->storageOverflowRecovery,"An optional storage rule or hold kept the Silo back");
            }
        } catch(...) {bot->configOverride=savedConfig;throw;}
        bot->configOverride=savedConfig;
    }

    // --- Parallel yards: one recovery Silo between them, never one each.
    if(yards().size()<2) placeAt(Structure_ConstructionYard);
    require(yards().size()>=2,"No second yard for the parallel fixture");
    bot->storageOverflowRecovery=false;
    const int parallelOrders=decide(95);
    require(bot->storageOverflowRecovery && parallelOrders==1,"Parallel yards duplicated or omitted the recovery Silo");
    SDL_Log("SILO_RECOVERY_PARALLEL_PASS: yards=%zu silo_orders=%d",yards().size(),parallelOrders);

    // --- The real game: from 90% the partner pays for, builds and places a Silo by itself.
    clearOrders();
    bot->storageOverflowRecovery=false;
    fill(90);
    const int capacityBefore=house->getCapacity();
    const int silosBefore=house->getNumItems(Structure_Silo);
    const Uint32 start=game.getGameCycleCount();
    const Uint32 deadline=start+MILLI2CYCLES(240000);
    Uint32 latchedAt=0,orderedAt=0;
    while(house->getNumItems(Structure_Silo)==silosBefore && game.getGameCycleCount()<deadline && !game.finished) {
        game.updateGameState();
        if(!latchedAt && bot->storageOverflowRecovery) latchedAt=game.getGameCycleCount();
        if(!orderedAt && siloOrders()>0) orderedAt=game.getGameCycleCount();
        require(house->getEarnedCredits()<=FixPoint(house->getCapacity()),"Earned credits exceeded the store");
    }
    const Uint32 placedAt=game.getGameCycleCount();
    SDL_Log("SILO_RECOVERY_GAME: house=%d capacity=%d->%d silos=%d->%d latched_cycle=%u ordered_cycle=%u "
        "placed_cycle=%u start=%u bound=%u",houseID,capacityBefore,house->getCapacity(),silosBefore,
        house->getNumItems(Structure_Silo),latchedAt,orderedAt,placedAt,start,deadline);
    require(latchedAt>0,"The real game never latched required recovery at 90%");
    require(orderedAt>0 && orderedAt>=latchedAt,"The real game never queued the recovery Silo");
    require(house->getNumItems(Structure_Silo)>silosBefore,"The recovery Silo was not placed within four minutes");
    require(house->getCapacity()>=capacityBefore+siloCapacity,"The placed Silo did not add its storage");

    // --- Spice that would have been destroyed is banked: a full harvester load now fits whole.
    const FixPoint headroom=FixPoint(house->getCapacity())-house->getEarnedCredits();
    require(headroom>=HARVESTERMAXSPICE,"The store still has no room for one harvester load");
    const FixPoint storedBefore=house->getStoredCredits();
    house->addCredits(HARVESTERMAXSPICE,true);
    require(house->getStoredCredits()-storedBefore==HARVESTERMAXSPICE,"A harvester load was partly destroyed");
    SDL_Log("SILO_RECOVERY_BANK_PASS: load=%d headroom=%d banked=%d",HARVESTERMAXSPICE,headroom.lround(),
        (house->getStoredCredits()-storedBefore).lround());

    // --- Campaign opponents get the rule too (Stefan, 2026-11-29, asked "Should campaign enemies get the silo
    //     rule?": "yes"): from 90% an opponent's own game latches, orders and places a Silo.
    QuantBot* enemyBot=nullptr;House* enemy=nullptr;
    for(int h=0;h<NUM_HOUSES && !enemyBot;++h) {
        House* other=game.getHouse(h);
        if(!other || other==house) continue;
        for(const auto& player:other->getPlayerList())
            if(auto* candidate=dynamic_cast<QuantBot*>(player.get());candidate && candidate->isCampaignEnemy()) {
                enemyBot=candidate;enemy=other;break;
            }
    }
    require((enemyBot!=nullptr)==bot->campaignPolicyApplies(),
        "A campaign fixture has no campaign opponent QuantBot, or a custom game has one");
    if(enemyBot) {
        auto enemySilos=[&] {
            int silos=0;
            for(auto* structure:structureList) if(structure->getOwner()==enemy && structure->isABuilder())
                for(const auto& order:static_cast<BuilderBase*>(structure)->getProductionQueue())
                    silos+=order.itemID==Structure_Silo;
            return silos;
        };
        bool enemyYard=false,enemyOffers=false,enemySite=false;
        for(auto* structure:structureList)
            if(structure->getOwner()==enemy && structure->getItemID()==Structure_ConstructionYard) {
                auto* builder=static_cast<BuilderBase*>(structure);
                while(builder->getProductionQueueSize()) builder->doCancelItem(builder->getCurrentProducedItem());
                builder->upgrading=false;
                enemyYard=true;
                enemyOffers|=enemyBot->campaignAvailableToBuild(builder,Structure_Silo);
                enemyBot->planningBuilder=builder->getObjectID();enemyBot->clearPlacementCache();
                enemySite|=enemyBot->findPlaceLocation(Structure_Silo).isValid();
            }
        enemyBot->planningBuilder=NONE_ID;enemyBot->clearPlacementCache();
        const int enemyCapacity=enemy->getCapacity();
        SDL_Log("SILO_RECOVERY_CAMPAIGN_FIXTURE: house=%d difficulty=%d yard=%d offers_silo=%d silo_site=%d capacity=%d "
            "refineries=%d harvesters=%d silos=%d power=%d",enemy->getHouseID(),int(enemyBot->difficulty),int(enemyYard),
            int(enemyOffers),int(enemySite),enemyCapacity,enemy->getNumItems(Structure_Refinery),
            enemy->getNumItems(Unit_Harvester),enemy->getNumItems(Structure_Silo),int(enemy->hasPower()));
        require(enemyYard && enemyCapacity>0,"The campaign opponent has no Construction Yard or no storage");
        require(enemyOffers,"The campaign opponent's yard does not offer a Silo");
        // The Dune City campaign opponent's authored base is full (no free Silo footprint); it still latches, and
        // the vanilla campaign carries the order and placement.
        require(enemySite || game.isCitySimEnabled(),"The vanilla campaign opponent has no Silo site to exercise");
        enemy->startingCredits=0;enemy->cityCredits=0;
        enemy->storedCredits=FixPoint(enemyCapacity*90)/100;
        enemyBot->storageOverflowRecovery=false;
        const int enemySilosBefore=enemy->getNumItems(Structure_Silo);
        const Uint32 enemyStart=game.getGameCycleCount();
        const Uint32 enemyDeadline=enemyStart+MILLI2CYCLES(240000);
        Uint32 enemyLatchedAt=0,enemyOrderedAt=0;
        while(enemy->getNumItems(Structure_Silo)==enemySilosBefore && game.getGameCycleCount()<enemyDeadline
                && !game.finished && (enemySite || !enemyLatchedAt)) {
            game.updateGameState();
            if(!enemyLatchedAt && enemyBot->storageOverflowRecovery) enemyLatchedAt=game.getGameCycleCount();
            if(!enemyOrderedAt && enemySilos()>0) enemyOrderedAt=game.getGameCycleCount();
        }
        SDL_Log("SILO_RECOVERY_CAMPAIGN_ENEMY: house=%d capacity=%d->%d silos=%d->%d latched_cycle=%u ordered_cycle=%u "
            "placed_cycle=%u start=%u bound=%u",enemy->getHouseID(),enemyCapacity,enemy->getCapacity(),enemySilosBefore,
            enemy->getNumItems(Structure_Silo),enemyLatchedAt,enemyOrderedAt,game.getGameCycleCount(),enemyStart,
            enemyDeadline);
        require(enemyLatchedAt>0,"The campaign opponent never latched required recovery at 90%");
        if(!enemySite) {
            SDL_Log("SILO_RECOVERY_CAMPAIGN_NO_SITE: house=%d latched_cycle=%u",enemy->getHouseID(),enemyLatchedAt);
        } else {
            require(enemyOrderedAt>0 && enemyOrderedAt>=enemyLatchedAt,"The campaign opponent never queued the recovery Silo");
            require(enemy->getNumItems(Structure_Silo)>enemySilosBefore,
                "The campaign opponent's recovery Silo was not placed within four minutes");
            require(enemy->getCapacity()>=enemyCapacity+data[Structure_Silo][enemy->getHouseID()].capacity,
                "The campaign opponent's Silo did not add its storage");
        }
    }
    SDL_Log("SILO_RECOVERY_OK: mod=%s city=%d shared=1",ModManager::instance().getActiveModName().c_str(),
        int(game.isCitySimEnabled()));
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=silo_recovery outcome=passed");
}
