#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <FileClasses/LoadSavePNG.h>
#include <Menu/CivWarsMenu.h>
#include <Menu/HouseChoiceMenu.h>
#include <misc/draw_util.h>
#include <structures/StructureBase.h>
#include <set>
#include <misc/DuneCityCampaign.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <sand.h>

#include <array>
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
        int position = -1; // Original map tile occupied by the player's yard or MCV.
    };
    constexpr Start starts[][9] = {
        {{64,2,0}, {96,3,0}, {128,4,0}, {384,4,0,3472}, {160,5,1}, {192,6,1},
         {256,6,0,7368}, {256,8,0,25608}, {384,8,0,63355}},
        {{32,2,0}, {192,2,0,26257}, {48,3,0}, {64,4,0}, {192,4,0,1366}, {96,5,1},
         {192,7,1}, {256,8,1}, {256,8,1}},
        {{128,2,0,3863}, {256,2,0,1799}, {128,3,0,8593}, {128,4,0,128}, {192,4,0,34950},
         {128,6,1}, {224,7,1}, {256,8,1}, {256,8,0}}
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
        if(generated) require(atreides->getCredits() == 5000, "Unexpected starting credits");
        const int wantAllies = start.allies;
        int allies = 0;
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const House* house = game->getHouse(h);
            if(!house || house->isNatives()) continue;
            ++activeHouses;
            if(h != HOUSE_ATREIDES) {
                if(house->getTeamID() == atreides->getTeamID()) ++allies;
                if(generated) require(house->getCredits() == 5000, "Unexpected computer credits");
            }
        }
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

    SDL_Log("SCENARIO_PASS: dunecity_campaign");
    return MENU_QUIT_DEFAULT;
}
