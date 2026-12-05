// Native economy consumers: legitimate shared sightings, paid construction and real city orders.
#include <structures/ConstructionYard.h>
#include <structures/ZoneStructure.h>
#include <players/QuantBotBuildPass.h>
namespace EconomyKnowledgeProbe {
using namespace MissionKnowledgeProbe;
using TeamKnowledgeProbe::move;

const Coord home(30,30), wind(30,25), near(20,30), far(43,30);
const Coord refinerySize = getStructureSize(Structure_Refinery), yardSize = getStructureSize(Structure_ConstructionYard);
const Coord west(home.x-BUILDRANGE-refinerySize.x+1,home.y), east(home.x+yardSize.x-1+BUILDRANGE,home.y);
GameInitSettings scenario(int kind) { // capture, bloom, raid, refinery shores
    auto init = specializedInit(kind == 3 ? "vanilla" : "dunecity", HOUSE_HARKONNEN, false);
    auto options = init.getGameOptions(); auto map = init.getFiledata();
    if (kind == 3) {
        options.concreteRequired = false;
        for (int y=0; y<64; ++y) {
            std::string row(64,'-');
            for (const auto& [at,size] : {std::pair{home,yardSize}, std::pair{west,refinerySize}, std::pair{east,refinerySize},
                    std::pair{wind,getStructureSize(Structure_WindTrap)}, std::pair{Coord(56,54),yardSize}})
                if (y>=at.y && y<at.y+size.y) row.replace(at.x,size.x,std::string(size.x,'%'));
            if (y==near.y) { row[near.x]='~'; row[far.x]='~'; }
            char key[16]; std::snprintf(key,sizeof(key),"%03d=",y); map.replace(map.find(key)+4,64,row);
        }
        const auto record=map.find("ID000=");
        map.replace(record,map.find('\n',record)-record,"ID000=Harkonnen,Const Yard,256,1950");
    } else {
        options.garrisoningAndCapturing=true;
        for (int y=kind ? 16 : 20; y<=(kind ? 47 : 20); ++y) {
            char key[16]; std::snprintf(key,sizeof(key),"%03d=",y);
            map.replace(map.find(key)+4+(kind ? 16 : 0),kind ? 32 : 64,std::string(kind ? 32 : 64,kind==2 && y<18 ? '~' : '-'));
        }
        if (kind) { // Genuine autonomous seats, not a scope override or a second roster factory.
            options.immortalHumanPlayer=false; init.setHouseID(HOUSE_INVALID);
            auto seats=init.getHouseInfoList(); init.clearHouseInfo();
            for (auto& seat : seats) {
                if (seat.houseID==HOUSE_HARKONNEN) seat.playerInfoList.erase(seat.playerInfoList.begin()+1,seat.playerInfoList.end());
                else seat.playerInfoList.front().playerName=settings.general.playerName;
                init.addHouseInfo(seat);
            }
        }
        if (kind==1) map[map.find("036=")+4+24]='O';
    }
    init.setScenarioData(map); init.setGameOptions(options); return init;
}
UnitBase* rallied(NativeWorld& w, Uint32 item, Coord from, Coord to) {
    auto* actor=w.own->createUnit(item); require(actor,"Native economy actor creation failed"); actor->deploy(from);
    completedBotMove(*w.game,*w.bot,*actor,to); return actor;
}
template<class W> ConstructionYard* yard(W& w) {
    for (const auto* structure : structureList)
        if (structure->getOwner()==w.own && structure->getItemID()==Structure_ConstructionYard)
            return const_cast<ConstructionYard*>(static_cast<const ConstructionYard*>(structure));
    throw std::runtime_error("Economy fixture lost its native yard");
}
// Use the complete capital/production entry; cancel its newly accepted, still-unpaid comparison orders.
template<class W> Uint32 counter(W& w) {
    auto* cy=yard(w);
    require(cy->getProductionQueueSize()==0,"Counter comparison requires its native yard to be idle");
    w.bot->build(0); Uint32 selected=NONE_ID;
    while (cy->getProductionQueueSize()>0) {
        const int before=cy->getProductionQueueSize();
        const Uint32 item=cy->getProductionQueue().front().itemID;
        if (item==Structure_RocketTurret) selected=item;
        w.bot->doCancelItem(cy,item);
        require(cy->getProductionQueueSize()==before-1,"Native comparison order cancellation failed");
    }
    return selected;
}
// Exclude unrelated concrete unlocks, with the same real native prerequisites in every air arm.
template<class W> void airBase(W& w) {
    auto options=w.game->getGameInitSettings().getGameOptions(); options.concreteRequired=false;
    w.game->gameInitSettings.setGameOptions(options);
    for (const Coord at : {Coord(8,12),Coord(12,12)}) place(*w.own,Structure_WindTrap,at);
    place(*w.own,Structure_Radar,Coord(12,8));
}
void counterAir() {
    World w(true,true); airBase(w); const int team=w.own->getTeamID(); auto* cy=yard(w);
    const Coord hiddenAt(56,20); auto* unknown=spawn(*w.enemy,Unit_Ornithopter,hiddenAt);
    require(!observes(*unknown,team) && counter(w)==NONE_ID && !cy->isUpgrading(),"Unknown aircraft triggered counter-air");
    unknown->destroy(); move(*w.game,*w.scout,Coord(39,38));
    auto* factory=place(*w.enemy,Structure_HighTechFactory,Coord(39,40));
    auto* aircraft=spawn(*w.enemy,Unit_Ornithopter,Coord(40,38)); aircraft->doSetAttackMode(STOP);
    until(*w.game,2000,[&] { return observes(*aircraft,team) && observes(*factory,team); },"Counter-air positives were never seen");
    const int credits=w.own->getCredits(); w.bot->build(0);
    require(cy->isUpgrading(),"Seen wing did not start its native yard upgrade");
    const Uint32 end=w.game->getGameCycleCount()+MILLI2CYCLES(360000); bool selected=false;
    while (!w.own->getNumItems(Structure_RocketTurret) && w.game->getGameCycleCount()<end) {
        if (w.game->getGameCycleCount()%25==0) { w.bot->build(0); selected |= cy->getCurrentProducedItem()==Structure_RocketTurret; }
        w.game->updateGameState();
    }
    require(selected && w.own->getNumItems(Structure_RocketTurret)>0 && w.own->getCredits()<credits
        && cy->getCurrentUpgradeLevel()>=2,"Counter-air failed full native upgrade/payment/placement");
    move(*w.game,*w.scout,Coord(38,4));
    until(*w.game,30000,[&] { return !observes(*aircraft,team) && !observes(*factory,team); },"Counter-air controls never fogged");
    const auto remembered=contact(w.bot->knownEnemyKnowledge(),aircraft->getObjectID());
    require(counter(w)==Structure_RocketTurret,"Remembered wing lost its unfilled second emplacement");
    aircraft->setHealth(aircraft->getMaxHealth()/2); auto* extra=spawn(*w.enemy,Unit_Ornithopter,hiddenAt);
    advance(*w.game,100);
    require(!observes(*extra,team) && counter(w)==Structure_RocketTurret,"Hidden HP/count changed remaining counter build");
    frozen(w.bot->knownEnemyKnowledge(),remembered);
    aircraft->destroy(); extra->destroy(); factory->destroy(); advance(*w.game,100);
    require(counter(w)==Structure_RocketTurret,"Hidden death erased remaining counter build");
    advance(*w.game,ForceConcentrationPolicy::kSightingMemoryMs+1000);
    require(counter(w)==NONE_ID && w.bot->enemyAirCapable(),"Mobile expiry lost build release or remembered factory capacity");
    spawn(*w.own,Unit_Launcher,Coord(40,37)); // Five-tile sight covers the whole 3x2 factory footprint.
    until(*w.game,5000,[&] { return !w.bot->enemyAirCapable(); },"Seen empty factory retained air-capacity planning");
    SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=counter_air full_paid_placement=1 hidden_equal=1 expiry_static_disproof=1");
}
void occupancy() {
    TeamKnowledgeProbe::AlliedWorld w; airBase(w); const Coord site(24,8);
    auto* allied=place(*w.ally,Structure_HighTechFactory,Coord(16,16));
    spawn(*w.ally,Unit_Ornithopter,Coord(18,16)); spawn(*w.own,Unit_Ornithopter,Coord(8,14));
    require(!w.bot->enemyAirCapable() && counter(w)==NONE_ID && !yard(w)->isUpgrading(),"Own/allied air triggered enemy orders");
    const auto* mcv=static_cast<const MCV*>(w.scout); const bool before=w.bot->mcvSiteUsable(mcv,site);
    auto* hidden=place(*w.enemy,Structure_WindTrap,site); advance(*w.game,100);
    require(before && !observes(*hidden,w.own->getTeamID()) && w.bot->mcvSiteUsable(mcv,site)
        && w.bot->planningHasStructure(currentGameMap->getTile(allied->getLocation()))
        && !currentGameMap->okayToPlaceStructure(site.x,site.y,2,2,false,nullptr),"Hidden colony/allied planning bypassed native occupancy");
    hidden->destroy(); advance(*w.game,100);
    require(w.bot->mcvSiteUsable(mcv,site),"Hidden demolition changed colony eligibility");
    SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=occupancy allied_preserved=1 hidden_equal=1 native_rejection=1");
}
void parks() {
    NativeWorld w(specializedInit("dunecity",HOUSE_HARKONNEN,false),HOUSE_HARKONNEN); const int team=w.own->getTeamID();
    const Coord at(30,32); auto value=[&] { return w.bot->knownParkTerrain().valueAt(at.x,at.y); };
    auto* scout=spawn(*w.own,Unit_MCV,Coord(38,4)); const int baseline=value();
    auto* park=place(*w.enemy,Structure_Park,at); advance(*w.game,100);
    require(!observes(*park,team) && value()==baseline,"Unknown Park entered source projection");
    move(*w.game,*scout,Coord(30,30));
    until(*w.game,2000,[&] { return observes(*park,team); },"Enemy Park was never seen");
    const int seen=value(); require(seen>baseline,"Seen Park contributed no land value");
    move(*w.game,*scout,Coord(38,4));
    until(*w.game,30000,[&] { return !observes(*park,team); },"Enemy Park never fogged");
    park->destroy(); advance(*w.game,100); require(value()==seen,"Hidden Park removal changed remembered contribution");
    move(*w.game,*scout,Coord(30,30));
    until(*w.game,5000,[&] { return value()==baseline; },"Seen empty Park retained source contribution");
    SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=park unknown_excluded=1 seen_remembered_disproved=1");
}
void refinery() {
    NativeWorld w(scenario(3),HOUSE_HARKONNEN); place(*w.own,Structure_WindTrap,wind); auto* cy=yard(w);
    auto* scout=spawn(*w.own,Unit_MCV,near+Coord(0,-2)); const int team=w.own->getTeamID();
    auto recorded=[&](Coord at,bool positive) {
        const auto& terrain=w.bot->knownEnemyKnowledge().terrain; const auto found=terrain.find({at.y,at.x});
        return found!=terrain.end() && QuantBotKnowledge::recent(found->second,w.game->getGameCycleCount())
            && (positive ? found->second.spice>0 : found->second.spice==0);
    };
    until(*w.game,20000,[&] { return recorded(near,true); },"Near field was never naturally recorded");
    completedBotMove(*w.game,*w.bot,*scout,far+Coord(0,-2));
    until(*w.game,20000,[&] { return recorded(far,true); },"Far field was never naturally recorded");
    completedBotMove(*w.game,*w.bot,*scout,Coord(30,4));
    until(*w.game,30000,[&] { return !tileSeen(near,team) && !tileSeen(far,team); },"Resource controls never fogged");
    auto choice=[&] { w.bot->resetBuildPass(); return w.bot->findPlaceLocation(Structure_Refinery); };
    require(cy->isAvailableToBuild(Structure_Refinery)
        && currentGameMap->okayToPlaceStructure(west.x,west.y,refinerySize.x,refinerySize.y,false,w.own)
        && currentGameMap->okayToPlaceStructure(east.x,east.y,refinerySize.x,refinerySize.y,false,w.own)
        && choice()==west,"Refinery lacked two native shores or chose wrong field");
    currentGameMap->getTile(near)->setSpice(0); advance(*w.game,100);
    require(recorded(near,true) && choice()==west,"Hidden depletion changed remembered refinery shore");
    completedBotMove(*w.game,*w.bot,*scout,near+Coord(0,-2));
    until(*w.game,20000,[&] { return recorded(near,false); },"Natural field recheck missed depletion");
    const Coord selected=choice(); require(selected==east && recorded(far,true),"Rechecked depletion did not change refinery shore");
    const int credits=w.own->getCredits(); w.bot->doProduceItem(cy,Structure_Refinery);
    require(cy->getCurrentProducedItem()==Structure_Refinery && cy->getProductionQueueSize()==1,"Native refinery queue rejected");
    until(*w.game,180000,[&] { return cy->isWaitingToPlace(); },"Native refinery production never completed");
    require(w.bot->doPlaceStructure(cy,selected.x,selected.y) && w.own->getCredits()<credits
        && w.own->getNumItems(Structure_Refinery)==1 && currentGameMap->getTile(selected)->getOwner()==w.own->getHouseID(),
        "Rechecked refinery failed native payment/placement");
    SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=refinery hidden_shore_equal=1 recheck_changes_shore=1 paid_placed=1");
}
void captures() {
    for (const bool beachhead : {false,true}) for (const bool remembered : {false,true}) {
        NativeWorld w(scenario(0),HOUSE_HARKONNEN); const int team=w.own->getTeamID();
        auto config=std::make_shared<QuantBotConfig>(w.bot->botConfig()); config->force.infantryBeachhead=beachhead; w.bot->configOverride=config;
        auto* scout=spawn(*w.own,Unit_MCV,Coord(30,30));
        auto* zone=static_cast<ZoneStructure*>(place(*w.enemy,Structure_ZoneResidential,Coord(30,32)));
        auto* crew=rallied(w,Unit_Trooper,Coord(24,26),Coord(26,27));
        auto* human=spawn(*w.own,Unit_Soldier,Coord(10,14)); auto* unknown=spawn(*w.own,Unit_Soldier,Coord(10,16));
        auto& player=humanFor(*w.own); moveCommand(player,*human,Coord(14,14)); queueMove(player,*human,Coord(16,14));
        unknown->doMove2Pos(14,16,true);
        until(*w.game,2000,[&] { return observes(*zone,team); },"Capture zone was never seen");
        const Uint32 id=contact(w.bot->knownEnemyKnowledge(),zone->getObjectID()).id;
        require(ZoneStructure::garrisonsEnabled(),"Native city capture rule disabled");
        auto tick=[&] {
            w.bot->setRole(AIRole::Both);
            if (beachhead) w.bot->updateInfantryBeachhead(); else w.bot->updateZoneGarrisons();
            w.bot->setRole(AIRole::Off);
        };
        auto edge=[&] {
            QuantBot::BuildPass pass(0); w.bot->scanTurretFront(pass,false,false,false,false,false);
            return w.bot->turretFrontPlan.edge;
        };
        Coord goal=Coord::Invalid();
        if (remembered) {
            move(*w.game,*scout,Coord(34,24));
            until(*w.game,30000,[&] { return !observes(*zone,team); },"Capture zone never fogged");
            goal=contact(w.bot->knownEnemyKnowledge(),id).location;
            require(goal==Coord(30,32) && edge()==24,"Remembered zone lost its footprint/front");
        }
        const auto humanOrder=orderBytes(*human), unknownOrder=orderBytes(*unknown); tick();
        require(orderBytes(*human)==humanOrder && orderBytes(*unknown)==unknownOrder,"City controller commandeered Human/Unknown orders");
        if (!remembered) {
            require(crew->getAttackMode()==CAPTURE && crew->target.getObjectID()==id,"Seen zone received no native capture");
            until(*w.game,30000,[&] { tick(); return zone->getOwner()==w.own; },"Native city capture never changed ownership");
        } else {
            const auto saved=contact(w.bot->knownEnemyKnowledge(),id);
            auto walking=[&] { return crew->target.getObjectID()==NONE_ID && crew->getDestination()==goal; };
            require(walking(),"Remembered zone received live lock or no recon walk");
            const auto order=orderBytes(*crew); w.bot->doMove2Pos(crew,2,2,true,"unrelated_wave");
            require(orderBytes(*crew)==order,"Another controller stole remembered-zone recon");
            zone->setHealth(zone->getMaxHealth()/2); tick(); require(walking() && edge()==24,"Hidden zone HP changed capture/front");
            zone->destroy(); advance(*w.game,32); tick(); frozen(w.bot->knownEnemyKnowledge(),saved);
            require(walking() && edge()==24,"Hidden zone death pruned capture/front goal");
            until(*w.game,30000,[&] { tick(); return !w.bot->knownEnemyKnowledge().contacts.count(id); },"Native recon never disproved empty zone");
            require(edge()!=24,"Disproved zone retained turret front");
        }
        SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=capture beachhead=%d remembered=%d native_progress=1 human_unknown_preserved=1",int(beachhead),int(remembered));
    }
}
void raid() {
    NativeWorld w(scenario(2),HOUSE_HARKONNEN); const int team=w.own->getTeamID();
    auto* actor=rallied(w,Unit_Quad,Coord(20,40),Coord(21,40));
    auto* unknown=spawn(*w.own,Unit_Quad,Coord(20,44)); auto* held=spawn(*w.own,Unit_Quad,Coord(18,44));
    auto* worker=spawn(*w.enemy,Unit_Harvester,Coord(36,40)); auto* scout=spawn(*w.own,Unit_MCV,Coord(36,38));
    until(*w.game,2000,[&] { return observes(*worker,team); },"Raid worker was never seen");
    const Coord last=contact(w.bot->knownEnemyKnowledge(),worker->getObjectID()).location;
    move(*w.game,*scout,Coord(44,24));
    until(*w.game,30000,[&] { return !observes(*worker,team); },"Raid worker never fogged");
    advance(*w.game,4*60000); unknown->doMove2Pos(20,46,true); // Genuine duel raid window, within mobile TTL.
    const auto unknownOrder=orderBytes(*unknown), heldOrder=orderBytes(*held); w.bot->setRole(AIRole::Both);
    require(w.bot->duelOpeningRaider(actor) && !w.bot->raidWithStyle(unknown) && !w.bot->raidWithStyle(held)
        && orderBytes(*unknown)==unknownOrder && orderBytes(*held)==heldOrder,"Raid scope/Unknown moving-HOLD protection failed");
    require(w.bot->raidWithStyle(actor) && actor->target.getObjectID()==NONE_ID && actor->getDestination()==last,
        "Remembered economic goal received live lock or no recon");
    w.bot->setRole(AIRole::Off); const auto health=worker->getHealth();
    until(*w.game,30000,[&] { w.bot->raidWithStyle(actor); return worker->getHealth()<health; },"Native raid never reacquired/damaged worker");
    require(actor->target.getObjectID()==worker->getObjectID(),"Raid damage lacked reacquired native attack");
    SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=raid remembered_walk=1 reacquired_damage=1 unknown_preserved=1");
}
void blooms() {
    const Coord bloom(24,36), old(31,36); const std::string path="economy-knowledge-bloom-roundtrip.dls";
    auto enable=[](QuantBot& bot) { auto config=std::make_shared<QuantBotConfig>(bot.botConfig()); config->force.spiceBloomHarvest=1; bot.configOverride=config; };
    auto fire=[&](Game& game,QuantBot& bot,Uint32 shooterID) {
        auto* shooter=dynamic_cast<UnitBase*>(game.getObjectManager().getObject(shooterID));
        require(shooter && !tileSeen(old,bot.getHouse()->getTeamID()) && bot.knownSpiceAmount(old)==0,"Bloom continuation lost remembered zero");
        claimed(game,*shooter,bot); const Uint32 start=game.getGameCycleCount(); bot.setRole(AIRole::Both);
        require(bot.spiceBloomHarvestScope() && bot.orderSpiceBloomShot({}) && shooter->getAttackPos()==bloom,"Hidden spice changed fresh-bloom dispatch");
        bot.setRole(AIRole::Off); const auto order=orderBytes(*shooter);
        until(game,30000,[&] { return !currentGameMap->getTile(bloom)->isSpiceBloom(); },"Native shot never burst bloom");
        require(shooter->getHealth()>0 && currentGameMap->getTile(bloom)->isSpice(),"Native bloom lost shooter or spice");
        return std::tuple{order,game.getGameCycleCount()-start,shooter->getHealth().lround(),currentGameMap->getTile(bloom)->getSpice().lround()};
    };
    for (const bool spice : {false,true}) {
        Uint32 shooterID; std::string memory; std::tuple<std::string,Uint32,int,int> live;
        {
            NativeWorld w(scenario(1),HOUSE_HARKONNEN); enable(*w.bot); const int team=w.own->getTeamID();
            spawn(*w.own,Unit_Harvester,Coord(10,33)); place(*w.own,Structure_Refinery,Coord(12,35));
            for (const Coord at : {Coord(22,33),Coord(22,39)}) spawn(*w.own,Unit_Launcher,at);
            auto* scout=spawn(*w.own,Unit_MCV,Coord(33,36));
            until(*w.game,10000,[&] { return tileSeen(bloom,team) && tileSeen(old,team)
                && w.bot->knownEnemyKnowledge().observedBlooms().size()==1
                && w.bot->knownEnemyKnowledge().spiceAmount(old,w.game->getGameCycleCount())==0; },"Native terrain sight missed bloom/zero");
            w.bot->setRole(AIRole::Both);
            require(w.bot->spiceBloomHarvestScope() && !w.bot->orderSpiceBloomShot({})
                && w.bot->knownEnemyKnowledge().observedBlooms().size()==1 && w.bot->knownSpiceAmount(old)==0,"Bloom memory/scope or no-shooter control failed");
            w.bot->setRole(AIRole::Off); move(*w.game,*scout,Coord(40,24));
            until(*w.game,30000,[&] { return !tileSeen(old,team); },"Remembered zero never fogged");
            currentGameMap->getTile(old)->setSpice(spice ? 10000 : 0);
            auto* shooter=rallied(w,Unit_Soldier,Coord(14,36),Coord(16,36));
            until(*w.game,10000,[&] { return shooter->getLocation()==Coord(16,36) && !shooter->isMoving() && !shooter->wasForced(); },"Bloom rally never settled"); advance(*w.game,100);
            shooterID=shooter->getObjectID(); memory=ledgerBytes(*w.game);
            require(w.game->saveGame(path),"Native bloom save failed"); live=fire(*w.game,*w.bot,shooterID);
        }
        {
            NativeWorld loaded(GameInitSettings(path),HOUSE_HARKONNEN); require(ledgerBytes(*loaded.game)==memory,"Native load changed bloom/spice observations");
            enable(*loaded.bot);
            require(fire(*loaded.game,*loaded.bot,shooterID)==live,"Save continuation changed bloom order/timing/survivor/yield");
        }
        SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=bloom hidden_spice=%d remembered_zero=1 native_burst=1 save_continue_equal=1",int(spice));
    }
}
void worm() {
    for (const int arm : {0,1,2}) { // Bot ON, Human ON, Human OFF (released lease behaviour).
        NativeWorld w(specializedInit("vanilla",HOUSE_FREMEN,false,true),HOUSE_FREMEN);
        const bool human=arm!=0, honest=arm!=2;
        auto config=std::make_shared<QuantBotConfig>(w.bot->botConfig());
        config->force.palaceWorm=2; config->force.fogHonestSightings=honest; w.bot->configOverride=config;
        auto* palace=dynamic_cast<Palace*>(place(*w.own,Structure_Palace,Coord(10,30)));
        require(palace && palace->usesPalaceWorm(),"Native Fremen Palace worm rule disabled");
        until(*w.game,(palace->getMaxSpecialWeaponTimer()+1)*GAMESPEED_DEFAULT,[&] { return palace->isSpecialWeaponReady(); },"Native Palace never charged");
        const int issuer=human ? humanFor(*w.own).getPlayerID() : w.bot->getPlayerID();
        Command(issuer,CMD_PALACE_SPECIALWEAPON,palace->getObjectID()).executeCommand();
        auto* summoned=Palace::findPalaceWorm(w.own);
        require(summoned && summoned->isPalaceWorm(),"Native Palace Command summoned no worm");
        if (human) {
            Command(issuer,CMD_UNIT_SETMODE,summoned->getObjectID(),STOP).executeCommand();
            advance(*w.game,120100);
            require(summoned->isActive() && !w.bot->humanControls(summoned) && !summoned->wasForced()
                && !summoned->isMoving() && !summoned->hasATarget() && summoned->getOrderQueue().empty()
                && !w.bot->defenceOrdersAllowed(summoned),"Human worm did not reach native idle lease expiry");
        } else {
            // createPalaceWorm's native GUARD accepts the real summon issuer; no test-side claim.
            require(w.bot->defenceOrdersAllowed(summoned),"Bot summon lost its accepted native mission");
        }
        spawn(*w.own,Unit_MCV,Coord(40,30)); auto* prey=spawn(*w.enemy,Unit_Tank,Coord(40,32));
        until(*w.game,2000,[&] { return observes(*prey,w.own->getTeamID()); },"Palace prey was never seen");
        const auto order=orderBytes(*summoned), authority=authorityBytes(*w.game);
        w.bot->managePalaceWorm(summoned);
        if (human && honest) {
            require(orderBytes(*summoned)==order && authorityBytes(*w.game)==authority
                && !w.bot->defenceOrdersAllowed(summoned),"Expired Human lease handed the worm to the bot");
        } else {
            require(summoned->getTarget()==prey,"Bot summon or OFF legacy worm lost its prey order");
            until(*w.game,60000,[&] { return summoned->getKills()>0; },"Native Palace worm never ate legitimate prey");
        }
        SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=worm human=%d honest=%d native_charge_summon=1 lease_expired=%d",int(human),int(honest),int(human));
    }
}
void legacy() {
    for (const bool fog : {false,true}) {
        World w(fog,!fog); airBase(w); auto* aircraft=spawn(*w.enemy,Unit_Ornithopter,Coord(56,20));
        require(!fog || !observes(*aircraft,w.own->getTeamID()),"Legacy hidden-aircraft control was seen"); counter(w);
        require(yard(w)->isUpgrading() && w.game->getQuantBotKnowledge().empty(),"OFF/fog-OFF lost legacy upgrade or did contact work");
        auto* actor=spawn(*w.own,Unit_Quad,Coord(10,20)); auto* worker=spawn(*w.enemy,Unit_Harvester,Coord(30,28));
        advance(*w.game,100);
        require(!w.bot->honestEnemyKnowledgeActive() && w.bot->raidWithStyle(actor)
            && actor->target.getObjectID()==worker->getObjectID() && w.game->getQuantBotKnowledge().empty(),"OFF/fog-OFF lost legacy raid or did contact work");
        SDL_Log("ECONOMY_KNOWLEDGE_CASE: phase=legacy fog=%d native_upgrade_raid=1 no_contact_work=1",int(fog));
    }
}
void run() {
    counterAir(); occupancy(); parks(); refinery(); captures(); raid(); blooms(); worm(); legacy();
    SDL_Log("ECONOMY_KNOWLEDGE_PASS: cases=14");
}
} // namespace EconomyKnowledgeProbe
