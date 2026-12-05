// Native counter-air selection, common purchase admission, payment and placement,
// remembered resource siting and enemy Park sources. No vision, ledger or authority writes.
#include <structures/ConstructionYard.h>
#include <players/QuantBotBuildPass.h>
namespace BuildKnowledgeProbe {
using FogHonestProbe::World;
using FogHonestProbe::require;
using FogHonestProbe::spawn;
using TeamKnowledgeProbe::advance;
using TeamKnowledgeProbe::move;
using TeamKnowledgeProbe::place;
using MissionKnowledgeProbe::observes;
using MissionKnowledgeProbe::until;

template<class W> ConstructionYard* yard(W& w) {
    for (const auto* structure : structureList)
        if (structure->getOwner() == w.own && structure->getItemID() == Structure_ConstructionYard)
            return const_cast<ConstructionYard*>(static_cast<const ConstructionYard*>(structure));
    throw std::runtime_error("Build fixture lost its native yard");
}

template<class W> QuantBot::BuildPass plan(W& w) {
    QuantBot::BuildPass pass(w.bot->militaryUnitValue());
    w.bot->resetBuildPass(); w.bot->planBuildInventory(pass); w.bot->planBuildBudget(pass);
    w.bot->planCityState(pass); w.bot->planStrategicReserve(pass); w.bot->planSpiceEconomy(pass);
    w.bot->planPowerAndYards(pass); w.bot->planCityPopulation(pass); w.bot->planCivicNeedAndTrips(pass);
    w.bot->planUnitMix(pass); w.bot->planCapitalForecast(pass); w.bot->planCityBootstrap(pass);
    w.bot->planOpeningProduction(pass); w.bot->planDefenceCoverage(pass); w.bot->planTechSavings(pass);
    return pass;
}

// The production yard sequence up to and including the counter-air selector. Its
// upgrade branch issues the native yard upgrade itself; dispatch also queues and
// places the selected emplacement through common admission.
template<class W> Uint32 counter(W& w, bool dispatch = false) {
    if (dispatch) {
        auto* cy = yard(w);
        const int before = w.own->getNumItems(Structure_RocketTurret);
        w.bot->build(0);
        return cy->getCurrentProducedItem() == Structure_RocketTurret
            || w.own->getNumItems(Structure_RocketTurret) > before ? Structure_RocketTurret : NONE_ID;
    }
    auto pass = plan(w);
    auto* cy = yard(w);
    QuantBot::BuilderTurn turn(pass.money);
    turn.pStructure = turn.pBuilder = cy;
    w.bot->beginBuilderTurn(pass, turn); w.bot->reserveBuilderCash(pass, turn);
    QuantBot::YardTurn choice;
    choice.pConstYard = cy;
    choice.placeLocations = &w.bot->builderPlaceLocations[cy->getObjectID()];
    w.bot->planYardLanes(pass, turn, choice); w.bot->startYardSelection(pass, turn, choice);
    w.bot->chooseYardAirDefence(pass, turn, choice);
    return choice.itemID;
}

void observedPaidCounter() {
    World w(true, true);
    const int team = w.own->getTeamID();
    auto options = w.game->getGameInitSettings().getGameOptions();
    options.concreteRequired = false; w.game->gameInitSettings.setGameOptions(options);
    place(*w.own, Structure_WindTrap, Coord(8,12));
    place(*w.own, Structure_WindTrap, Coord(12,12));
    place(*w.own, Structure_Radar, Coord(12,8));
    auto* cy = yard(w);
    const Coord hiddenAt(56,20); // Never explored; hidden aircraft exist only between instantaneous checks.
    auto* unknown = spawn(*w.enemy, Unit_Ornithopter, hiddenAt);
    require(!observes(*unknown, team) && counter(w) == NONE_ID && !cy->isUpgrading(),
            "Unknown aircraft caused a native counter-air upgrade/order");
    unknown->destroy(); unknown = nullptr;
    // An idle Ornithopter orbits about 22 tiles round its guard point. From (40,38)
    // that orbit stays on the map, outside Radar sight and out of Rocket range of
    // every turret site within build range of the base.
    move(*w.game, *w.scout, Coord(39,38));
    auto* factory = place(*w.enemy, Structure_HighTechFactory, Coord(39,40));
    auto* aircraft = spawn(*w.enemy, Unit_Ornithopter, Coord(40,38));
    aircraft->doSetAttackMode(STOP);
    until(*w.game, 2000, [&] { return observes(*aircraft, team) && observes(*factory, team); },
          "Counter-air positives were not naturally observed");
    const int credits = w.own->getCredits();
    counter(w, true);
    require(cy->isUpgrading(), "Observed wing failed to start its actual counter-air yard upgrade");
    const Uint32 end = w.game->getGameCycleCount() + MILLI2CYCLES(360000);
    bool selectedRocket = false;
    while (!w.own->getNumItems(Structure_RocketTurret) && w.game->getGameCycleCount() < end) {
        if (w.game->getGameCycleCount() % 25 == 0) selectedRocket |= counter(w, true) == Structure_RocketTurret;
        w.game->updateGameState();
    }
    require(selectedRocket && w.own->getNumItems(Structure_RocketTurret) > 0 && w.own->getCredits() < credits
        && cy->getCurrentUpgradeLevel() >= 2, "Counter-air failed common admission, native payment, production or placement");
    move(*w.game, *w.scout, Coord(38,4));
    until(*w.game, 30000, [&] { return !observes(*aircraft, team) && !observes(*factory, team); },
          "Counter controls did not naturally enter fog");
    const auto remembered = TeamKnowledgeProbe::contact(w.bot->knownEnemyKnowledge(), aircraft->getObjectID());
    require(counter(w) == Structure_RocketTurret, "Remembered wing lost its still-unfilled second counter emplacement");
    aircraft->setHealth(aircraft->getMaxHealth() / 2); // Hidden scenario mutations, not vision.
    auto* extra = spawn(*w.enemy, Unit_Ornithopter, hiddenAt);
    advance(*w.game, 100); // Fresh ledger epochs: hidden changes are re-observed, not cached away.
    require(!observes(*extra, team) && counter(w) == Structure_RocketTurret,
            "Hidden HP/count changes changed the real remaining build choice");
    TeamKnowledgeProbe::frozen(w.bot->knownEnemyKnowledge(), remembered);
    aircraft->destroy(); aircraft = nullptr;
    extra->destroy(); extra = nullptr;
    factory->destroy(); factory = nullptr;
    advance(*w.game, 100);
    require(counter(w) == Structure_RocketTurret, "Hidden aircraft/factory death erased the remaining counter build");
    advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
    require(counter(w) == NONE_ID && w.bot->enemyAirCapable(),
            "Mobile expiry failed to release the build, or erased remembered static factory potential");
    // Native five-tile Launcher sight covers the whole 3x2 footprint without standing
    // on rubble that survivors of the hidden destruction may occupy.
    spawn(*w.own, Unit_Launcher, Coord(40,37));
    until(*w.game, 5000, [&] { return !w.bot->enemyAirCapable(); },
          "Observed empty factory footprint did not release air-capacity planning");
    SDL_Log("BUILD_KNOWLEDGE_CASE: phase=paid_counter observed_upgrade=1 paid_placed=1 hidden_live_dead_equal=1 mobile_expiry=1 static_disproof=1");
}

void occupancyAndAllies() {
    TeamKnowledgeProbe::AlliedWorld w;
    auto* allied = place(*w.ally, Structure_HighTechFactory, Coord(16,16));
    spawn(*w.ally, Unit_Ornithopter, Coord(18,16));
    spawn(*w.own, Unit_Ornithopter, Coord(8,14));
    require(!w.bot->enemyAirCapable() && counter(w) == NONE_ID && !yard(w)->isUpgrading(),
            "Own/allied capacity or aircraft caused an enemy counter-air order");
    // Aircraft reveal nothing; (24,8) lies outside every team structure's and the scout's sight.
    const Coord site(24,8);
    const auto* mcv = static_cast<const MCV*>(w.scout);
    const bool before = w.bot->mcvSiteUsable(mcv, site);
    auto* hidden = place(*w.enemy, Structure_WindTrap, site);
    advance(*w.game, 100);
    require(before && !observes(*hidden, w.own->getTeamID()) && w.bot->mcvSiteUsable(mcv, site)
        && w.bot->planningHasStructure(currentGameMap->getTile(allied->getLocation()))
        && !currentGameMap->okayToPlaceStructure(site.x, site.y, 2, 2, false, nullptr),
        "Unknown occupancy changed colony eligibility, lost allied occupancy, or bypassed native validation");
    hidden->destroy();
    advance(*w.game, 100);
    require(w.bot->mcvSiteUsable(mcv, site), "Hidden demolition changed the colony candidate");
    SDL_Log("BUILD_KNOWLEDGE_CASE: phase=occupancy_allies allied_orders_preserved=1 unknown_candidate_equal=1 native_rejection_preserved=1");
}

void legacyControls() {
    for (const bool fog : {false, true}) {
        World w(fog, !fog);
        auto* unknown = spawn(*w.enemy, Unit_Ornithopter, Coord(56,20));
        require(!fog || !observes(*unknown, w.own->getTeamID()), "Legacy hidden-aircraft control was seen");
        counter(w);
        require(yard(w)->isUpgrading() && w.game->getQuantBotKnowledge().empty(),
                "Flag-OFF/fog-OFF failed its legacy census-driven native upgrade or did contact work");
        SDL_Log("BUILD_KNOWLEDGE_CASE: phase=legacy fog=%d actual_upgrade=1 no_contact_work=1", int(fog));
    }
}

// A DuneCity Park is a 1x1 +15 land-value source with no survivors (InfSpawnProp=0).
void parkMemory() {
    MissionKnowledgeProbe::NativeWorld w(MissionKnowledgeProbe::specializedInit("dunecity", HOUSE_HARKONNEN, false),
                                         HOUSE_HARKONNEN);
    const int team = w.own->getTeamID();
    const Coord at(30,32);
    auto value = [&] { return w.bot->knownParkTerrain().valueAt(at.x, at.y); };
    auto* scout = spawn(*w.own, Unit_MCV, Coord(38,4));
    const int baseline = value();
    auto* park = place(*w.enemy, Structure_Park, at);
    advance(*w.game, 100);
    require(!observes(*park, team) && value() == baseline, "Unknown enemy Park entered the park-source projection");
    move(*w.game, *scout, Coord(30,30));
    until(*w.game, 2000, [&] { return observes(*park, team); }, "Enemy Park was not naturally seen");
    const int seen = value();
    require(seen > baseline, "Observed enemy Park did not contribute its land-value source");
    move(*w.game, *scout, Coord(38,4));
    until(*w.game, 30000, [&] { return !observes(*park, team); }, "Enemy Park did not naturally enter fog");
    park->destroy(); park = nullptr; // Hidden removal.
    advance(*w.game, 100);
    require(value() == seen, "Hidden Park removal changed its remembered contribution");
    move(*w.game, *scout, Coord(30,30));
    until(*w.game, 5000, [&] { return value() == baseline; }, "Observed empty Park tile did not disprove its contribution");
    SDL_Log("BUILD_KNOWLEDGE_CASE: phase=park_memory hidden_absent=1 seen=1 remembered=1 disproved=1");
}

void rememberedResourceSiting() {
    auto setup = MissionKnowledgeProbe::specializedInit("vanilla", HOUSE_HARKONNEN, false);
    auto options = setup.getGameOptions(); options.concreteRequired = false;
    auto map = setup.getFiledata();
    const Coord home(30,30), wind(30,25), near(20,30), far(43,30);
    const Coord size = getStructureSize(Structure_Refinery), yardSize = getStructureSize(Structure_ConstructionYard);
    const Coord west(home.x-BUILDRANGE-size.x+1,home.y), east(home.x+yardSize.x-1+BUILDRANGE,home.y);
    for (int y=0; y<64; ++y) {
        std::string row(64,'-');
        for (const auto& [at, span] : {std::pair{home,yardSize}, std::pair{west,size}, std::pair{east,size},
                std::pair{wind,getStructureSize(Structure_WindTrap)}, std::pair{Coord(56,54),yardSize}})
            if (y>=at.y && y<at.y+span.y) row.replace(at.x,span.x,std::string(span.x,'%'));
        if (y==near.y) { row[near.x]='~'; row[far.x]='~'; }
        char key[16]; std::snprintf(key,sizeof(key),"%03d=",y);
        map.replace(map.find(key)+4,64,row);
    }
    const auto record = map.find("ID000=");
    map.replace(record,map.find('\n',record)-record,"ID000=Harkonnen,Const Yard,256,1950");
    GameInitSettings init("build-resource-knowledge.ini",map,true,options);
    init.randomSeed=42; init.setMultiplePlayersPerHouse(true); init.setHouseID(HOUSE_HARKONNEN);
    for (const auto& seat : setup.getHouseInfoList()) init.addHouseInfo(seat);
    MissionKnowledgeProbe::NativeWorld w(init,HOUSE_HARKONNEN);
    place(*w.own,Structure_WindTrap,wind);
    auto* cy=yard(w);
    auto* scout=spawn(*w.own,Unit_MCV,near+Coord(0,-2));
    const int team=w.own->getTeamID();
    auto recorded = [&](Coord at, bool positive) {
        const auto& terrain=w.bot->knownEnemyKnowledge().terrain;
        const auto found=terrain.find({at.y,at.x});
        return found!=terrain.end() && QuantBotKnowledge::recent(found->second,w.game->getGameCycleCount())
            && (positive ? found->second.spice>0 : found->second.spice==0);
    };
    until(*w.game,20000,[&] { return recorded(near,true); },"Near resource was not earned through natural sight");
    auto travel = [&](Coord at) {
        MissionKnowledgeProbe::moveCommand(*w.bot,*scout,at);
        until(*w.game,90000,[&] { return scout->getLocation()==at; },"Resource scout's accepted move never arrived");
    };
    travel(far+Coord(0,-2));
    until(*w.game,20000,[&] { return recorded(far,true); },"Far resource was not earned through natural sight");
    travel(Coord(30,4));
    until(*w.game,30000,[&] { return !TeamKnowledgeProbe::tileSeen(near,team)
        && !TeamKnowledgeProbe::tileSeen(far,team); },"Resource controls did not naturally enter fog");
    auto choice = [&] { w.bot->resetBuildPass(); return w.bot->findPlaceLocation(Structure_Refinery); };
    require(cy->isAvailableToBuild(Structure_Refinery)
        && currentGameMap->okayToPlaceStructure(west.x,west.y,size.x,size.y,false,w.own)
        && currentGameMap->okayToPlaceStructure(east.x,east.y,size.x,size.y,false,w.own)
        && choice()==west,"Resource positive lacked two native eligible shores or chose the wrong field");
    currentGameMap->getTile(near)->setSpice(0); // Hidden scenario depletion, not an observation write.
    advance(*w.game,100);
    require(recorded(near,true) && choice()==west,"Hidden depletion changed the real remembered refinery site");
    travel(near+Coord(0,-2));
    until(*w.game,20000,[&] { return recorded(near,false); },"Natural resource recheck did not observe depletion");
    const Coord selected=choice();
    require(selected==east && recorded(far,true),"Legitimate depletion recheck did not change the refinery choice");
    const int credits=w.own->getCredits();
    w.bot->doProduceItem(cy,Structure_Refinery);
    require(cy->getCurrentProducedItem()==Structure_Refinery && cy->getProductionQueueSize()==1,
        "Resource-selected refinery production was not natively accepted");
    until(*w.game,180000,[&] { return cy->isWaitingToPlace(); },"Resource-selected refinery never finished native production");
    require(w.bot->doPlaceStructure(cy,selected.x,selected.y) && w.own->getCredits()<credits
        && w.own->getNumItems(Structure_Refinery)==1
        && currentGameMap->getTile(selected)->getOwner()==w.own->getHouseID(),
        "Rechecked resource choice failed native payment or placement");
    SDL_Log("BUILD_KNOWLEDGE_CASE: phase=resource_siting hidden_choice_equal=1 recheck_changes_site=1 paid_placed=1");
}

void run() {
    observedPaidCounter(); occupancyAndAllies(); legacyControls(); parkMemory(); rememberedResourceSiting();
    SDL_Log("BUILD_KNOWLEDGE_PASS: cases=6");
}
} // namespace BuildKnowledgeProbe
