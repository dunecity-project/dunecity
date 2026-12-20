#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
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
    require(DuneCityCampaign::kMissions == 16, "Expected 16 DuneCity campaign missions");
    require(DuneCityCampaign::isAvailable(), "Not all 16 DuneCity campaign maps are bundled");

    static constexpr std::array<int, 16> kExpectedSize = {
        32, 32, 48, 48, 64, 64, 96, 96, 128, 128, 192, 192, 256, 256, 256, 256
    };
    static constexpr std::array<int, 16> kExpectedPlayers = {
        2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 8, 8
    };
    // Computer allies beside Atreides (scripts/gen_city_campaign.py ALLIES).
    static constexpr std::array<int, 16> kExpectedAllies = {
        0, 0, 1, 1, 1, 1, 2, 1, 2, 1, 2, 1, 1, 1, 0, 0
    };
    // Build-mission enemy starting credits (scripts/gen_city_campaign.py BUILD_ENEMY_CREDITS).
    static constexpr std::array<int, 16> kBuildEnemyCredits = {
        5000, 0, 5000, 0, 5000, 0, 5000, 0, 5000, 0, 7500, 0, 10000, 0, 12500, 0
    };

    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.concreteRequired = false;
    options.fogOfWar = false;

    for(int mission = 1; mission <= DuneCityCampaign::kMissions; ++mission) {
        GameInitSettings init = GameInitSettings::duneCityCampaign(mission, false, options);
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

        const int expectedSize = kExpectedSize[mission - 1];
        const int expectedPlayers = kExpectedPlayers[mission - 1];
        const bool isStreetFight = DuneCityCampaign::isStreetFightMission(mission);

        require(currentGameMap != nullptr
                && currentGameMap->getSizeX() == expectedSize
                && currentGameMap->getSizeY() == expectedSize,
                "Mission " + std::to_string(mission) + " wrong map dimensions");

        int activeHouses = 0;
        const House* atreides = game->getHouse(HOUSE_ATREIDES);
        require(atreides != nullptr && atreides->getTeamID() == 1,
                "Mission " + std::to_string(mission) + " missing Atreides on Team 1");
        require(atreides->getCredits() == 5000,
                "Mission " + std::to_string(mission) + " Atreides credits != 5000: "
                + std::to_string(atreides->getCredits()));

        const int wantAllies = kExpectedAllies[mission - 1];
        int allies = 0;
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const House* house = game->getHouse(h);
            if(!house || house->isNatives()) continue;
            ++activeHouses;
            if(h != HOUSE_ATREIDES) {
                if(house->getTeamID() == atreides->getTeamID()) ++allies;
                const bool ally = house->getTeamID() == atreides->getTeamID();
                const int wantCredits = isStreetFight ? 0 : ally ? 5000 : kBuildEnemyCredits[mission - 1];
                require(house->getCredits() == wantCredits,
                        "Mission " + std::to_string(mission) + " house " + std::to_string(h)
                        + " credits=" + std::to_string(house->getCredits())
                        + " expected=" + std::to_string(wantCredits));
            }
        }
        require(allies == wantAllies,
                "Mission " + std::to_string(mission) + " allies=" + std::to_string(allies)
                + " expected=" + std::to_string(wantAllies));
        require(activeHouses == expectedPlayers,
                "Mission " + std::to_string(mission) + " activeHouses=" + std::to_string(activeHouses)
                + " expected=" + std::to_string(expectedPlayers));

        if(!isStreetFight) {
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
        } else {
            require(atreides->getProducedPower() >= atreides->getPowerRequirement(),
                    "Mission " + std::to_string(mission) + " Street Fight power deficit");
            require(atreides->getNumItems(Structure_StarPort) >= 1
                    && atreides->getNumItems(Structure_Stadium) >= 1
                    && atreides->getNumItems(Structure_RepairYard) >= 1,
                    "Mission " + std::to_string(mission) + " missing Starport/Stadium/RepairYard");
        }

        // Verify Skip Mission never counts as a victory in game state, flow, or leaderboard stats.
        if(mission == 1 || mission == 2) {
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
            require(game->getNextGameInitSettings().getMission() == mission + 1,
                    "Skipped mission did not advance to next mission number");

            const std::string payload = game->buildMatchAnalyticsPayload(true);
            require(contains(payload, "\"outcome\":\"skipped\""), "Skipped analytics missing outcome=skipped: " + payload);
            require(contains(payload, "\"skipped\":true"), "Skipped analytics missing skipped=true");
            require(contains(payload, "\"winning_house\":-1"), "Skipped analytics must have winning_house=-1");
            require(contains(payload, "\"result\":\"skipped\""), "Skipped analytics missing player result=skipped");
            require(!contains(payload, "\"result\":\"winner\""), "Skipped analytics must never mark any winner");
            require(contains(payload, "\"kind\":\"dunecity\"")
                    && contains(payload, "\"total_missions\":16"),
                    "Skipped analytics missing DuneCity campaign metadata");
        }

        // Verify a genuine victory records full leaderboard stats and campaign progression.
        if(mission == 6 || mission == 16) {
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
                    && contains(payload, "\"mode\":\"street_fight\""),
                    "Win analytics missing DuneCity street_fight metadata");
            require(game->whatNext() == GAME_DEBRIEFING_WIN, "Win should enter GAME_DEBRIEFING_WIN");
            if(mission == 16) {
                require(game->whatNext() == GAME_RETURN_TO_MENU, "Final mission win should return to menu");
            }
        }

        game.reset();
        currentGame = nullptr;
        pLocalHouse = nullptr;
        pLocalPlayer = nullptr;
        resetHouseVisualHouseMapping();
    }

    SDL_Log("SCENARIO_PASS: dunecity_campaign");
    return MENU_QUIT_DEFAULT;
}
