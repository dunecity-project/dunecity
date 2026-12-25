#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Network/WorkshopGameContent.h>
#include <sand.h>
#include <mod/ModManager.h>
#include <misc/CampaignControls.h>
#include <misc/DuneCityCampaign.h>
#include <players/QuantBotConfig.h>
#include <players/HumanPlayer.h>
#include <units/HarvesterHelpers.h>
#include <memory>
#include <optional>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <players/CampaignAIPlayer.h>
#include <FileClasses/INIFile.h>
#include "probe-digest.inc"
#include "elimination-match.inc"
#include <players/AgentSeat.h>
#include "scenario-match.inc"

int runCampaignBalanceProbe() {
    const int level = std::atoi(std::getenv("BALANCE_LEVEL"));
    const int minutes = std::atoi(std::getenv("BALANCE_MINUTES"));
    const auto seed = static_cast<Uint32>(std::stoul(std::getenv("BALANCE_SEED")));
    const std::string partner = std::getenv("BALANCE_PARTNER");
    // BALANCE_PARTNER_ROLE=fighter: the partner only fights; an agent builder seat does everything else.
    const std::string partnerRole = std::getenv("BALANCE_PARTNER_ROLE") ? std::getenv("BALANCE_PARTNER_ROLE") : "both";
    if(partnerRole != "both" && partnerRole != "fighter")
        throw std::runtime_error("BALANCE_PARTNER_ROLE must be both or fighter");
    const std::string partnerClass = std::string(partnerRole == "fighter" ? "qBotFighter" : "qBot")
        + (partner == "hard" ? "Hard" : partner == "medium" ? "Medium" : partner == "brutal" ? "Brutal" : "Easy");
    const std::string enemy = std::getenv("BALANCE_ENEMY") ? std::getenv("BALANCE_ENEMY") : "easy";
    std::string enemyClass = enemy == "hard" ? "qBotHard" : enemy == "medium" ? "qBotMedium"
        : enemy == "brutal" ? "qBotBrutal" : enemy == "easiest" ? "qBotEasiest" : "qBotEasy";
    if(std::getenv("BALANCE_ENEMY_AI") && std::string(std::getenv("BALANCE_ENEMY_AI")) == "ai-player")
        enemyClass = enemy == "hard" ? "AIPlayerHard" : enemy == "medium" ? "AIPlayerMedium" : "AIPlayerEasy";
    // The campaign menu's "scenario settings" enemy (HouseChoiceMenu kEnemyAIClasses).
    if(std::getenv("BALANCE_ENEMY_AI") && std::string(std::getenv("BALANCE_ENEMY_AI")) == "campaign")
        enemyClass = "CampaignAIPlayer";
    if(std::getenv("BALANCE_ENEMY_AI") && std::string(std::getenv("BALANCE_ENEMY_AI")) == "razor")
        enemyClass = enemy == "brutal" ? "razorBrutal" : enemy == "hard" ? "razorHard"
            : (enemy == "normal" || enemy == "medium") ? "razorNormal" : "razorEasy";
    const int percent = std::atoi(std::getenv("BALANCE_ATTACK_PERCENT"));
    const auto* city = std::getenv("BALANCE_DUNECITY_CAMPAIGN");
    const char* razorCampaign = std::getenv("BALANCE_RAZOR_CAMPAIGN");   // which of the five hacks
    const auto humanHouse = city ? HOUSE_ATREIDES
        : static_cast<HOUSETYPE>(std::getenv("BALANCE_HOUSE") ? std::atoi(std::getenv("BALANCE_HOUSE")) : HOUSE_HARKONNEN);
    const std::string requestedMod=std::getenv("BALANCE_MOD") ? std::getenv("BALANCE_MOD") : "vanilla";
    if(!ModManager::instance().setActiveMod(requestedMod)
       || ModManager::instance().getActiveModName()!=requestedMod)
        throw std::runtime_error("Requested probe mod did not activate: "+requestedMod);
    // A scenario-matrix game takes its rules from its mod, as a new Custom Game or campaign does.
    const bool scenario=std::getenv("BALANCE_SCENARIO")!=nullptr;
    const bool agentVersus=AgentSeat::versusEnabled();
    const bool agentObserver=agentVersus || AgentSeat::observerMode();
    const std::string agentPreset=AgentSeat::presetFromEnv("AGENT_SEAT_PRESET");
    const std::string opponentPreset=AgentSeat::presetFromEnv("AGENT_SEAT_OPPONENT_PRESET");
    settings.gameOptions=ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    settings.gameOptions.garrisoningAndCapturing = false; // Keep the default/control AI, independent of new-game defaults.
    getQuantBotConfig().easy.attackForceMilitaryValueRatio = percent / 100.0f;
    settings.general.playerName = "Campaign balance observer";
    settings.network.metaServer = "http://127.0.0.1:1/";
    settings.gameOptions.fogOfWar = (std::getenv("AGENT_SEAT_PRESET") || agentObserver) && std::getenv("AGENT_SEAT_FOG")
        ? std::atoi(std::getenv("AGENT_SEAT_FOG")) != 0 : false;
    if((!agentObserver && std::getenv("AGENT_SEAT_PRESET"))
       || agentPreset=="builder" || (agentVersus && opponentPreset=="builder"))
        settings.gameOptions.planBuildingSites = true;
    if (std::getenv("BALANCE_ROCKET_TURRETS_NEED_POWER"))
        settings.gameOptions.rocketTurretsNeedPower=std::atoi(std::getenv("BALANCE_ROCKET_TURRETS_NEED_POWER"))!=0;
    settings.gameOptions.immortalHumanPlayer = false;
    if (std::getenv("BALANCE_CONCRETE_REQUIRED"))
        settings.gameOptions.concreteRequired=std::atoi(std::getenv("BALANCE_CONCRETE_REQUIRED"))!=0;
    if (std::getenv("BALANCE_HARVESTER_LIMIT"))
        settings.gameOptions.maximumNumberOfHarvestersOverride=std::atoi(std::getenv("BALANCE_HARVESTER_LIMIT"));
    std::optional<INIFile> frozenGameOptions;
    if (const char* options = std::getenv("BALANCE_GAME_OPTIONS")) {
        frozenGameOptions.emplace(options);
        if (!frozenGameOptions->hasSection("Game Options")) throw std::runtime_error("No [Game Options] in BALANCE_GAME_OPTIONS");
        applyGameOptionsFromConfig(*frozenGameOptions, "Game Options", settings.gameOptions);
    }
    // An explicit pin also applies to the all-AI control with no seat preset.
    // In particular, none/none otherwise retains the ordinary scenario default.
    if(const char* planned=std::getenv("AGENT_SEAT_PLAN_BUILDING_SITES")) {
        const std::string value=planned;
        if(value!="0" && value!="1") throw std::runtime_error("AGENT_SEAT_PLAN_BUILDING_SITES must be 0 or 1");
        settings.gameOptions.planBuildingSites=value=="1";
    }
    const auto* cityCampaign = &DuneCityCampaign::campaigns[0];
    if(city) for(const auto& campaign : DuneCityCampaign::campaigns) if(campaign.code == city[0]) cityCampaign = &campaign;
    GameInitSettings init = city
        ? GameInitSettings::duneCityCampaign(*cityCampaign, level, true, settings.gameOptions)
        : razorCampaign
        ? GameInitSettings::razorMissionsCampaign(humanHouse, level, true, settings.gameOptions, std::atoi(razorCampaign))
        : GameInitSettings(humanHouse, settings.gameOptions, level);
    const char* customMap=std::getenv("BALANCE_CUSTOM_MAP");
    if(customMap) {
        std::ifstream file(customMap);
        if(!file)throw std::runtime_error("Cannot read custom map");
        const std::string contents((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>());
        init=GameInitSettings(customMap,contents,true,settings.gameOptions);
    }
    // Scenario matrix: every house's team and controller, and optionally a generated Random
    // Skirmish map (one start per side) instead of a map file.
    const std::vector<ScenarioMatch::Side> scenarioSides=ScenarioMatch::sidesFromEnv();
    const char* skirmishSpec=std::getenv("BALANCE_SKIRMISH");
    bool constructionYardOnly=false;
    if(skirmishSpec) {
        if(customMap || scenarioSides.empty()) throw std::runtime_error("A skirmish scenario needs sides and no custom map");
        const ScenarioMatch::Skirmish skirmish=ScenarioMatch::parseSkirmish(skirmishSpec,static_cast<int>(scenarioSides.size()));
        constructionYardOnly=skirmish.constructionYardOnly;
        init=ScenarioMatch::makeSkirmishInit(skirmish,settings.gameOptions);
    }
    if(!scenarioSides.empty() && !customMap && !skirmishSpec) throw std::runtime_error("Scenario sides need a map");
    init.randomSeed = seed;
    const bool campaignAiOnly=false;
    if(agentVersus) {
        const HOUSETYPE other=AgentSeat::opponentHouse(humanHouse);
        if(!scenario || scenarioSides.size()!=2 || campaignAiOnly)
            throw std::runtime_error("versus seats need an ordinary two-sided skirmish scenario");
        for(const auto& side:scenarioSides)
            if((side.house!=humanHouse && side.house!=other) || side.playerClass!=partnerClass)
                throw std::runtime_error("versus sides must be Harkonnen and Atreides with the same QuantBot difficulty");
    }
    // Use the engine's houseless observer identity. The campaign retains its authored
    // objective house for native mission victory rules, never as the local owner.
    const bool fixedScriptCohorts = agentPreset=="scripted-rusher" && std::getenv("AGENT_SEAT_TEST_COHORT_UNITS");
    const bool localSpectator=std::getenv("BALANCE_LOCAL_SPECTATOR")!=nullptr || agentObserver || fixedScriptCohorts;
    init.setLocalSpectator(localSpectator);
    init.setMultiplePlayersPerHouse(!localSpectator);
    std::vector<std::pair<int,int>> roster;
    if(!scenarioSides.empty()) {
        for(const auto& side:scenarioSides) roster.emplace_back(side.house,side.team);
    } else if(customMap) {
        std::istringstream input(std::getenv("BALANCE_ROSTER") ? std::getenv("BALANCE_ROSTER") : "");
        std::string slot;
        while(std::getline(input,slot,',')) {
            const auto colon=slot.find(':');
            if(colon==std::string::npos) throw std::runtime_error("Invalid custom-map roster");
            roster.emplace_back(std::stoi(slot.substr(0,colon)),std::stoi(slot.substr(colon+1)));
        }
        if(roster.empty()) throw std::runtime_error("Custom map requires a roster");
    } else {
        for(int h=0;h<NUM_HOUSES;++h)
            if(isHouseAvailable(static_cast<HOUSETYPE>(h))) roster.emplace_back(h,h==humanHouse ? 1 : 2);
    }
    for(const auto& [h,team]:roster) {
        GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h),team);
        if(h==humanHouse && !localSpectator) info.addPlayerInfo({settings.general.playerName,"HumanPlayer"});
        std::string playerClass=h==humanHouse ? partnerClass : enemyClass;
        for(const auto& side:scenarioSides) if(side.house==h) playerClass=side.playerClass;
        info.addPlayerInfo({getHouseNameByNumber(static_cast<HOUSETYPE>(h)),playerClass});
        init.addHouseInfo(info);
    }
    auto game=std::make_unique<Game>();
    currentGame=game.get();
    game->bReplay=true;
    game->initGame(init);
    for(int h = 0; h < NUM_HOUSES; ++h) if(const auto* house = game->getHouse(h))
        for(const auto& player : house->getPlayerList())
            if(const auto* campaign = dynamic_cast<const CampaignAIPlayer*>(player.get()))
                SDL_Log("ORIGINAL_CAMPAIGN_ROSTER: house=%d original=%d", h, int(campaign->usesOriginalRules()));
    if(localSpectator && (!game->isObserving() || !game->getGameInitSettings().isLocalSpectator()))
        throw std::runtime_error("Custom diagnostic did not create the real local observer");
    if(agentObserver) {
        const HOUSETYPE other=agentVersus ? AgentSeat::opponentHouse(humanHouse) : HOUSE_INVALID;
        if(pLocalHouse || !pLocalPlayer || pLocalPlayer->getHouse() || (agentVersus && game->getOutcomeHouse()))
            throw std::runtime_error("agent observer acquired a house or unexpected objective");
        const House* primary=game->getHouse(humanHouse);
        const House* opposing=agentVersus ? game->getHouse(other) : nullptr;
        if(!primary || (agentVersus && (!opposing || primary->getTeamID()==opposing->getTeamID())))
            throw std::runtime_error("agent observer is missing its opposing houses");
        for(int h=0;h<NUM_HOUSES;++h) if(const auto* house=game->getHouse(h)) {
            if(agentVersus && h!=humanHouse && h!=other && house->getTeamID()!=0 && !house->getPlayerList().empty())
                throw std::runtime_error("versus registered an extra playing house");
            for(const auto& player:house->getPlayerList())
                if(dynamic_cast<const HumanPlayer*>(player.get()))
                    throw std::runtime_error("agent observer registered a human controller");
        }
        const std::string matchID=std::getenv("AGENT_SEAT_GAME_ID")
            ? std::getenv("AGENT_SEAT_GAME_ID") : std::to_string(init.getRandomSeed());
        const std::array<const House*,2> seats{primary,opposing};
        for(size_t i=0;i<(agentVersus ? 2u : 1u);++i) {
            const House* house=seats[i];
            if(house->getPlayerList().size()!=1 || !dynamic_cast<const QuantBot*>(house->getPlayerList().front().get())
               || house->getPlayerList().front()->getPlayerclass()!=partnerClass)
                throw std::runtime_error("agent observer needs one matching QuantBot commander per seat");
            const std::string seatID=agentVersus ? matchID+"-h"+std::to_string(house->getHouseID()) : matchID;
            SDL_Log("AGENT_SEAT_ROSTER: match_id=%s game_id=%s house=%d team=%d player_id=%u class=%s preset=%s registered_humans=0 observing=1 plan_building_sites=%d plain_control=%d",
                matchID.c_str(),seatID.c_str(),int(house->getHouseID()),house->getTeamID(),
                unsigned(house->getPlayerList().front()->getPlayerID()),partnerClass.c_str(),
                (i==0 ? agentPreset : opponentPreset).c_str(),int(game->getGameInitSettings().getGameOptions().planBuildingSites),
                int(std::getenv("AGENT_SEAT_PLAIN_CONTROL")!=nullptr));
        }
    }
    if(scenario && scenarioSides.empty())
        SDL_Log("PROBE_CONFIG: campaign_mode=%s mission=%d enemy=%s enemy_difficulty=%s scenario=%s reworked=%d",
            "original",game->getGameInitSettings().getMission(),enemyClass.c_str(),enemy.c_str(),
            game->getGameInitSettings().getFilename().c_str(),int(game->getGameInitSettings().isReworkedCampaign()));
    game->bReplay=false;
    game->initializeGameLoop();
    game->frameTiming.unitPhases=false;
    const Uint32 end=game->getGameCycleCount()+MILLI2CYCLES(minutes*60000);
    std::string outcome;
    if((std::getenv("AGENT_SEAT_PRESET") || agentVersus) && !std::getenv("AGENT_SEAT_PLAIN_CONTROL")) {
        if(agentObserver && constructionYardOnly) ScenarioMatch::deployMcvs(*game);
        // The seat links from the game (src/players/AgentSeat.cpp); the probe adds its diagnostics.
        AgentSeat::sampleProbe=[](Game& sampled) { EliminationMatch::sample(sampled); };
        AgentSeat::digestProbe=&ProbeDigest::deep;
        outcome=AgentSeat::run(*game,humanHouse,end);
    } else {
        outcome=ScenarioMatch::run(*game,end,scenarioSides.empty(),humanHouse,constructionYardOnly);
    }
    for(int h=0;h<NUM_HOUSES;++h) if(const auto* house=game->getHouse(h)) house->logUnitEconomy("probe_end");
    ProbeDigest::atEnd(*game);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=%d seed=%u partner=%s enemy=%s cycle=%u outcome=%s",
        level,seed,partner.c_str(),enemy.c_str(),game->getGameCycleCount(),outcome.c_str());
    game.reset(); currentGame=nullptr; pLocalPlayer=nullptr; pLocalHouse=nullptr;
    return MENU_QUIT_DEFAULT;
}
