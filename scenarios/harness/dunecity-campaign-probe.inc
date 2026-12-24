#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <FileClasses/LoadSavePNG.h>
#include <Menu/CivWarsMenu.h>
#include <Menu/HouseChoiceMenu.h>
#include <Menu/RandomSkirmishMenu.h>
#include <Menu/SinglePlayerMenu.h>
#include <misc/draw_util.h>
#include <structures/StructureBase.h>
#include <set>
#include <misc/DuneCityCampaign.h>
#include <misc/RazorMissionsCampaign.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <sand.h>

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

namespace DuneCityCampaignProbe {

void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("DUNECITY_CAMPAIGN_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

} // namespace DuneCityCampaignProbe

int runDuneCityCampaignProbe() {
    using namespace DuneCityCampaignProbe;

    require(ModManager::instance().setActiveMod(DuneCityCampaign::kMod), "Missing dunecity mod");
    using namespace DuneCityCampaign;
    struct Start {
        int size, players, allies;
        int alliance; // Largest enemy alliance; 1 means every enemy fights every other one.
        int position = -1; // Original map tile occupied by the player's yard or MCV.
        int credits = 0, enemyCredits = 0, grace = 0; // Checked where the campaign tunes them.
    };
    constexpr Start starts[][9] = {
        {{64,2,0,1}, {96,2,0,1}, {96,3,0,1}, {160,5,1,1}, {384,4,0,1,3472,100000,12000,10}, {192,6,1,2},
         {256,6,0,1,7368}, {256,8,0,1,25608}, {384,8,0,2,63355}},
        {{32,2,0,1,-1,8000,2000,3}, {192,2,0,1,26257,40000,5000,10}, {48,3,0,1}, {64,4,0,1,-1,10000,1000,5},
         {192,4,0,1,1512}, {96,5,1,2,-1,20000,1000,5}, {192,7,1,3}, {256,8,1,3}, {256,8,1,4}},
        {{128,2,0,1,3863,7000,5000,12}, {256,2,0,1,1799}, {128,3,0,1,8593,30000,2000,30}, {128,4,0,1,128,20000,10000,10},
         {192,4,0,1,34950}, {128,6,1,3}, {224,7,1,3,-1,5000,5000,8}, {256,8,1,4,-1,5000,5000,5}, {256,8,0,6,-1,5000,5000,5}}
    };
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.concreteRequired = false;
    options.fogOfWar = false;

    const std::string out = std::getenv("SCENARIO_OUT");
    const auto capture = [&](MenuBase& menu, const std::string& name) {
        // Match MenuBase::showMenu: the transparent campaign screen needs a fresh frame.
        if(menu.bClearScreen) {
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
        }
        menu.draw();
        auto image = renderReadSurface(renderer);
        require(image && SavePNG(image.get(), (out + "/" + name + ".png").c_str()) == 0, name + " capture failed");
    };
    {
        MainMenu main;
        capture(main, "main");
    }
    {
        HouseChoiceMenu menu(false, false, false, true);
        auto& picker = menu.campaignMapsDropDown;
        require(picker.getNumEntries() == 4, "Missing Civilization Wars after the three city campaigns");
        for(int index = 0; index < 3; ++index) {
            if(index) picker.handleMouseWheel(5, 5, false);
            require(&menu.cityCampaign() == &campaigns[index] && menu.hostCoopButton.isEnabled()
                    && menu.startLevelDropDown.getNumEntries() == 9 && menu.getStartLevel() == 1,
                    "Campaign selection did not offer nine playable missions from the start");
            menu.startLevelDropDown.handleMouseWheel(5, 5, false);
            require(menu.getStartLevel() == 2, "Cannot choose a later mission");
        }
        // Choose the fourth entry and exit the nested generator with Escape.
        SDL_Event back{};
        back.type = SDL_KEYDOWN;
        back.key.keysym.sym = SDLK_ESCAPE;
        require(SDL_PushEvent(&back) == 1, "Could not queue Back");
        picker.handleMouseWheel(5, 5, false);
        require(!SDL_HasEvent(SDL_KEYDOWN) && !menu.isQuiting() && picker.getSelectedIndex() == 2
                && menu.getStartLevel() == 2 && menu.hostCoopButton.isEnabled()
                && ModManager::instance().getActiveModName() == kMod,
                "Returning from Civilization Wars lost the selected campaign, mission or mod");
        picker.handleMouseWheel(5, 5, true);
        for(int i = 1; i < 5; ++i) menu.startLevelDropDown.handleMouseWheel(5, 5, false);
        require(menu.getStartLevel() == 5 && menu.cityCampaign().code == 'U', "Could not select Metropolis");
        capture(menu, "metropolis");
        picker.handleMouseLeft(5, 5, true);
        capture(menu, "selector");
    }
    {
        auto& mods = ModManager::instance();
        const auto allMods = mods.listMods();
        const auto choices = mods.listModChoices();
        const auto editorChoices = mods.listModChoices(true);
        require(allMods.size() >= 3 && allMods[0].name == "vanilla"
                && allMods[1].name == "dunecity" && allMods[2].name == "Tornie",
                "ModManager::listMods() must start with Vanilla, Dune City, Tornie");
        require(choices.size() >= 3 && choices[0].name == "vanilla"
                && choices[1].name == "dunecity" && choices[2].name == "Tornie",
                "ModManager::listModChoices() must start with Vanilla, Dune City, Tornie");
        require(std::none_of(choices.begin(), choices.end(),
                             [](const ModInfo& mod) { return mod.name == "Dune2R"; }),
                "Dune2R must not appear in gameplay mod choices");
        require(std::any_of(editorChoices.begin(), editorChoices.end(),
                            [](const ModInfo& mod) { return mod.name == "Dune2R"; }),
                "Dune2R must remain available for Asset Editors");

        SDL_Event back{};
        back.type = SDL_KEYDOWN;
        back.key.keysym.sym = SDLK_ESCAPE;
        require(SDL_PushEvent(&back) == 1, "Could not queue Back for Classic Campaign");
        SinglePlayerMenu::playCampaign();
        require(mods.getActiveModName() == "vanilla" && !mods.isCityModeActive(),
                "Classic Campaign did not default to Vanilla");

        HouseChoiceMenu classic(false, false, false, false);
        require(!classic.availableMods.empty() && classic.availableMods.front().name == "vanilla"
                && classic.modDropDown.getSelectedIndex() == 0
                && !classic.campaignSkinDropDown.isEnabled(),
                "Classic Campaign menu did not open with Vanilla first and selected");

        require(RandomSkirmish::activateMod(kMod), "Could not restore dunecity mod after Classic Campaign check");
    }

    std::set<std::string> maps;
    for(int index = 0; index < 3; ++index) {
      const auto& campaign = campaigns[index];
      for(int mission = 1; mission <= campaign.count; ++mission) {
        const auto& start = starts[index][mission - 1];
        GameInitSettings init = GameInitSettings::duneCityCampaign(campaign, mission, false, options);
        const auto& entry = campaign.maps[mission - 1];
        require(maps.insert(entry.file).second, "Repeated map: " + std::string(entry.file));
        require(!missionName(init.getFilename()).empty(), "Missing briefing: " + init.getFilename());
        require(GameInitSettings::duneCityCampaign(campaign, mission, true, options).getFilename() == init.getFilename(),
                "Single mission and full campaign disagree");
        init.randomSeed = 42 + mission;
        for(int h = 0; h < NUM_HOUSES; ++h) {
            if(!isHouseAvailable(static_cast<HOUSETYPE>(h))) continue;
            if(h == DuneCityCampaign::kHouse) {
                GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h), 1);
                info.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
                init.addHouseInfo(info);
            } else {
                GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h), 2);
                info.addPlayerInfo({getHouseNameByNumber(static_cast<HOUSETYPE>(h)), "qBotHard"});
                init.addHouseInfo(info);
            }
        }

        auto game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true; // Private probe: no interactive BriefingMenu or public analytics upload.
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();

        const int expectedSize = start.size;
        const int expectedPlayers = start.players;
        const bool isStreetFight = campaign.code == 'U' || (campaign.code == 'S' && mission == 6);
        const bool generated = !entry.title;
        require(game->getNextGameInitSettings().getFilename() == init.getFilename(), "Retry changed map");

        require(currentGameMap != nullptr
                && currentGameMap->getSizeX() == expectedSize
                && currentGameMap->getSizeY() == expectedSize,
                "Mission " + std::to_string(mission) + " wrong map dimensions");

        int activeHouses = 0;
        const House* atreides = game->getHouse(HOUSE_ATREIDES);
        require(atreides != nullptr && atreides->getTeamID() == 1,
                "Mission " + std::to_string(mission) + " missing Atreides on Team 1");
        require(pLocalHouse == atreides && (atreides->getNumItems(Structure_ConstructionYard)
                    || atreides->getNumItems(Unit_MCV)), init.getFilename() + ": no playable Atreides start");
        if(start.position >= 0) {
            const auto* object = currentGameMap->getTile(start.position % start.size, start.position / start.size)->getGroundObject();
            require(object && object->getOwner() == atreides, init.getFilename() + ": wrong starting slot");
        }
        const int wantCredits = start.credits ? start.credits : generated ? 5000 : 0;
        const int wantEnemyCredits = start.enemyCredits ? start.enemyCredits : generated ? 5000 : 0;
        if(wantCredits) require(atreides->getCredits() == wantCredits, init.getFilename() + ": unexpected starting credits");
        if(start.grace) require(game->getMissionObjectives().enemyFirstAttackCycle == MILLI2CYCLES(start.grace * 60 * 1000),
                                init.getFilename() + ": unexpected first enemy attack");
        const int wantAllies = start.allies;
        int allies = 0;
        std::map<int, int> alliances;
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const House* house = game->getHouse(h);
            if(!house || house->isNatives()) continue;
            ++activeHouses;
            if(h != HOUSE_ATREIDES) {
                const bool ally = house->getTeamID() == atreides->getTeamID();
                if(ally) ++allies;
                else ++alliances[house->getTeamID()];
                const int want = ally ? (generated ? 5000 : 0) : wantEnemyCredits;
                if(want) require(house->getCredits() == want, init.getFilename() + ": unexpected computer credits");
            }
        }
        int largestAlliance = 0;
        for(const auto& [team, size] : alliances) largestAlliance = std::max(largestAlliance, size);
        require(largestAlliance == start.alliance, init.getFilename() + ": largest enemy alliance is "
                + std::to_string(largestAlliance) + ", expected " + std::to_string(start.alliance));
        require(allies == wantAllies,
                "Mission " + std::to_string(mission) + " allies=" + std::to_string(allies)
                + " expected=" + std::to_string(wantAllies));
        require(activeHouses == expectedPlayers,
                "Mission " + std::to_string(mission) + " activeHouses=" + std::to_string(activeHouses)
                + " expected=" + std::to_string(expectedPlayers));

        if(generated && !isStreetFight) {
            int mountains = 0, sand = 0, spice = 0;
            const int total = expectedSize * expectedSize;
            for(int y = 0; y < expectedSize; ++y) {
                for(int x = 0; x < expectedSize; ++x) {
                    const int type = currentGameMap->getTile(x, y)->getType();
                    if(type == Terrain_Mountain) ++mountains;
                    else if(type == Terrain_Sand || type == Terrain_Dunes) ++sand;
                    else if(type == Terrain_Spice || type == Terrain_ThickSpice || type == Terrain_SpiceBloom) ++spice;
                }
            }
            const double mtnPct = 100.0 * mountains / total;
            const double sandPct = 100.0 * sand / total;
            const double spicePct = 100.0 * spice / total;
            require(mtnPct >= 5.0 && mtnPct <= 10.0,
                    "Mission " + std::to_string(mission) + " mountain pct out of [5,10]: " + std::to_string(mtnPct));
            require(sandPct >= 30.0 && sandPct <= 40.0,
                    "Mission " + std::to_string(mission) + " sand pct out of [30,40]: " + std::to_string(sandPct));
            require(spicePct <= 5.0,
                    "Mission " + std::to_string(mission) + " spice pct too high: " + std::to_string(spicePct));
        } else if(generated) {
            require(atreides->getProducedPower() >= atreides->getPowerRequirement(),
                    "Mission " + std::to_string(mission) + " Street Fight power deficit");
            require(atreides->getNumItems(Structure_StarPort) >= 1
                    && atreides->getNumItems(Structure_Stadium) >= 1
                    && atreides->getNumItems(Structure_RepairYard) >= 1,
                    "Mission " + std::to_string(mission) + " missing Starport/Stadium/RepairYard");
        }

        // Verify Skip Mission never counts as a victory in game state, flow, or leaderboard stats.
        if(mission < campaign.count && mission != 6) {
            require(game->canSkipMission(), "Mission " + std::to_string(mission) + " should allow skip");
            game->confirmSkipMission();
            for(int step = 0; step < 32 && !game->hasFinished(); ++step) {
                game->cmdManager.executeCommands(game->getGameCycleCount());
                game->gameCycleCount++;
            }
            require(game->wasMissionSkipped(), "CMD_CAMPAIGN_SKIP did not mark missionSkipped");
            require(!game->hasWon(), "Skipped mission must NOT set hasWon()");
            require(game->whatNext() == GAME_NEXTMISSION,
                    "Skipped mission must advance via GAME_NEXTMISSION, not GAME_DEBRIEFING_WIN");
            require(game->getNextGameInitSettings().getFilename() == campaign.filename(mission + 1),
                    "Skipped mission did not advance within the selected campaign");

            const std::string payload = game->buildMatchAnalyticsPayload(true);
            require(contains(payload, "\"outcome\":\"skipped\""), "Skipped analytics missing outcome=skipped: " + payload);
            require(contains(payload, "\"skipped\":true"), "Skipped analytics missing skipped=true");
            require(contains(payload, "\"winning_house\":-1"), "Skipped analytics must have winning_house=-1");
            require(contains(payload, "\"result\":\"skipped\""), "Skipped analytics missing player result=skipped");
            require(!contains(payload, "\"result\":\"winner\""), "Skipped analytics must never mark any winner");
            require(contains(payload, "\"kind\":\"dunecity\"")
                    && contains(payload, "\"total_missions\":9"),
                    "Skipped analytics missing DuneCity campaign metadata");
        }

        // Verify a genuine victory records full leaderboard stats and campaign progression.
        if(mission == 6 || mission == campaign.count) {
            game->setGameWon();
            require(game->hasWon() && !game->wasMissionSkipped(),
                    "Genuine win should set hasWon() and not missionSkipped");
            const std::string payload = game->buildMatchAnalyticsPayload(true);
            require(contains(payload, "\"outcome\":\"finished\""), "Win analytics missing outcome=finished");
            require(contains(payload, "\"skipped\":false"), "Win analytics missing skipped=false");
            require(contains(payload, "\"winning_house\":1"), "Win analytics missing Atreides winning_house=1");
            require(contains(payload, "\"result\":\"winner\""), "Win analytics missing player result=winner");
            require(contains(payload, "\"campaign_score\":"), "Win analytics missing campaign_score");
            require(contains(payload, "\"city_tax_collected\":"), "Win analytics missing city_tax_collected");
            require(contains(payload, "\"kind\":\"dunecity\"")
                    && contains(payload, campaign.name) && contains(payload, missionName(init.getFilename())),
                    "Win analytics missing selected campaign or map");
            require(game->whatNext() == GAME_DEBRIEFING_WIN, "Win should enter GAME_DEBRIEFING_WIN");
            if(mission == campaign.count) {
                require(game->whatNext() == GAME_RETURN_TO_MENU, "Final mission win should return to menu");
            } else {
                require(game->whatNext() == GAME_NEXTMISSION
                        && game->getNextGameInitSettings().getFilename() == campaign.filename(mission + 1),
                        "Victory advanced to the wrong map");
            }
        }

        game.reset();
        currentGame = nullptr;
        pLocalHouse = nullptr;
        pLocalPlayer = nullptr;
        resetHouseVisualHouseMapping();
      }
    }
    GameInitSettings old = GameInitSettings::duneCityCampaign(legacy, 15, false, options);
    require(GameInitSettings(old, 16, 0, 0).getFilename() == "DCITY_M16.INI", "Old saves lost their campaign");

    CivWarsMenu generator;
    capture(generator, "civilization-wars");
    GameInitSettings generated;
    require(generator.prepareStart(generated) && generated.isCivilizationWars()
            && generated.getGameOptions().researchLab, "Civilization Wars did not generate a research match");

    // Verify Razor Missions Campaign: 10 missions across all 5 playable houses on Vanilla.
    {
        require(RandomSkirmish::activateMod(RazorMissionsCampaign::kMod), "Could not activate vanilla for Razor Missions");
        require(RazorMissionsCampaign::available(), "Missing Razor Missions campaign maps");
        HouseChoiceMenu razorMenu(false, false, false, HouseChoiceMenu::CampaignMode::RazorMissions);
        require(razorMenu.hostCoopButton.isEnabled()
                && razorMenu.startLevelDropDown.getNumEntries() == RazorMissionsCampaign::kMissionCount
                && razorMenu.houseChoices.count == static_cast<int>(RazorMissionsCampaign::kPlayableHouses.size()),
                "Razor Missions menu did not offer 5 houses and 10 playable missions");
        capture(razorMenu, "razor-missions");

        auto razorOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        razorOptions.concreteRequired = false;
        razorOptions.fogOfWar = false;
        struct RazorExpect { int players; int alliance; int tech; };
        constexpr RazorExpect razorExpected[RazorMissionsCampaign::kMissionCount] = {
            {2, 1, 3}, {2, 1, 4}, {3, 1, 5}, {4, 1, 6}, {4, 2, 7},
            {5, 1, 7}, {5, 2, 8}, {6, 1, 8}, {6, 3, 8}, {6, 4, 8}
        };
        for(int mission = 1; mission <= RazorMissionsCampaign::kMissionCount; ++mission) {
            const HOUSETYPE chosen = RazorMissionsCampaign::kPlayableHouses[(mission - 1) % RazorMissionsCampaign::kPlayableHouses.size()];
            GameInitSettings init = GameInitSettings::razorMissionsCampaign(chosen, mission, false, razorOptions);
            require(init.isRazorMissionsCampaign() && !init.isDuneCityCampaign(),
                    "Razor Missions init flags mismatch");
            require(!RazorMissionsCampaign::missionName(init.getFilename()).empty(),
                    "Missing Razor Missions briefing name: " + init.getFilename());
            init.randomSeed = 100 + mission;
            for(int h = 0; h < NUM_HOUSES; ++h) {
                if(!isHouseAvailable(static_cast<HOUSETYPE>(h))) continue;
                if(h == chosen) {
                    GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h), 1);
                    info.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
                    init.addHouseInfo(info);
                } else {
                    GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h), 2);
                    info.addPlayerInfo({getHouseNameByNumber(static_cast<HOUSETYPE>(h)), "qBotHard"});
                    init.addHouseInfo(info);
                }
            }
            auto game = std::make_unique<Game>();
            currentGame = game.get();
            game->bReplay = true;
            game->initGame(init);
            game->bReplay = false;
            game->initializeGameLoop();

            const auto& exp = razorExpected[mission - 1];
            require(currentGameMap && currentGameMap->getSizeX() == 64 && currentGameMap->getSizeY() == 64,
                    "Razor mission " + std::to_string(mission) + " wrong dimensions");
            require(game->techLevel == exp.tech,
                    "Razor mission " + std::to_string(mission) + " wrong techLevel");
            const House* playerHouse = game->getHouse(chosen);
            require(playerHouse && playerHouse->getTeamID() == 1 && pLocalHouse == playerHouse,
                    "Razor mission " + std::to_string(mission) + " player house missing");
            int active = 0;
            std::map<int, int> enemyAlliances;
            for(int h = 0; h < NUM_HOUSES; ++h) {
                const House* house = game->getHouse(h);
                if(!house || house->isNatives()) continue;
                ++active;
                if(h != chosen) ++enemyAlliances[house->getTeamID()];
            }
            int largestAlliance = 0;
            for(const auto& [team, sz] : enemyAlliances) largestAlliance = std::max(largestAlliance, sz);
            require(active == exp.players && largestAlliance == exp.alliance,
                    "Razor mission " + std::to_string(mission) + " houses/alliance mismatch");

            if(mission == 1) {
                // Step mission 1 far enough for the air-dropped MCV to deploy and the enemy QuantBot
                // to build beyond its Construction Yard (catches Campaign fixed-base mode stalling MCV starts).
                for(int step = 0; step < 4500 && !game->hasFinished(); ++step) {
                    game->updateGameState();
                }
                const House* enemyHouse = nullptr;
                for(int h = 0; h < NUM_HOUSES; ++h) {
                    const House* house = game->getHouse(h);
                    if(house && !house->isNatives() && house->getTeamID() != playerHouse->getTeamID()) {
                        enemyHouse = house;
                        break;
                    }
                }
                require(enemyHouse && enemyHouse->getNumStructures() >= 2,
                        "Razor mission 1 enemy AI failed to build structures after MCV deployment (got "
                        + std::to_string(enemyHouse ? enemyHouse->getNumStructures() : 0) + ")");

                require(game->canSkipMission(), "Razor mission 1 should allow skip");
                game->confirmSkipMission();
                for(int step = 0; step < 32 && !game->hasFinished(); ++step) {
                    game->cmdManager.executeCommands(game->getGameCycleCount());
                    game->gameCycleCount++;
                }
                require(game->wasMissionSkipped() && game->whatNext() == GAME_NEXTMISSION
                        && game->getNextGameInitSettings().getFilename() == RazorMissionsCampaign::filename(2),
                        "Razor mission 1 skip did not advance to RAZOR_M02.INI");
            }
            if(mission == RazorMissionsCampaign::kMissionCount) {
                game->setGameWon();
                const std::string payload = game->buildMatchAnalyticsPayload(true);
                require(contains(payload, "\"kind\":\"razor\"") && contains(payload, "\"total_missions\":10"),
                        "Razor mission 10 win analytics mismatch: " + payload);
                require(game->whatNext() == GAME_DEBRIEFING_WIN && game->whatNext() == GAME_RETURN_TO_MENU,
                        "Razor mission 10 win did not finish campaign");
            }
            game.reset();
            currentGame = nullptr;
            pLocalHouse = nullptr;
            pLocalPlayer = nullptr;
            resetHouseVisualHouseMapping();
        }
    }

    SDL_Log("SCENARIO_PASS: dunecity_campaign");
    return MENU_QUIT_DEFAULT;
}
