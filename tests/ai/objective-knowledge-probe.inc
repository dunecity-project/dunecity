#include <players/BlobWavePolicy.h>
#include <players/ForceConcentrationPolicy.h>
namespace ObjectiveKnowledgeProbe {
using namespace MissionKnowledgeProbe;

GameInitSettings init(bool withArmy=false) {
    require(!currentGame && ModManager::instance().setActiveMod("vanilla"),"Objective fixture could not activate vanilla");
    auto options=ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar=true; options.startWithExploredMap=false; options.immortalHumanPlayer=false;
    options.researchLab=false; options.instantBuild=false;
    std::string map=TechProductionProbe::mapText(HOUSE_HARKONNEN);
    if (withArmy) {
        map+="\n[UNITS]\n";
        for (int i=0;i<64;++i) map+="ID"+std::to_string(100+i)+"=Harkonnen,Tank,256,"
            +std::to_string((22+i/8*2)*64+12+i%8)+",64,Area Guard\n";
    }
    GameInitSettings result("objective-knowledge.ini",map,true,options);
    result.randomSeed=42; result.setMultiplePlayersPerHouse(true); result.setHouseID(HOUSE_HARKONNEN);
    GameInitSettings::HouseInfo enemy(HOUSE_ATREIDES,2),own(HOUSE_HARKONNEN,1);
    enemy.addPlayerInfo({"Passive objective opponent",HUMANPLAYERCLASS});
    own.addPlayerInfo({"Objective partner","qBotHard"}); own.addPlayerInfo({settings.general.playerName,HUMANPLAYERCLASS});
    result.addHouseInfo(enemy); result.addHouseInfo(own);
    return result;
}

std::vector<UnitBase*> army(NativeWorld& world) {
    auto config=std::make_shared<QuantBotConfig>(world.bot->botConfig());
    config->waveFormation=QuantBotConfig::kWaveFormationBlob;
    config->recovery.enabled=true;
    world.bot->configOverride=config;
    std::vector<UnitBase*> result;
    for (const auto* unit:world.bot->getUnitList()) {
        if (unit->getOwner()!=world.own || unit->getItemID()!=Unit_Tank) continue;
        world.bot->doSetAttackMode(unit,AREAGUARD); // Accepted bot input for the native authored army.
        claimed(*world.game,*unit,*world.bot);
        result.push_back(const_cast<UnitBase*>(unit));
    }
    const int value=int(result.size())*currentGame->objectData.data[Unit_Tank][world.own->getHouseID()].price;
    require(result.size()==64 && int(result.size())>=world.bot->minWaveUnits()
        && value>=world.bot->minWaveValue() && value<=world.own->getCredits(),
        "Authored native army is unaffordable or below the real wave floors");
    require(world.game->gameType==GameType::CustomGame && !world.bot->campaignPolicyApplies()
        && currentGameMap->vehicleTerrainRegion(Coord(42,16))
            ==currentGameMap->vehicleTerrainRegion(result.front()->getLocation()),
        "Objective wave fixture is not an eligible reachable native Custom scene");
    return result;
}

void dispatch(bool seen) {
    NativeWorld world(init(true),HOUSE_HARKONNEN);
    auto& game=*world.game;
    auto& bot=*world.bot;
    const int team=world.own->getTeamID();
    auto* target=place(*world.enemy,Structure_WindTrap,Coord(42,16));
    auto fighters=army(world);
    if (seen) {
        spawn(*world.own,Unit_MCV,Coord(40,16));
        until(game,3000,[&]{return observes(*target,team);},"Positive objective was never naturally seen");
    } else require(!observes(*target,team),"Unseen objective fixture accidentally revealed its target");
    bot.updateEnemySightings();
    const auto* objective=bot.knownOffensiveObjective(fighters.front());
    require(seen ? objective && objective->id==target->getObjectID() : objective==nullptr,
            "Offensive selector admitted an unseen object or excluded a seen positive control");
    auto* humanUnit=spawn(*world.own,Unit_Quad,Coord(10,36));
    auto* unknown=spawn(*world.own,Unit_Quad,Coord(12,36));
    auto& human=humanFor(*world.own);
    moveCommand(human,*humanUnit,Coord(18,36)); queueMove(human,*humanUnit,Coord(20,36));
    { Authority::IssuerScope origin(game,Authority::UnknownIssuer); unknown->doMove2Pos(20,38,true); }
    unclaimed(game,*humanUnit); unclaimed(game,*unknown);
    const Uint32 enabledAt=game.getGameCycleCount();
    bot.setRole(AIRole::Fighter);
    require(bot.autonomousCustomArmy() && bot.blobMarch(),"Wave/Blob production scope is inactive");
    until(game,std::max(1000,bot.botConfig().attackTimerMs)*2+ForceConcentrationPolicy::kBundleGateMaxMs+15000,
          [&]{return bot.forceStats.wavesLaunched>0;},"Native AI passes never launched the eligible army");
    const auto& decision=*game.getQuantBotKnowledge().find(team);
    const auto sight=decision.contacts.find(target->getObjectID());
    const bool knownAtLaunch=sight!=decision.contacts.end() && sight->second.observed<=bot.customWave.launched;
    require(!seen || knownAtLaunch,"Seen positive was absent from the real launch decision");
    const auto required=ForceConcentrationPolicy::scaledReadiness(bot.houseAttackThreshold(),std::max(100,bot.waveReadinessPercent()));
    require(bot.initialItemCount[Unit_Tank]==64 && bot.initialMilitaryValue>=bot.minWaveValue()
        && bot.militaryValueLimit==bot.botConfig().getSettings(static_cast<int>(bot.difficulty)).militaryValueLimitCustomMediumMap
        && bot.lastSurveyCycle>=enabledAt && bot.lastSurveyCycle<=game.getGameCycleCount()
        && bot.armyPosture==ArmyPosturePolicy::Posture::Offensive && !bot.exhaustedArmyEconomy()
        && bot.lastSurvey.deployableGroundValue>=std::max<int64_t>(bot.minWaveValue(),required)
        && !bot.customWave.members.empty(),"Native initialization/posture/readiness path was ineligible");
    SDL_Log("OBJECTIVE_KNOWLEDGE_CASE: phase=eligibility authored_units=%zu native_initial_value=%d native_limit=%d required=%lld native_posture=offensive",fighters.size(),bot.initialMilitaryValue,bot.militaryValueLimit,static_cast<long long>(required));
    unclaimed(game,*humanUnit); unclaimed(game,*unknown); // Native queue completion is legitimate, bot takeover is not.
    if (knownAtLaunch) {
        require(bot.blobParties.size()==1 && bot.blobParties.front().objective==target->getObjectID(),
                "Seen positive did not activate its actual Blob gathering consumer");
    } else {
        require(bot.customWave.front==NONE_ID && bot.blobParties.size()==1
            && bot.blobParties.front().objective==NONE_ID && bot.blobParties.front().goal.isValid(),
                "Unseen enemy became an object objective or silently disabled the Blob scouting party");
        for (const auto* unit:fighters) require(unit->target.getObjectID()==NONE_ID,"Unseen wave acquired a hidden lock");
    }
    if (seen) {
        require(bot.blobParties.front().phase==BlobWavePolicy::Phase::Gather,"Hit control did not start in a genuinely held Blob phase");
        // A takeover after formation still belongs to its actual issuer, even before membership upkeep.
        auto* taken=fighters.back(); auto* unresolved=fighters[fighters.size()-2];
        moveCommand(human,*taken,Coord(20,38)); queueMove(human,*taken,Coord(22,38));
        { Authority::IssuerScope origin(game,Authority::UnknownIssuer); unresolved->doMove2Pos(20,40,true); }
        const auto takenBefore=orderBytes(*taken), unresolvedBefore=orderBytes(*unresolved);
        const auto health=fighters.front()->getHealth();
        fighters.front()->handleDamage(1,Uint32(NONE_ID),nullptr);
        require(fighters.front()->getHealth()<health,"Unknown-hit control did not take real native damage");
        require(bot.blobParties.front().phase==BlobWavePolicy::Phase::Fight,
                "Unknown real own-unit hit silently lost release-on-hit behaviour");
        require(orderBytes(*taken)==takenBefore && orderBytes(*unresolved)==unresolvedBefore,
                "Party release replaced Human/Unknown member orders");
        unclaimed(game,*taken); unclaimed(game,*unresolved);
    }
    const Coord start=fighters.front()->getLocation();
    until(game,BlobWavePolicy::kGatherMaxMs+20000,[&]{return UnitOrderPolicy::tileDistance(start,fighters.front()->getLocation())>=2;},
          "Dispatched native wave made no physical progress");
    bot.setRole(AIRole::Off);
    SDL_Log("OBJECTIVE_KNOWLEDGE_CASE: phase=dispatch seen=%d known_at_launch=%d native_movement=1 human_unknown_preserved=1 blob_hit_release=%d",int(seen),int(knownAtLaunch),int(seen));
}

void remembered() {
    NativeWorld world(init(),HOUSE_HARKONNEN);
    auto& game=*world.game; auto& bot=*world.bot;
    const int team=world.own->getTeamID();
    auto* target=place(*world.enemy,Structure_WindTrap,Coord(42,16));
    auto* scout=spawn(*world.own,Unit_MCV,Coord(40,16));
    auto* actor=spawn(*world.own,Unit_Quad,Coord(12,24));
    bot.doSetAttackMode(actor,AREAGUARD);
    until(game,3000,[&]{return observes(*target,team);},"Memory fixture never earned its building observation");
    bot.updateEnemySightings();
    const Contact saved=contact(bot.knownEnemyKnowledge(),target->getObjectID());
    TeamKnowledgeProbe::move(game,*scout,Coord(8,46));
    until(game,90000,[&]{return !observes(*target,team);},"Memory fixture did not naturally leave sight");
    bot.updateEnemySightings(); frozen(bot.knownEnemyKnowledge(),saved);
    target->destroy(); // Hidden native death must not erase last-seen knowledge.
    advance(game,2100); bot.updateEnemySightings(); frozen(bot.knownEnemyKnowledge(),saved);
    const Coord start=actor->getLocation();
    require(bot.scoutCampaignFront(actor),"Remembered campaign/scouting consumer did not issue a native route");
    require(actor->target.getObjectID()==NONE_ID && claimed(game,*actor,bot).goal==saved.location,
            "Remembered objective used a hidden object pointer instead of its last-seen coordinate");
    until(game,15000,[&]{return UnitOrderPolicy::tileDistance(start,actor->getLocation())>=2;},
          "Remembered coordinate mission made no native physical progress");
    TeamKnowledgeProbe::move(game,*scout,Coord(40,16));
    until(game,3000,[&]{return TeamKnowledgeProbe::footprintSeen(saved,team);},"Disproof did not reveal the full old footprint");
    bot.updateEnemySightings();
    require(!bot.defenceContact(saved.id),"Full-footprint native disproof retained a vanished objective");
    until(game,90000,[&]{
        const auto* mission=game.getQuantBotMissionAuthority().find(actor->getObjectID());
        return mission && mission->exploring && mission->goal!=saved.location;
    },"Disproved native last-seen leg did not recheck into coordinate exploration");
    SDL_Log("OBJECTIVE_KNOWLEDGE_CASE: phase=remembered coordinate_route_moved=1 hidden_death_frozen=1 footprint_disproof=1");
}

void expiry() {
    NativeWorld world(init(),HOUSE_HARKONNEN);
    auto& game=*world.game; auto& bot=*world.bot;
    const int team=world.own->getTeamID();
    auto* scout=spawn(*world.own,Unit_MCV,Coord(40,16));
    auto* mobile=spawn(*world.enemy,Unit_Quad,Coord(42,16));
    auto* actor=spawn(*world.own,Unit_Quad,Coord(12,24));
    bot.doSetAttackMode(actor,AREAGUARD);
    until(game,3000,[&]{return observes(*mobile,team);},"Expiry fixture never observed its mobile");
    bot.updateEnemySightings(); const Contact saved=contact(bot.knownEnemyKnowledge(),mobile->getObjectID());
    TeamKnowledgeProbe::move(game,*scout,Coord(8,46));
    until(game,90000,[&]{return !observes(*mobile,team);},"Expiry fixture did not naturally hide its mobile");
    bot.updateEnemySightings();
    const Uint32 observed=contact(bot.knownEnemyKnowledge(),saved.id).observed;
    mobile->destroy(); // Keep expiry isolated from later legitimate reacquisition.
    while (game.getGameCycleCount()-observed<=Uint32(MILLI2CYCLES(300000))) game.updateGameState();
    bot.updateEnemySightings();
    require(!bot.defenceContact(saved.id),"Expired mobile remained an offensive/reaction knowledge candidate");
    require(!bot.knownOffensiveObjective(actor) && bot.scoutCampaignFront(actor),
            "Expired offensive contact prevented the actual scouting consumer from choosing recon");
    const Coord start=actor->getLocation();
    until(game,20000,[&]{
        const auto* mission=game.getQuantBotMissionAuthority().find(actor->getObjectID());
        return UnitOrderPolicy::tileDistance(start,actor->getLocation())>=2 && mission && mission->exploring;
    },"Expired objective left its native scout idle or following a memory lock");
    SDL_Log("OBJECTIVE_KNOWLEDGE_CASE: phase=mobile_expiry native_fog_clock=1 ttl_ms=300000");
}

void run() {
    dispatch(false); dispatch(true); remembered(); expiry();
    SDL_Log("OBJECTIVE_KNOWLEDGE_PASS: unseen_seen_dispatch remembered_native_route disproof_expiry human_unknown");
}
} // namespace ObjectiveKnowledgeProbe
