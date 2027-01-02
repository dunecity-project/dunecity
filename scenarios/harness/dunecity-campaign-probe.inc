#include <Game.h>
#include <Bullet.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <FileClasses/LoadSavePNG.h>
#include <Menu/BriefingMenu.h>
#include <Menu/CivWarsMenu.h>
#include <Menu/HouseChoiceMenu.h>
#include <Menu/OptionsMenu.h>
#include <Menu/PlaySetup.h>
#include <Menu/RandomSkirmishMenu.h>
#include <Menu/SinglePlayerMenu.h>
#include <MapEditor/SkirmishGenerator.h>
#include <misc/draw_util.h>
#include <misc/MegaDriveGraphics.h>
#include <misc/StartLink.h>
#include <Network/OnlineModPolicy.h>
#include <structures/StructureBase.h>
#include <units/MCV.h>
#include <set>
#include <misc/DuneCityCampaign.h>
#include <misc/RazorMissionsCampaign.h>
#include <misc/RazorMissionRules.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/INIFile.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <players/PlayerFactory.h>
#include <players/RazorAIPlayer.h>
#include <misc/IMemoryStream.h>
#include <misc/OMemoryStream.h>
#include <sand.h>
#include <SoundPlayer.h>
#include <FileClasses/SFXManager.h>
#include <FileClasses/music/AlternativeMusicPlayer.h>

#include "razor-combat.inc"
#include "razor-round3-ai.inc"
#include "razor-round3-combat.inc"
#include "razor-round3-air.inc"
#include "razor-stats.inc"
#include "razor-round3-ui.inc"
#include "razor-round4.inc"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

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

// Runs startSinglePlayerGame unattended and notes the graphics style of each match as its main loop starts.
struct CampaignRun {
    Point proceed;                          // The Mentat's Proceed button.
    std::function<void(Game&)> started;
    std::vector<int> styles;

    CampaignRun() {
        SDL_LogGetOutputFunction(&log, &logData);
        SDL_LogSetOutputFunction(onLog, this);
    }
    CampaignRun(const CampaignRun&) = delete;
    ~CampaignRun() {
        SDL_RemoveTimer(clicks);
        SDL_LogSetOutputFunction(log, logData);
    }

    void play(const GameInitSettings& init) {
        styles.clear();
        clicks = SDL_AddTimer(20, onClick, this);
        startSinglePlayerGame(init);
        SDL_RemoveTimer(clicks);
        clicks = 0;
        SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    }

private:
    SDL_LogOutputFunction log = nullptr;
    void* logData = nullptr;
    SDL_TimerID clicks = 0;

    static void onLog(void* data, int category, SDL_LogPriority priority, const char* message) {
        auto& run = *static_cast<CampaignRun*>(data);
        run.log(run.logData, category, priority, message);
        if(std::string(message) != "Starting game...") return;
        run.styles.push_back(settings.video.graphicsStyle);
        if(run.started) run.started(*currentGame);
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        SDL_PushEvent(&quit);
    }

    static Uint32 onClick(Uint32 interval, void* data) {
        const Point at = static_cast<CampaignRun*>(data)->proceed;
        for(const Uint32 type : {SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP}) {
            SDL_Event click{};
            click.type = type;
            click.button.button = SDL_BUTTON_LEFT;
            click.button.clicks = 1;
            click.button.x = at.x;
            click.button.y = at.y;
            SDL_PushEvent(&click);
        }
        return interval;
    }
};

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
        require(allMods.size() >= 7 && allMods[0].name == "vanilla" && allMods[1].name == "Razor"
                && allMods[2].name == "FullVersion" && allMods[3].name == "TournamentEdition"
                && allMods[4].name == "SegaOriginal" && allMods[5].name == "dunecity" && allMods[6].name == "Tornie",
                "ModManager::listMods() must start with Vanilla, Razor, FullVersion, TournamentEdition, SegaOriginal, Dune City, Tornie");
        require(choices.size() >= 7 && choices[0].name == "vanilla" && choices[1].name == "Razor"
                && choices[2].name == "FullVersion" && choices[3].name == "TournamentEdition"
                && choices[4].name == "SegaOriginal" && choices[5].name == "dunecity" && choices[6].name == "Tornie",
                "ModManager::listModChoices() must start with Vanilla, Razor, FullVersion, TournamentEdition, SegaOriginal, Dune City, Tornie");
        require(OnlineModPolicy::approved("Razor") && OnlineModPolicy::approved("FullVersion")
                && OnlineModPolicy::approved("TournamentEdition") && OnlineModPolicy::approved("SegaOriginal"),
                "All four Sega Mega Drive mods must be online-approved");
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
        const auto countCircleHouses = [](const HouseChoiceMenu& menu) {
            int visible = 0;
            for(const auto& button : menu.houseCircleButtons) visible += button.isVisible() ? 1 : 0;
            return visible;
        };
        require(!classic.houseLeftButton.isVisible() && !classic.houseRightButton.isVisible()
                && classic.houseChoices.count >= 8 && countCircleHouses(classic) == classic.houseChoices.count,
                "Classic Campaign must show every Vanilla house in the circle without scroll arrows");
        capture(classic, "classic-vanilla");
        // Click a house beyond the old 3-slot window and verify it selects directly.
        classic.houseCircleButtons[classic.houseChoices.count - 1].pOnClick();
        require(HouseChoiceMenu::s_house == classic.houseChoices[classic.houseChoices.count - 1],
                "Clicking outer Classic house crest did not select it");
        classic.houseCircleButtons[0].pOnClick();
        if(classic.campaignMapsDropDown.isEnabled()) {
            classic.campaignMapsDropDown.setSelectedItem(1, true);
            require(!classic.houseLeftButton.isVisible() && !classic.houseRightButton.isVisible()
                    && countCircleHouses(classic) == classic.houseChoices.count,
                    "Classic Reworked maps must show all houses in the circle without scroll arrows");
            capture(classic, "classic-reworked");
            classic.campaignMapsDropDown.setSelectedItem(0, true);
        }
        const auto tornieIt = std::find_if(classic.availableMods.begin(), classic.availableMods.end(),
                                           [](const ModInfo& mod) { return mod.name == "Tornie"; });
        require(tornieIt != classic.availableMods.end(), "Tornie mod missing from Classic Campaign dropdown");
        classic.modDropDown.setSelectedItem(static_cast<int>(tornieIt - classic.availableMods.begin()), true);
        require(!classic.houseLeftButton.isVisible() && !classic.houseRightButton.isVisible()
                && classic.houseChoices.count == 12 && countCircleHouses(classic) == 12,
                "Classic Tornie mod must show all 12 houses in the circle without scroll arrows");
        for(int i = 0; i < classic.houseChoices.count; ++i) {
            SDL_Surface* greySurf = pGFXManager->getUIGraphicSurface(UI_Herald_Grey, classic.houseChoices[i]);
            require(greySurf != nullptr && greySurf->format->BytesPerPixel == 4,
                    "Grey herald surface missing or non-RGBA32 for house " + std::to_string(classic.houseChoices[i]));
            for(int y = 0; y < greySurf->h; ++y) {
                const auto* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(greySurf->pixels) + y * greySurf->pitch);
                for(int x = 0; x < greySurf->w; ++x) {
                    Uint8 r = 0, g = 0, b = 0, a = 0;
                    SDL_GetRGBA(row[x], greySurf->format, &r, &g, &b, &a);
                    require(a == 0 || (r == g && g == b),
                            "Grey herald has non-monochrome pixel for house " + std::to_string(classic.houseChoices[i]));
                }
            }
        }
        capture(classic, "classic-tornie");
        classic.modDropDown.setSelectedItem(0, true);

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

        if(index == 0 && mission == 1) {
            // Guard rail: gas, flames and the Death Hand landed without a sound outside Razor.
            const Coord at(currentGameMap->getSizeX() / 2, currentGameMap->getSizeY() / 2);
            const auto shooter = std::find_if(structureList.begin(), structureList.end(), [&](const StructureBase* structure) { return structure->getOwner() == atreides; });
            require(shooter != structureList.end(), "Mission 1 gives the player no building");
            currentGameMap->getTile(at)->setExplored(HOUSE_ATREIDES, 0);
            static Uint8 quiet[64] = {};
            static Mix_Chunk nothingYet = {0, quiet, sizeof(quiet), 0};
            const bool soundWasOn = soundPlayer->soundOn;
            soundPlayer->setSound(true);
            for(const auto& [projectile, sound] : {std::pair{Bullet_DRocket, Sound_ExplosionGas},
                    std::pair{Bullet_Flame, Sound_ExplosionSmall}, std::pair{Bullet_LargeRocket, Sound_ExplosionLarge}}) {
                for(int channel = 0; channel < Mix_AllocateChannels(-1); ++channel) Mix_PlayChannel(channel, &nothingYet, 0);
                Mix_HaltChannel(-1);
                Coord centre = at * TILESIZE + Coord(TILESIZE / 2, TILESIZE / 2);
                Coord target = centre;
                auto* bullet = new Bullet((*shooter)->getObjectID(), &centre, &target, projectile, 0, false, nullptr);
                bulletList.push_back(bullet);
                bullet->destroy();
                bool heard = false;
                for(int channel = 6; channel <= 8; ++channel) heard |= Mix_GetChunk(channel) == pSFXManager->getSound(sound);
                require(heard, "Projectile " + std::to_string(projectile) + " landed without its sound");
            }
            Mix_HaltChannel(-1);
            soundPlayer->setSound(soundWasOn);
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

    // Razor Missions: the 153 missions of the hacks' 17 campaigns, on the Razor mod.
    {
        const auto attackChunk = [](Uint32 itemID, int bulletID) -> Mix_Chunk* {
            Mix_Chunk* chunk = nullptr;
            return pSFXManager->getAttackSound(itemID, bulletID, chunk) ? chunk : nullptr;
        };
        const auto usualSounds = [&] {
            return pSFXManager->modSounds.files.empty() && attackChunk(Unit_Tank, Bullet_ShellMedium) == nullptr
                && pSFXManager->isVoiceSilent(EnemyUnitsDetected, HOUSE_ATREIDES)
                && !pSFXManager->isVoiceSilent(UnitDeployed, HOUSE_ATREIDES)
                && musicPlayer->getModSoundtrack().empty();
        };
        require(usualSounds(), "Another mod than Razor has the hack's sounds or music");
        {
            // Even in DuneCity (non-Razor), players can pick Sega Mega Drive or Razor soundtracks live.
            const std::string prevTrack = settings.audio.soundtrack;
            const bool prevOn = musicPlayer->isMusicOn();
            settings.audio.playMusic = true;
            settings.audio.soundtrack = "sega";
            updateMusicPlayerForActiveMod();
            auto* picked = dynamic_cast<AlternativeMusicPlayer*>(musicPlayer.get());
            require(picked != nullptr && picked->pack.trackCount(MUSIC_PEACE) == 5,
                    "DuneCity could not switch to Sega Mega Drive music");
            settings.audio.soundtrack = "razor";
            updateMusicPlayerForActiveMod();
            picked = dynamic_cast<AlternativeMusicPlayer*>(musicPlayer.get());
            require(picked != nullptr && picked->pack.trackCount(MUSIC_PEACE) == 10,
                    "DuneCity could not switch to Razor Mega Drive music");
            settings.audio.soundtrack = prevTrack;
            settings.audio.playMusic = prevOn;
            updateMusicPlayerForActiveMod();
            musicPlayer->setMusic(prevOn, MUSIC_MENU);
        }
        require(RandomSkirmish::activateMod("Razor"), "Could not activate the Razor mod");
        {
            // Every sound, voice and song that the importer took from the ROM is found, loads and is used.
            const auto& sounds = pSFXManager->modSounds;
            const INIFile list(pFileManager->openFile("SOUNDS.INI").get());
            const auto listed = [&](const char* section) {
                size_t names = 0;
                for([[maybe_unused]] const auto& key : list.getSection(section)) ++names;
                return names;
            };
            require(sounds.files.size() == 46 && sounds.sounds.size() == listed("Sounds") && sounds.voices.size() == listed("Voices")
                    && sounds.impact.size() + sounds.impactByShooter.size() == listed("Impact") && sounds.attack.size() + 1 == listed("Attack")
                    && sounds.repeat.size() == listed("Repeat") && sounds.trooperClose != nullptr,
                    "Some of the hack's sounds did not load");
            const auto heard = [&](Mix_Chunk* chunk, const char* file) { return chunk != nullptr && chunk == sounds.files.at(file).get(); };
            require(heard(attackChunk(Unit_Tank, Bullet_ShellMedium), "sfx_051.ogg")
                    && heard(attackChunk(Unit_SiegeTank, Bullet_ShellLarge), "sfx_031.ogg")
                    && heard(attackChunk(Unit_Trooper, Bullet_SmallRocket), "sfx_074.ogg")
                    && heard(attackChunk(Unit_Trooper, Bullet_ShellSmall), "sfx_050.ogg")
                    && heard(attackChunk(Unit_EliteSiegeTank, Bullet_SmallRocket), "sfx_074.ogg")
                    && !heard(attackChunk(Unit_EliteSiegeTank, Bullet_ShellLarge), "sfx_074.ogg")
                    && heard(pSFXManager->getSound(Sound_ExplosionStructure), "sfx_081.ogg")
                    && heard(pSFXManager->getVoice(ConstructionComplete, HOUSE_ORDOS), "sfx_065.ogg")
                    && pSFXManager->isVoiceSilent(UnitDeployed, HOUSE_ATREIDES)
                    && !pSFXManager->isVoiceSilent(HouseOrdos, HOUSE_ATREIDES)
                    && pSFXManager->getVoiceRepeatTime(EnemyUnitsDetected) == 600000,
                    "The hack's sounds are on the wrong units or events");

            auto* music = dynamic_cast<AlternativeMusicPlayer*>(musicPlayer.get());
            require(music != nullptr && !music->getModSoundtrack().empty() && music->pack.trackCount(MUSIC_PEACE) == 10,
                    "Razor does not play the hack's ten songs");
            const bool wasOn = music->isMusicOn();
            music->setMusic(true, MUSIC_MENU);
            for(const MUSICTYPE occasion : {MUSIC_MENU, MUSIC_BRIEFING_H, MUSIC_BRIEFING_A, MUSIC_BRIEFING_O, MUSIC_BRIEFING_F, MUSIC_BRIEFING_S,
                    MUSIC_WIN_H, MUSIC_WIN_A, MUSIC_WIN_O, MUSIC_WIN_F, MUSIC_WIN_S, MUSIC_LOSE_H, MUSIC_LOSE_A, MUSIC_LOSE_O, MUSIC_LOSE_F,
                    MUSIC_LOSE_S, MUSIC_MAPCHOICE, MUSIC_FINALE_H, MUSIC_CREDITS, MUSIC_PEACE}) {
                music->changeMusic(occasion);
                require(music->music != nullptr && !music->usingCurrentPlayer && music->isMusicPlaying(),
                        std::string("No song of the hack for ") + SoundtrackPack::slotName(occasion));
            }
            const auto* playing = music->music;
            music->changeMusic(MUSIC_ATTACK);
            require(music->music == playing, "An attack must not change the song in Razor: the hack has no battle music");
            music->setMusic(wasOn, MUSIC_MENU);

            // The player's other choices: the hack's Russian voices, one set for each house, and its CD soundtrack.
            const std::string content = ModManager::instance().installerContentHash("Razor");
            require(!content.empty() && !std::filesystem::exists(ModManager::instance().getModPath("Razor") + "/data/music_cd"),
                    "The CD soundtrack was copied to the player's folder or changed what counts as the Razor mod");
            require(pSFXManager->isVoiceSilent(StructureLost, HOUSE_ATREIDES), "The hack's English voice does not report a lost building");
            settings.audio.modVoices = "Russian";
            settings.audio.cdSoundtrack = true;
            pSFXManager->reloadVoices();
            size_t houseVoices = 0;
            for(const char* house : {"Harkonnen", "Ordos", "Sardaukar"}) houseVoices += listed((std::string("Voices Russian ") + house).c_str());
            require(sounds.houseVoices.size() == houseVoices && houseVoices > 0
                    && heard(pSFXManager->getVoice(ConstructionComplete, HOUSE_HARKONNEN), "ru_106.ogg")
                    && heard(pSFXManager->getVoice(ConstructionComplete, HOUSE_ORDOS), "ru_116.ogg")
                    && heard(pSFXManager->getVoice(ConstructionComplete, HOUSE_FREMEN), "ru_065.ogg")
                    && heard(pSFXManager->getVoice(YesSir, HOUSE_ORDOS), "ru_067.ogg")
                    && heard(attackChunk(Unit_Tank, Bullet_ShellMedium), "sfx_051.ogg")
                    && !pSFXManager->isVoiceSilent(StructureLost, HOUSE_ATREIDES)
                    && pSFXManager->isVoiceSilent(UnitDeployed, HOUSE_ATREIDES),
                    "The hack's Russian voices are missing or on the wrong house");
            updateMusicPlayerForActiveMod();
            music = dynamic_cast<AlternativeMusicPlayer*>(musicPlayer.get());
            require(music != nullptr && music->pack.name == "Razor Missions CD" && music->pack.trackCount(MUSIC_PEACE) == 10
                    && music->pack.trackCount(MUSIC_ATTACK) == 10, "Razor does not play the CD soundtrack");
            music->setMusic(true, MUSIC_MENU);
            for(int occasion = 0; occasion < MUSIC_NUM_MUSIC_TYPES; ++occasion) {
                if(occasion == MUSIC_GAMESTAT || occasion == MUSIC_MEANWHILE) continue;
                music->changeMusic(static_cast<MUSICTYPE>(occasion));
                require(music->music != nullptr && !music->usingCurrentPlayer && music->isMusicPlaying(),
                        std::string("No CD track for ") + SoundtrackPack::slotName(static_cast<MUSICTYPE>(occasion)));
            }
            music->changeMusic(MUSIC_PEACE);
            music->changeMusic(MUSIC_ATTACK);
            require(music->getCurrentMusicType() == MUSIC_ATTACK, "An attack must start the CD's battle music");
            {
                OptionsMenu optionsMenu;
                optionsMenu.showPage(2);
                capture(optionsMenu, "options-audio");
            }
            settings.audio.modVoices.clear();
            settings.audio.cdSoundtrack = false;
            pSFXManager->reloadVoices();
            updateMusicPlayerForActiveMod();
            musicPlayer->setMusic(wasOn, MUSIC_MENU);
        }
        HouseChoiceMenu razorMenu(false, false, false, HouseChoiceMenu::CampaignMode::RazorMissions);
        require(razorMenu.razorSetButtons.size() == 7, "Sega Campaigns menu did not offer all seven pack tabs");
        int campaigns = 0;
        for(int set = static_cast<int>(RazorMissionsCampaign::kSets.size()) - 1; set >= 0; --set) {
            require(RazorMissionsCampaign::available(set), std::string("Missing maps of ") + RazorMissionsCampaign::kSets[set].name);
            require(razorMenu.razorSetButtons[set].isVisible() && razorMenu.razorSetButtons[set].isEnabled(),
                    "Sega hack tab was hidden or disabled");
            razorMenu.razorSetButtons[set].pOnClick();
            require(HouseChoiceMenu::getRazorSet() == set && razorMenu.razorSetButtons[set].getToggleState()
                    && ModManager::instance().getActiveModName() == RazorMissionsCampaign::kSets[set].mod,
                    "Clicking Sega hack tab did not select it or switch its mod");
            require(!razorMenu.houseLeftButton.isVisible() && !razorMenu.houseRightButton.isVisible(),
                    "Sega house circle must show every house without scroll arrows");
            int visibleHouses = 0;
            for(const auto& button : razorMenu.houseCircleButtons) visibleHouses += button.isVisible() ? 1 : 0;
            require(visibleHouses == razorMenu.houseChoices.count,
                    "Not every house of the Sega pack was visible in the circle");
            require(razorMenu.startLevelDropDown.getNumEntries() == 9 && razorMenu.hostCoopButton.isEnabled(),
                    "Sega Campaigns menu did not offer nine missions");
            campaigns += razorMenu.houseChoices.count;
            capture(razorMenu, "razor-missions" + std::string(set ? "-" + std::to_string(set) : ""));
        }
        require(campaigns == 25, "Sega Campaigns menu did not offer all 25 campaigns (17 Razor + 5 Full Version + 3 Sega 1993)");

        // Numbers of the hack's own R82 V25 unit table: the hull points, price and damage of five units.
        struct Stats { int item; const char* name; int hitPoints, price, damage; };
        constexpr Stats stats[] = {
            {Unit_FlameTank, "Rhino", 1000, 600, 90}, {Unit_ChemicalSiegeTank, "Eradicator", 2000, 6000, 1000},
            {Unit_RocketTrike, "Pitbull", 600, 300, 45}, {Unit_SonicTrike, "Stingray", 400, 2500, 150},
            {Unit_SiegeTank, "Mammoth", 1000, 1200, 90}
        };

        auto razorOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        require(razorOptions.manualCarryallDrops, "Razor must start with Manual Carryall Drops on");
        auto researching = settings.gameOptions;
        researching.researchLab = true;
        require(!ModManager::instance().loadEffectiveGameOptions(researching).researchLab,
                "The Research Lab must stay a Dune City rule");
        const auto campaignInit = [&](HOUSETYPE chosen, int mission, bool helper = false, int set = 0) {
            GameInitSettings init = GameInitSettings::razorMissionsCampaign(chosen, mission, false, razorOptions, set);
            init.randomSeed = 100 + mission;
            for(int h = 0; h < NUM_HOUSES; ++h) {
                if(!isHouseAvailable(static_cast<HOUSETYPE>(h))) continue;
                GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h), h == chosen ? 1 : 2);
                if(h == chosen) {
                    info.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
                    if(helper) info.addPlayerInfo({getHouseNameByNumber(static_cast<HOUSETYPE>(h)), "qBotBrutal"});
                } else {
                    info.addPlayerInfo({getHouseNameByNumber(static_cast<HOUSETYPE>(h)), "qBotHard"});
                }
                init.addHouseInfo(info);
            }
            return init;
        };
        const auto start = [&](HOUSETYPE chosen, int mission, bool helper = false, int set = 0) {
            auto game = std::make_unique<Game>();
            currentGame = game.get();
            game->bReplay = true;
            game->initGame(campaignInit(chosen, mission, helper, set));
            game->bReplay = false;
            game->initializeGameLoop();
            return game;
        };
        const auto finish = [](std::unique_ptr<Game>& game) {
            game.reset();
            currentGame = nullptr;
            pLocalHouse = nullptr;
            pLocalPlayer = nullptr;
            resetHouseVisualHouseMapping();
        };
        const auto run = [](Game& game, int cycles) {
            for(int step = 0; step < cycles && !game.hasFinished(); ++step) game.updateGameState();
        };

        for(int set = 0; set < static_cast<int>(RazorMissionsCampaign::kSets.size()); ++set) {
            const std::string wantMod = RazorMissionsCampaign::kSets[set].mod;
            if(ModManager::instance().getActiveModName() != wantMod) {
                require(RandomSkirmish::activateMod(wantMod), "Could not activate Sega campaign mod: " + wantMod);
                razorOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
            }
            const bool isFullVersion = (wantMod == "FullVersion");
            const bool isSegaOriginal = (wantMod == "SegaOriginal");
            for(const HOUSETYPE chosen : RazorMissionsCampaign::kSets[set].houses) {
            if(chosen == HOUSE_INVALID) continue;
            for(int mission = 1; mission <= RazorMissionsCampaign::kMissionCount; ++mission) {
                const std::string name = RazorMissionsCampaign::filename(chosen, mission, set);
                const INIFile map(pFileManager->openCampaignFile(name).get());
                auto game = start(chosen, mission, false, set);
                const House* player = game->getHouse(chosen);
                require(player && player->getTeamID() == 1 && pLocalHouse == player && game->techLevel == mission,
                        name + " has no player house or the wrong tech level");
                require(currentGameMap->getSizeX() == map.getIntValue("MAP", "SizeX", 0)
                        && currentGameMap->getSizeY() == map.getIntValue("MAP", "SizeY", 0)
                        && RazorMissionRules::active(*game) && !RazorMissionRules::describe(*game).empty(),
                        name + " lost its map size or its win rules");
                for(int h = 0; h < NUM_HOUSES; ++h) {
                    const House* house = game->getHouse(h);
                    if(!house || house->isNatives()) continue;
                    const auto section = getHouseNameByNumber(static_cast<HOUSETYPE>(h));
                    bool known = map.hasSection(section);
                    // Some houses only send reinforcements and have no entry of their own.
                    if(!known && map.hasSection("REINFORCEMENTS"))
                        for(const auto& wave : map.getSection("REINFORCEMENTS"))
                            known = known || strToLower(wave.getStringValue()).rfind(strToLower(section) + ",", 0) == 0;
                    require(known, name + " started a house the hack does not have: " + section);
                    if(!isFullVersion || h != HOUSE_MERCENARY) {
                        const std::string brain = map.getStringValue(section, "Brain", "");
                        const int wantTeam = brain == "Team1" ? 1 : brain == "Team3" ? 3 : 2;
                        require(house->getTeamID() == wantTeam,
                                name + " has the wrong alliance for " + section);
                    }
                }
                const int units = static_cast<int>(unitList.size());
                const int structures = static_cast<int>(structureList.size());
                int expectedStructures = 0, expectedUnits = 0;
                for(const auto& key : map.getSection("STRUCTURES")) {
                    if(key.getKeyName().rfind("ID", 0) == 0
                       || key.getStringValue().find("Wall") != std::string::npos) ++expectedStructures;
                }
                for(const auto& key : map.getSection("UNITS")) {
                    const std::string value = key.getStringValue();
                    ++expectedUnits;
                }
                SDL_Log("RAZOR_MISSION: file=%s units=%d/%d structures=%d/%d", name.c_str(),
                        units, expectedUnits, structures, expectedStructures);
                require(structures == expectedStructures && units >= expectedUnits - expectedUnits / 20,
                        name + " did not place the hack's units and buildings");

                if(isFullVersion) {
                    if(chosen == HOUSE_ATREIDES && mission == 1) {
                        require(resolveItemName(Unit_ChemicalSiegeTank) == "Annihilator"
                                && resolveItemName(Unit_EliteOrnithopter) == "SU-33"
                                && resolveItemName(Unit_SonicTrike) == "Sandstorm",
                                "Full Version unit names differ from the ROM");
                    }
                } else if(isSegaOriginal) {
                    if(chosen == HOUSE_ATREIDES && mission == 1) {
                        require(resolveItemName(Structure_HeavyFactory) == "Vehicle Factory"
                                && resolveItemName(Structure_WOR) == "Barracks"
                                && !game->objectData.data[Structure_IX][HOUSE_ATREIDES].enabled
                                && game->objectData.data[Structure_Palace][HOUSE_ATREIDES].price == 999
                                && game->objectData.data[Unit_Launcher][HOUSE_ATREIDES].weapondamage == 112
                                && game->objectData.data[Unit_Launcher][HOUSE_ATREIDES].weaponrange == 9
                                && game->objectData.data[Unit_Tank][HOUSE_ATREIDES].weapondamage == 38
                                && game->objectData.data[Unit_Tank][HOUSE_ATREIDES].hitpoints == 200
                                && !game->objectData.hasRazorDamageMultipliers,
                                "Sega Original (1993) names or unit/structure stats differ from the 1993 ROM");
                    }
                } else {
                    // Razor's factory levels apply even when the mission gives us a late building early.
                    for(const auto& [item, first] : std::initializer_list<std::pair<int, int>>{
                            {Unit_Carryall, 2}, {Unit_Ornithopter, 7}, {Unit_Infantry, 1}, {Unit_Troopers, 1},
                            {Unit_GasInfantry, 5}, {Unit_EliteSiegeTank, 7}, {Unit_Launcher, 4}, {Unit_Deviator, 5},
                            {Unit_Tank, 3}, {Unit_SiegeTank, 5}, {Unit_Devastator, 5}, {Unit_SonicTank, 5},
                            {Unit_Trike, 1}, {Unit_FlameTank, 4}, {Unit_Quad, 1}, {Unit_Harvester, 1}, {Unit_MCV, 1},
                            {Unit_TameSandworm, 5}, {Unit_EliteLauncher, 5}, {Unit_RocketTrike, 3},
                            {Unit_ChemicalSiegeTank, 9}, {Unit_SonicTrike, 6}, {Unit_EliteOrnithopter, 8}}) {
                        require(game->objectData.data[item][chosen].techLevel == first,
                                name + " wrong unlock mission for " + resolveItemName(item));
                    }
                    // The War Factory comes with mission 3 in Razor Missions and with mission 1 in Missions 2.
                    require(game->objectData.data[Structure_HeavyFactory][chosen].techLevel == (set == 1 ? 1 : 3)
                            && game->objectData.data[Structure_LightFactory][chosen].techLevel == (set == 0 ? 2 : 1)
                            && game->objectData.data[Unit_RocketTrike][chosen].weaponreloadtime == (set == 1 ? 318 : 255),
                            name + " does not have its hack's own unlock levels");
                }
                if(set == 1 && chosen == HOUSE_ATREIDES && mission == 9) {
                    // The next mission stays in the same hack, and the biggest maps survive a save.
                    OMemoryStream saved;
                    game->saveGame(saved);
                    finish(game);
                    game = std::make_unique<Game>();
                    currentGame = game.get();
                    IMemoryStream input(saved.getData(), saved.getDataLength());
                    game->loadSaveGame(input);
                    game->initializeGameLoop();
                    require(currentGameMap->getSizeX() == 125
                            && game->objectData.data[Structure_HeavyFactory][chosen].techLevel == 1
                            && GameInitSettings(game->getGameInitSettings(), 2, 0, 0).getFilename() == "RAZOR2_A02.INI",
                            "A loaded Missions 2 game lost its map, its unlock levels or its campaign");
                }
                if(set == 3 && mission == 9)
                    require(currentGameMap->getMegaDriveMetatileSheet() == 1, name + " does not use the Dynasty tileset");

                if(set == 0 && chosen == HOUSE_ATREIDES && mission == 1) {
                    for(const Stats& unit : stats) {
                        const auto& data = game->objectData.data[unit.item][HOUSE_ATREIDES];
                        require(resolveItemName(unit.item) == unit.name && data.hitpoints == unit.hitPoints
                                && data.price == unit.price && data.weapondamage == unit.damage,
                                std::string("Razor unit differs from the hack: ") + unit.name);
                    }
                    require(game->objectData.hasRazorDamageMultipliers
                            && game->objectData.razorDamageMultipliers[0][0] == 1536
                            && game->objectData.razorDamageMultipliers[0][1] == 64
                            && game->objectData.razorDamageMultipliers[1][1] == 512
                            && game->objectData.razorDamageMultipliers[1][4] == 1280
                            && game->objectData.razorDamageMultipliers[2][0] == 128     // 19.03.2026: heavy rockets do 50%
                            && game->objectData.razorDamageMultipliers[3][0] == 96
                            && game->objectData.razorDamageMultipliers[3][3] == 384
                            && game->objectData.razorDamageMultipliers[5][1] == 144,
                            "Razor R82 V25 damage multiplier table missing or mismatched");
                    // Verify runtime scaling against real live units in Razor Atreides 1.
                    for(const UnitBase* u : unitList) {
                        if(!u) continue;
                        if(u->isInfantry()) {
                            require(RazorMissionRules::scaleUnitDamage(20, Bullet_ShellSmall, Unit_Soldier, *u) == 120
                                    && RazorMissionRules::scaleUnitDamage(100, Bullet_ShellMedium, Unit_Tank, *u) == 37,
                                    "Razor V25 damage multiplier failed against infantry");
                            break;
                        }
                    }
                    for(const UnitBase* u : unitList) {
                        if(!u) continue;
                        if(u->getItemID() == Unit_Tank || u->getItemID() == Unit_SiegeTank) {
                            require(RazorMissionRules::scaleUnitDamage(20, Bullet_ShellSmall, Unit_Soldier, *u) == 5
                                    && RazorMissionRules::scaleUnitDamage(45, Bullet_SmallRocket, Unit_Trooper, *u) == 90
                                    && RazorMissionRules::scaleUnitDamage(100, Bullet_Sonic, Unit_SonicTank, *u) == 56,
                                    "Razor V25 damage multiplier failed against tracked armor");
                            break;
                        }
                    }
                    require(currentGameMap->getMegaDriveMetatile(21, 21, Terrain_Mountain) == 161
                            && currentGameMap->getMegaDriveMetatile(20, 21, Terrain_Rock) == 160
                            && currentGameMap->getMegaDriveMetatile(20, 21, Terrain_Slab) == -1,
                            "Razor Atreides 1 [MEGADRIVE_TILES] raw metatile layer missing or did not fall back on terrain change");
                    // A loaded save keeps the hack's own terrain art, and spice harvested since stays plain sand.
                    {
                        const int style = settings.video.graphicsStyle;
                        settings.video.graphicsStyle = GRAPHICS_STYLE_MEGADRIVE;
                        const auto terrainArt = [&](const std::string& name) {
                            game->drawScreen();
                            auto image = renderReadSurface(renderer);
                            require(image && SavePNG(image.get(), (out + "/" + name + ".png").c_str()) == 0, name + " capture failed");
                            std::vector<int> ids;
                            for(int y = 0; y < currentGameMap->getSizeY(); ++y)
                                for(int x = 0; x < currentGameMap->getSizeX(); ++x)
                                    ids.push_back(currentGameMap->getMegaDriveMetatile(x, y, currentGameMap->getTile(x, y)->getType()));
                            return ids;
                        };
                        Tile* spice = nullptr;
                        for(int y = 0; y < currentGameMap->getSizeY() && !spice; ++y)
                            for(int x = 0; x < currentGameMap->getSizeX() && !spice; ++x)
                                if(currentGameMap->getTile(x, y)->getType() == Terrain_Spice) spice = currentGameMap->getTile(x, y);
                        require(spice, "Razor Atreides 1 has no spice");
                        const Coord harvested = spice->getLocation();
                        spice->setType(Terrain_Sand);
                        const auto before = terrainArt("razor-terrain-new");
                        OMemoryStream saved;
                        game->saveGame(saved);
                        finish(game);
                        game = std::make_unique<Game>();
                        currentGame = game.get();
                        IMemoryStream input(saved.getData(), saved.getDataLength());
                        game->loadSaveGame(input);
                        game->initializeGameLoop();
                        require(terrainArt("razor-terrain-loaded") == before
                                && currentGameMap->getMegaDriveMetatile(21, 21, Terrain_Mountain) == 161
                                && currentGameMap->getMegaDriveMetatile(harvested.x, harvested.y, Terrain_Sand) == -1,
                                "A loaded Razor save lost the hack's terrain art");
                        // Verify Razor's Mega Drive terrain.png (used on Random Skirmish & non-[MEGADRIVE_TILES] maps)
                        // has seamless 4-corner dunes (zero dark cutoffs on sand-facing borders) and a seamless
                        // pebbled mountain interior (tile 51) with zero black cliff-bar pixels.
                        pGFXManager->ensureMegaDriveSpritesLoaded();
                        SDL_Surface* razorTerrain = pGFXManager->megaDriveObjPic[ObjPic_Terrain][HOUSE_HARKONNEN][1].get();
                        require(razorTerrain && razorTerrain->w == 352 && razorTerrain->h == 256,
                                "Razor Mega Drive terrain.png failed to load");
                        for(int idx = 20; idx < 36; ++idx) {
                            const int cm = idx - 20;
                            const int tx0 = (idx % 11) * 32, ty0 = (idx / 11) * 32;
                            auto checkSandEdge = [&](bool isRow, int fixedCoord, const char* side) {
                                for(int k = 0; k < 32; ++k) {
                                    const int px = isRow ? (tx0 + k) : (tx0 + fixedCoord);
                                    const int py = isRow ? (ty0 + fixedCoord) : (ty0 + k);
                                    const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(razorTerrain->pixels) + py * razorTerrain->pitch);
                                    Uint8 r, g, b, a;
                                    SDL_GetRGBA(row[px], razorTerrain->format, &r, &g, &b, &a);
                                    require(!(a > 0 && r < 130),
                                            "Razor Mega Drive dune tile " + std::to_string(idx) + " has dark cutoff on sand-facing " + side + " edge");
                                }
                            };
                            if((cm & (1 | 2)) == 0) checkSandEdge(true, 0, "north");
                            if((cm & (2 | 4)) == 0) checkSandEdge(false, 31, "east");
                            if((cm & (4 | 8)) == 0) checkSandEdge(true, 31, "south");
                            if((cm & (8 | 1)) == 0) checkSandEdge(false, 0, "west");
                        }
                        const int rmx0 = (51 % 11) * 32, rmy0 = (51 / 11) * 32;
                        for(int y = 0; y < 32; ++y) {
                            const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(razorTerrain->pixels) + (rmy0 + y) * razorTerrain->pitch);
                            const Uint32* halfRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(razorTerrain->pixels) + (rmy0 + (y % 16)) * razorTerrain->pitch);
                            for(int x = 0; x < 32; ++x) {
                                require(row[rmx0 + x] == halfRow[rmx0 + x],
                                        "Razor Mega Drive mountain interior tile (51) does not repeat seamlessly");
                                Uint8 r, g, b, a;
                                SDL_GetRGBA(row[rmx0 + x], razorTerrain->format, &r, &g, &b, &a);
                                require(!(a > 0 && r <= 10 && g <= 10 && b <= 10),
                                        "Razor Mega Drive mountain interior tile (51) has black cliff-bar pixels");
                            }
                        }
                        settings.video.graphicsStyle = style;
                    }
                    require(game->canSkipMission(), "Razor mission 1 should allow skip");
                    // "Hold the region for 5 minutes": 63 of the hack's 5-second ticks win the mission.
                    game->gameCycleCount = game->getMissionObjectives().deadlineCycle - 32;
                    run(*game, 64);
                    require(game->getMissionObjectives().deadlineCycle == MILLI2CYCLES(315 * 1000) && game->won,
                            "Holding out for the hack's time limit did not win Atreides 1");
                    require(game->whatNext() == GAME_DEBRIEFING_WIN && game->whatNext() == GAME_NEXTMISSION
                            && game->getNextGameInitSettings().getFilename() == "RAZOR_A02.INI",
                            "Razor Atreides 1 did not lead to RAZOR_A02.INI");
                }
                if(set == 0 && chosen == HOUSE_FREMEN && mission == 1) {
                    run(*game, 32);
                    require(!game->hasFinished(), "Fremen 1 ended without its 800 credits");
                    game->getHouse(chosen)->returnCredits(800, 800);     // no storage yet for earned credits
                    run(*game, 32);
                    require(game->won, "The hack's 800 credit quota did not win Fremen 1");
                }
                if(set == 0 && chosen == HOUSE_FREMEN && mission == 3) {
                    // The Atreides ally starts with an MCV and no buildings, and builds its own base.
                    run(*game, 4500);
                    require(game->getHouse(HOUSE_ATREIDES)->getNumStructures() >= 3, "The Atreides ally built no base");
                }
                if(chosen == HOUSE_SARDAUKAR && mission == RazorMissionsCampaign::kMissionCount) {
                    game->setGameWon();
                    const std::string payload = game->buildMatchAnalyticsPayload(true);
                    require(contains(payload, "\"kind\":\"razor\"") && contains(payload, "\"total_missions\":9"),
                            "Razor mission 9 win analytics mismatch: " + payload);
                    require(game->whatNext() == GAME_DEBRIEFING_WIN && game->whatNext() == GAME_RETURN_TO_MENU,
                            "Razor mission 9 win did not finish campaign");
                }
                finish(game);
                if(set == 0 && chosen == HOUSE_ATREIDES && mission == 1) {
                    // Guard rail: overriding max units in Game Rules applies to both
                    // the human player and the AI opponent (matching Dune Legacy).
                    const int savedOverride = razorOptions.maximumNumberOfUnitsOverride;
                    for(const int limit : {0, 77}) {
                        razorOptions.maximumNumberOfUnitsOverride = limit;
                        auto overridden = start(HOUSE_ATREIDES, 1, false, 0);
                        const House* p = overridden->getHouse(HOUSE_ATREIDES);
                        const House* e = overridden->getHouse(HOUSE_ORDOS);
                        require(p && e && p->getMaxUnits() == limit && e->getMaxUnits() == limit
                                && p->getMaxHarvesters() == 0 && e->getMaxHarvesters() == 0,
                                "Razor unit-limit override (" + std::to_string(limit) + ") did not apply to both player and opponent");
                        finish(overridden);
                    }
                    razorOptions.maximumNumberOfUnitsOverride = savedOverride;
                }
            }
            }
        }
        // Return to Razor before the Razor skirmish / AI / combat probes, and check Tournament Edition + links.
        require(RandomSkirmish::activateMod("TournamentEdition"), "Could not activate TournamentEdition mod");
        require(resolveItemName(Unit_RocketTrike) == "Sand Snake"
                && resolveItemName(Unit_EliteOrnithopter) == "Orka"
                && firstDuelMap({"2P - 62x62 - TE - Bagel Of War.ini"}) == 0,
                "Tournament Edition names or duel-map selection failed");
        {
            // Guard rail: Tournament Edition has no Unit_TameSandworm; a Fremen Palace on a multi-house
            // map (such as 5P All against Atreides) must summon a Palace Sandworm instead of crashing.
            auto game = RazorCombatProbe::field(nullptr, true);
            for(int y = 20; y < 30; ++y)
                for(int x = 20; x < 30; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Sand);
            House* fremen = game->getHouse(HOUSE_FREMEN);
            auto* palace = dynamic_cast<Palace*>(fremen->placeStructure(NONE_ID, Structure_Palace, 50, 50, true, true));
            require(palace != nullptr && palace->usesPalaceWorm(),
                    "Tournament Edition Fremen Palace was not created or did not use Palace worm");
            for(int cycle = 0; cycle <= palace->getMaxSpecialWeaponTimer() && !palace->isSpecialWeaponReady(); ++cycle)
                game->updateGameState();
            require(palace->isSpecialWeaponReady(), "Tournament Edition Fremen Palace never became ready");
            palace->doSpecialWeapon();
            require(Palace::countPalaceWorms(fremen) == 1 && Palace::findPalaceWorm(fremen) != nullptr
                    && Palace::palaceWormsAllOut(fremen) && !palace->isSpecialWeaponReady(),
                    "Tournament Edition Fremen Palace did not summon a live Palace sandworm");
            for(int cycle = 0; cycle < 50; ++cycle) game->updateGameState();
            OMemoryStream saved;
            game->saveGame(saved);
            finish(game);
            game = std::make_unique<Game>();
            currentGame = game.get();
            IMemoryStream input(saved.getData(), saved.getDataLength());
            game->loadSaveGame(input);
            game->initializeGameLoop();
            House* loadedFremen = game->getHouse(HOUSE_FREMEN);
            require(loadedFremen != nullptr && Palace::countPalaceWorms(loadedFremen) == 1
                    && Palace::findPalaceWorm(loadedFremen) != nullptr,
                    "Tournament Edition Fremen Palace worm did not survive save/load");
            finish(game);
        }
        for(const char* param : {"--Open=razor", "--Open=fullversion", "--Open=tournament", "--Open=sega", "--Open=original", "--Language=ru"}) {
            require(StartLink::readParameter(param), std::string("StartLink rejected ") + param);
        }
        require(StartLink::firstLanguage() == "ru", "StartLink did not validate ru language");
        require(RandomSkirmish::activateMod("Razor"), "Could not restore Razor mod");
        razorOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        // Guard rail: early-tech Razor missions build infantry producers and train infantry,
        // and an MCV on a tiny rock islet relocates to a plateau with room for a base.
        {
            auto game = start(HOUSE_HARKONNEN, 1, true);
            run(*game, 12000);
            const House* player = game->getHouse(HOUSE_HARKONNEN);
            const int infProducers = player->getNumItems(Structure_WOR) + player->getNumItems(Structure_Barracks);
            const int infBuilt = player->getNumBuiltItems(Unit_Trooper) + player->getNumBuiltItems(Unit_Soldier);
            require(infProducers > 0 && infBuilt >= 6,
                    "Razor Harkonnen 1 helper did not build infantry infrastructure/troops");
            finish(game);
        }
        {
            auto game = start(HOUSE_HARKONNEN, 4, true);
            // The other shore plots by its first yard lie under enemy fire: the second refinery waits for the base to grow.
            run(*game, 10000);
            const House* player = game->getHouse(HOUSE_HARKONNEN);
            require(player->getNumItems(Structure_ConstructionYard) >= 1 && player->getNumItems(Structure_Refinery) >= 2,
                    "Razor Harkonnen 4 helper stranded on the tiny islet instead of building two refineries");
            finish(game);
        }
        // Guard rail: four Brutal houses with 2,000 credits on a 128x128 Razor skirmish each build a base
        // (Refinery #2 before a Silo, a Heavy Factory by 45,000 cycles, then a growing base and army), and
        // the first one counters enemy ornithopters with a Hi-Tech Factory and Rocket Turrets.
        {
            SkirmishGenerator::Params params;
            params.multiplayer = true;
            params.starts = 4;
            params.mod = "Razor";
            params.mode = RandomSkirmish::modeForMod(params.mod);
            params.mapSize = 128;
            params.startSide = SkirmishGenerator::Side{"", SkirmishGenerator::BaseSize::None, 0, 0};
            params.seed = 7301;
            params.techLevel = 9;
            params.credits = 2000;
            params.symmetric = true;
            const auto gen = SkirmishGenerator::generate(params, RandomSkirmish::loadCatalogue(params.mode));
            // Guard rail: no Random Skirmish map (normal or high-mountain/low-rock) may ever place
            // Terrain_Mountain orthogonally adjacent to sand, dunes, or spice.
            auto checkMountainCollar = [&](const SkirmishGenerator::Result& r, const char* label) {
                for(int y = 0; y < r.map.getSizeY(); ++y) {
                    for(int x = 0; x < r.map.getSizeX(); ++x) {
                        if(r.map(x, y) != Terrain_Mountain) continue;
                        for(const Coord d : {Coord(1, 0), Coord(-1, 0), Coord(0, 1), Coord(0, -1)}) {
                            const int nx = x + d.x, ny = y + d.y;
                            if(!r.map.isInsideMap(nx, ny)) continue;
                            const TERRAINTYPE nt = r.map(nx, ny);
                            require(nt == Terrain_Rock || nt == Terrain_Mountain,
                                    std::string(label) + ": Terrain_Mountain directly touches non-rock at ("
                                    + std::to_string(x) + "," + std::to_string(y) + ")");
                        }
                    }
                }
            };
            checkMountainCollar(gen, "128x128 Razor skirmish");
            {
                SkirmishGenerator::Params stress = params;
                stress.mapSize = 64;
                stress.sandPercent = 70;
                stress.rockPercent = 10;
                stress.mountainPercent = 20;
                stress.seed = 9042;
                checkMountainCollar(SkirmishGenerator::generate(stress, RandomSkirmish::loadCatalogue(stress.mode)),
                                    "64x64 high-mountain skirmish");
            }
            GameInitSettings init(gen.name, gen.ini, true, razorOptions);
            init.randomSeed = 7301;
            const std::vector<HOUSETYPE> houses{HOUSE_ORDOS, HOUSE_SARDAUKAR, HOUSE_HARKONNEN, HOUSE_ATREIDES};
            for(size_t i = 0; i < houses.size(); ++i) {
                GameInitSettings::HouseInfo info(houses[i], int(i) + 1);
                if(i == 0) info.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
                info.addPlayerInfo({"Brutal " + std::to_string(i + 1), "qBotBrutal"});
                init.addHouseInfo(info);
            }
            auto game = std::make_unique<Game>();
            currentGame = game.get();
            game->bReplay = true;
            game->initGame(init);
            game->bReplay = false;
            game->initializeGameLoop();
            std::vector<MCV*> mcvs;
            for(UnitBase* u : unitList)
                if(u && u->getItemID() == Unit_MCV) mcvs.push_back(static_cast<MCV*>(u));
            for(MCV* m : mcvs) m->doDeploy();
            std::set<HOUSETYPE> expanded;       // seen on the way: a rival may have shot a Refinery away by the end
            std::set<HOUSETYPE> secondRefinery; // likewise
            for(int step = 0; step < 65000 && !game->hasFinished(); ++step) {
                game->updateGameState();
                if((step + 1) % 250 == 0) {
                    for(HOUSETYPE h : houses) {
                        const House* house = game->getHouse(h);
                        if(house->getNumItems(Structure_Refinery) >= 3 && house->getNumStructures() >= 8
                           && house->getNumBuiltUnits() >= 10) expanded.insert(h);
                        const std::string counts = " (house " + std::to_string(h) + ": " + std::to_string(house->getNumItems(Structure_LightFactory))
                            + " Light, " + std::to_string(house->getNumItems(Structure_HeavyFactory)) + " Heavy Factory, "
                            + std::to_string(house->getNumItems(Structure_Refinery)) + " Refineries, " + std::to_string(house->getNumItems(Unit_Harvester))
                            + " Harvesters, " + std::to_string(house->getNumStructures()) + " buildings, " + std::to_string(house->getNumBuiltUnits()) + " units built)";
                        if(house->getNumItems(Structure_Refinery) >= 2) secondRefinery.insert(h);
                        require(house->getNumItems(Structure_Silo) == 0 || secondRefinery.count(h) > 0,
                                "Razor custom skirmish AI built a Spice Silo before Refinery #2");
                        if(step + 1 == 45000)
                            require(house->getNumItems(Structure_LightFactory) > 0 && house->getNumItems(Structure_HeavyFactory) > 0
                                    && house->getNumItems(Structure_Refinery) >= 2 && house->getNumItems(Unit_Harvester) >= 4,
                                    "Razor custom skirmish Brutal AI stalled instead of building a Heavy Factory economy" + counts);
                        if(step + 1 == 65000)
                            require(expanded.count(h) > 0,
                                    "Razor custom skirmish Brutal AI did not grow a base and army" + counts);
                    }
                }
            }
            // Spawn an enemy ornithopter and fund Ordos to verify anti-air unlock + Rocket Turret.
            House* ordos = game->getHouse(HOUSE_ORDOS);
            House* sardaukar = game->getHouse(HOUSE_SARDAUKAR);
            ordos->returnCredits(6000, 6000);
            sardaukar->placeUnit(Unit_Ornithopter, 48, 48, true);
            // Seen on the way: a rival may have flattened the base by the end.
            bool defended = false;
            for(int step = 0; step < 100 && !defended; ++step) {
                run(*game, 250);
                defended = ordos->getNumItems(Structure_HighTechFactory) > 0 && ordos->getNumItems(Structure_RocketTurret) > 0;
            }
            require(defended,
                    "Razor Brutal AI did not unlock Hi-Tech Factory and build Rocket Turrets against ornithopters");
            finish(game);
        }
        // Guard rail: a QuantBot that only builds keeps its hands off the player's army. With no free spot around the
        // base it had no rally point, and when it got one again it sent everybody into retreat.
        {
            std::string map = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=8\n[MAP]\nSizeX=64\nSizeY=64\n";
            for(int y = 0; y < 64; ++y) { char row[16]; std::snprintf(row, sizeof(row), "%03d=", y); map += row + std::string(64, '%') + "\n"; }
            map += "[Atreides]\nCredits=0\n[Harkonnen]\nCredits=0\n[STRUCTURES]\n";
            map += "ID000=Atreides,Const Yard,256,1300\nID001=Harkonnen,Windtrap,256,3900\n";  // (20, 20) and (60, 60)
            GameInitSettings init("builder-partner.ini", map, true, razorOptions);
            init.randomSeed = 42;
            GameInitSettings::HouseInfo own(HOUSE_ATREIDES, 1);
            own.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
            own.addPlayerInfo({"Builder", "qBotSupportHard"});
            init.addHouseInfo(own);
            GameInitSettings::HouseInfo rival(HOUSE_HARKONNEN, 2);
            rival.addPlayerInfo({"Rival", "qBotSupportEasy"});
            init.addHouseInfo(rival);
            auto game = std::make_unique<Game>();
            currentGame = game.get();
            game->bReplay = true;
            game->initGame(init);
            game->bReplay = false;
            House* player = game->getHouse(HOUSE_ATREIDES);
            for(int x = 34; x < 38; ++x) player->placeUnit(Unit_Tank, x, 34, true);
            std::vector<StructureBase*> walls;
            for(int y = 8; y < 34; ++y) for(int x = 8; x < 34; ++x)
                if(!currentGameMap->getTile(x, y)->hasAStructure())
                    if(auto* wall = player->placeStructure(NONE_ID, Structure_Wall, x, y, true, true)) walls.push_back(wall);
            game->initializeGameLoop();
            run(*game, MILLI2CYCLES(35000));
            for(StructureBase* wall : walls) wall->destroy();
            run(*game, MILLI2CYCLES(65000));
            for(const UnitBase* unit : unitList)
                require(unit->getAttackMode() != RETREAT, "A QuantBot Builder sent the player's tanks into retreat");
            finish(game);
        }
        // Guard rail: Razor mod exposes ONLY QuantBot and Razor AI (no other AIs), while other mods
        // hide Razor AI and keep their existing AIs intact.
        {
            const auto razorFamilies = PlayerFactory::getAIFamiliesForMod("Razor", true);
            const auto razorNetFamilies = PlayerFactory::getAIFamiliesForMod("Razor", false);
            require(razorFamilies == std::vector<std::string>{"QuantBot", "Razor AI"}
                    && razorNetFamilies == std::vector<std::string>{"QuantBot", "Razor AI"},
                    "Razor mod AI families must be strictly QuantBot and Razor AI");

            const auto vanillaFamilies = PlayerFactory::getAIFamiliesForMod("vanilla", true);
            require(std::find(vanillaFamilies.begin(), vanillaFamilies.end(), "Razor AI") == vanillaFamilies.end()
                    && std::find(vanillaFamilies.begin(), vanillaFamilies.end(), "QuantBot") != vanillaFamilies.end()
                    && std::find(vanillaFamilies.begin(), vanillaFamilies.end(), "SmartBot") != vanillaFamilies.end()
                    && std::find(vanillaFamilies.begin(), vanillaFamilies.end(), "AI Player") != vanillaFamilies.end()
                    && std::find(vanillaFamilies.begin(), vanillaFamilies.end(), "Campaign AI") != vanillaFamilies.end(),
                    "Non-Razor mod AI families must exclude Razor AI and retain existing AIs");

            const auto razorDiffs = PlayerFactory::getDifficulties("Razor AI");
            require(razorDiffs == std::vector<std::string>{"Easy", "Normal", "Hard", "Brutal"},
                    "Razor AI difficulties must match the ROM (Easy, Normal, Hard, Brutal)");

            require(ModManager::instance().setActiveMod("Razor"), "Could not activate Razor mod for menu check");
            {
                HouseChoiceMenu razorMenu(false, false, false, HouseChoiceMenu::CampaignMode::RazorMissions);
                require(razorMenu.enemySelector.aiBox.getNumEntries() == 2
                        && razorMenu.enemySelector.aiBox.getEntry(0) == "QuantBot"
                        && razorMenu.enemySelector.aiBox.getEntry(1) == "Razor AI"
                        && razorMenu.enemySelector.getPlayerClass() == "razorNormal"
                        && HouseChoiceMenu::getEnemyClass() == "razorNormal",
                        "Razor campaign enemy AI box must default to Razor AI Normal and offer only QuantBot and Razor AI");
                require(razorMenu.partnerSelector.aiBox.getNumEntries() == 2
                        && razorMenu.partnerSelector.aiBox.getEntry(0) == "None"
                        && razorMenu.partnerSelector.aiBox.getEntry(1) == "QuantBot",
                        "Razor campaign partner AI box must offer only None and QuantBot");
                // The 1993 game keeps Dune II's computer player.
                const int previous = HouseChoiceMenu::getRazorSet();
                razorMenu.selectSegaSet(6);
                require(razorMenu.enemySelector.aiBox.getNumEntries() == 2
                        && razorMenu.enemySelector.aiBox.getEntry(1) == "Campaign AI"
                        && HouseChoiceMenu::getEnemyClass() == "CampaignAIPlayer",
                        "Sega Original must default to Campaign AI");
                razorMenu.selectSegaSet(previous);
                require(HouseChoiceMenu::getEnemyClass() == "razorNormal", "The hacks must default to Razor AI again after Sega Original");
            }
            {
                RandomSkirmishMenu skirmishMenu;
                int razorIdx = -1, vanillaIdx = -1;
                for(size_t i = 0; i < skirmishMenu.availableMods.size(); ++i) {
                    if(skirmishMenu.availableMods[i].name == "Razor") razorIdx = static_cast<int>(i);
                    if(skirmishMenu.availableMods[i].name == "vanilla") vanillaIdx = static_cast<int>(i);
                }
                require(razorIdx >= 0 && vanillaIdx >= 0, "RandomSkirmishMenu missing Razor or vanilla mod");
                skirmishMenu.modBox.setSelectedItem(razorIdx);
                skirmishMenu.onModChanged();
                require(skirmishMenu.enemyAI.aiBox.getNumEntries() == 2
                        && skirmishMenu.enemyAI.aiBox.getEntry(0) == "QuantBot"
                        && skirmishMenu.enemyAI.aiBox.getEntry(1) == "Razor AI"
                        && skirmishMenu.allyAI.aiBox.getNumEntries() == 2
                        && skirmishMenu.spectateAI.aiBox.getNumEntries() == 2,
                        "RandomSkirmishMenu must offer only QuantBot and Razor AI when Razor mod is selected");
                skirmishMenu.modBox.setSelectedItem(vanillaIdx);
                skirmishMenu.onModChanged();
                bool hasRazorInVanilla = false;
                for(int i = 0; i < skirmishMenu.enemyAI.aiBox.getNumEntries(); ++i) {
                    if(skirmishMenu.enemyAI.aiBox.getEntry(i) == "Razor AI") hasRazorInVanilla = true;
                }
                require(!hasRazorInVanilla && skirmishMenu.enemyAI.aiBox.getNumEntries() >= 4,
                        "RandomSkirmishMenu must hide Razor AI and keep other AIs when vanilla is selected");
            }
            require(ModManager::instance().setActiveMod("Razor"), "Could not re-activate Razor mod");
        }
        // Guard rail: Razor AI difficulty ladder (Brutal > Easy on identical mirrored Razor map).
        {
            SkirmishGenerator::Params params;
            params.multiplayer = true;
            params.starts = 2;
            params.mod = "Razor";
            params.mode = RandomSkirmish::modeForMod(params.mod);
            params.mapSize = 64;
            params.startSide = SkirmishGenerator::Side{"", SkirmishGenerator::BaseSize::None, 0, 0};
            params.seed = 7302;
            params.techLevel = 9;
            params.credits = 2000;
            params.symmetric = true;
            const auto gen = SkirmishGenerator::generate(params, RandomSkirmish::loadCatalogue(params.mode));
            GameInitSettings init(gen.name, gen.ini, true, razorOptions);
            init.randomSeed = 7302;
            GameInitSettings::HouseInfo hBrutal(HOUSE_HARKONNEN, 1);
            hBrutal.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
            hBrutal.addPlayerInfo({"Razor Brutal", "razorBrutal"});
            init.addHouseInfo(hBrutal);
            GameInitSettings::HouseInfo hEasy(HOUSE_ATREIDES, 2);
            hEasy.addPlayerInfo({"Razor Easy", "razorEasy"});
            init.addHouseInfo(hEasy);
            auto game = std::make_unique<Game>();
            currentGame = game.get();
            game->bReplay = true;
            game->initGame(init);
            game->bReplay = false;
            game->initializeGameLoop();
            // The player sees and hears the whole battle, which must sound like the hack throughout.
            for(int y = 0; y < currentGameMap->getSizeY(); ++y)
                for(int x = 0; x < currentGameMap->getSizeX(); ++x)
                    currentGameMap->getTile(x, y)->setExplored(HOUSE_HARKONNEN, 0);
            // A channel keeps pointing at the last sound it played, even one since freed: start them all on this.
            static Uint8 quiet[64] = {};
            static Mix_Chunk nothingYet = {0, quiet, sizeof(quiet), 0};
            const int channels = Mix_AllocateChannels(-1);
            for(int channel = 0; channel < channels; ++channel) Mix_PlayChannel(channel, &nothingYet, 0);
            Mix_HaltChannel(-1);
            const bool soundWasOn = soundPlayer->soundOn;
            soundPlayer->setSound(true);
            run(*game, 35000);
            soundPlayer->setSound(soundWasOn);
            // What each channel played last: explosions, and the shots of guns and rockets.
            const auto checkChannels = [](int first, int last, const char* kind) {
                int heard = 0;
                for(int channel = first; channel <= last; ++channel) {
                    const Mix_Chunk* chunk = Mix_GetChunk(channel);
                    if(chunk == nullptr || chunk == &nothingYet) continue;
                    const auto& files = pSFXManager->modSounds.files;
                    std::string name = "a voice";
                    for(size_t id = 0; id < pSFXManager->soundChunk.size(); ++id)
                        if(pSFXManager->soundChunk[id].get() == chunk) name = "sound " + std::to_string(id);
                    require(std::any_of(files.begin(), files.end(), [&](const auto& file) { return file.second.get() == chunk; }),
                            "A Razor battle had " + std::string(kind) + " that is not the hack's: " + name
                            + " on channel " + std::to_string(channel));
                    ++heard;
                }
                require(heard > 0, "A Razor battle was without " + std::string(kind));
            };
            checkChannels(0, 1, "speech");
            checkChannels(6, 10, "an explosion");
            checkChannels(11, 16, "a shot");
            const House* brutal = game->getHouse(HOUSE_HARKONNEN);
            const House* easy = game->getHouse(HOUSE_ATREIDES);
            require(brutal->getHarvestedSpice() > easy->getHarvestedSpice()
                    && brutal->getNumBuiltUnits() > easy->getNumBuiltUnits(),
                    "Razor AI Brutal did not out-produce Razor AI Easy on a mirrored map (Brutal spice="
                    + std::to_string(brutal->getHarvestedSpice().floor()) + " units=" + std::to_string(brutal->getNumBuiltUnits())
                    + ", Easy spice=" + std::to_string(easy->getHarvestedSpice().floor()) + " units=" + std::to_string(easy->getNumBuiltUnits()) + ")");
            finish(game);
        }
        // Guard rail: four Razor AI Brutal houses with 2,000 credits on a 128x128 Razor skirmish
        // each deploy their MCV, build a Heavy Factory economy (never Silo before Refinery #2),
        // grow a base and army, and survive a save/load roundtrip cleanly.
        {
            SkirmishGenerator::Params params;
            params.multiplayer = true;
            params.starts = 4;
            params.mod = "Razor";
            params.mode = RandomSkirmish::modeForMod(params.mod);
            params.mapSize = 128;
            params.startSide = SkirmishGenerator::Side{"", SkirmishGenerator::BaseSize::None, 0, 0};
            params.seed = 7301;
            params.techLevel = 9;
            params.credits = 2000;
            params.symmetric = true;
            const auto gen = SkirmishGenerator::generate(params, RandomSkirmish::loadCatalogue(params.mode));
            GameInitSettings init(gen.name, gen.ini, true, razorOptions);
            init.randomSeed = 7301;
            const std::vector<HOUSETYPE> houses{HOUSE_ORDOS, HOUSE_SARDAUKAR, HOUSE_HARKONNEN, HOUSE_ATREIDES};
            for(size_t i = 0; i < houses.size(); ++i) {
                GameInitSettings::HouseInfo info(houses[i], int(i) + 1);
                if(i == 0) info.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
                info.addPlayerInfo({"Razor Brutal " + std::to_string(i + 1), "razorBrutal"});
                init.addHouseInfo(info);
            }
            auto game = std::make_unique<Game>();
            currentGame = game.get();
            game->bReplay = true;
            game->initGame(init);
            game->bReplay = false;
            game->initializeGameLoop();
            std::set<HOUSETYPE> grown;      // seen on the way: a rival may have flattened the base by the end
            std::set<HOUSETYPE> secondRefinery;
            for(int step = 0; step < 50000 && !game->hasFinished(); ++step) {
                game->updateGameState();
                if((step + 1) % 250 == 0) {
                    for(HOUSETYPE h : houses) {
                        const House* house = game->getHouse(h);
                        if(house->getNumItems(Structure_Refinery) >= 2) secondRefinery.insert(h);
                        require(house->getNumItems(Structure_Silo) == 0 || secondRefinery.count(h) > 0,
                                "Razor AI built a Spice Silo before Refinery #2");
                        if(house->getNumItems(Structure_ConstructionYard) > 0
                           && house->getNumItems(Structure_LightFactory) > 0
                           && house->getNumItems(Structure_HeavyFactory) > 0
                           && house->getNumItems(Structure_Refinery) >= 2
                           && house->getNumBuiltUnits() >= 6) grown.insert(h);
                        if(step + 1 == 40000) {
                            const std::string counts = " (house " + std::to_string(h)
                                + ": CY=" + std::to_string(house->getNumItems(Structure_ConstructionYard))
                                + " LF=" + std::to_string(house->getNumItems(Structure_LightFactory))
                                + " HF=" + std::to_string(house->getNumItems(Structure_HeavyFactory))
                                + " Ref=" + std::to_string(house->getNumItems(Structure_Refinery))
                                + " Harv=" + std::to_string(house->getNumItems(Unit_Harvester))
                                + " Structs=" + std::to_string(house->getNumStructures())
                                + " BuiltUnits=" + std::to_string(house->getNumBuiltUnits()) + ")";
                            require(grown.count(h) > 0,
                                    "Razor AI Brutal house stalled instead of building a Heavy Factory economy" + counts);
                        }
                    }
                }
            }
            // Verify RazorAIPlayer save/load roundtrip preserves class, difficulty and state.
            OMemoryStream saved;
            game->saveGame(saved);
            finish(game);

            auto reloaded = std::make_unique<Game>();
            currentGame = reloaded.get();
            IMemoryStream input(saved.getData(), saved.getDataLength());
            reloaded->loadSaveGame(input);
            reloaded->initializeGameLoop();
            run(*reloaded, 1000);
            bool foundRazorAI = false;
            for(const auto& p : reloaded->getHouse(HOUSE_SARDAUKAR)->getPlayerList()) {
                if(const auto* r = dynamic_cast<const RazorAIPlayer*>(p.get())) {
                    foundRazorAI = (r->getDifficulty() == RazorAIPlayer::Difficulty::Brutal);
                }
            }
            require(foundRazorAI, "RazorAIPlayer did not survive save/load roundtrip with Brutal difficulty");
            finish(reloaded);
        }
        RazorCombatProbe::check();
        RazorRound3AIProbe::check();
        RazorRound3CombatProbe::check();
        RazorAirProbe::check();
        RazorStatsProbe::check();
        RazorRound3UIProbe::check();
        RazorRound4Probe::check();

        // A Sega campaign starts on the Mega Drive graphics, whatever the player uses elsewhere.
        {
            require(RandomSkirmish::activateMod(RazorMissionsCampaign::kSets[0].mod), "Could not activate the Razor mod");
            razorOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
            const HOUSETYPE house = RazorMissionsCampaign::kSets[0].houses[0];
            const std::string save = out + "/sega-style.dls";
            {
                auto game = start(house, 1);
                require(game->saveGame(save), "Could not save the Sega campaign");
                finish(game);
            }
            const auto savedStyle = [] { return INIFile(getConfigFilepath()).getIntValue("Video", "Graphics Style", -1); };
            const int savedBefore = savedStyle();
            const int styleBefore = settings.video.graphicsStyle;
            settings.video.graphicsStyle = GRAPHICS_STYLE_HIGHRES;

            // Plays through startSinglePlayerGame: clicks the Mentat away and leaves each match as it starts.
            CampaignRun run;
            {
                BriefingMenu briefing(house, 1, BRIEFING, RazorMissionsCampaign::filename(house, 1, 0));
                const Point size = briefing.proccedButton.getSize();
                run.proceed = briefing.getPosition() + Point(350 + size.x / 2, 340 + size.y / 2);
            }
            run.started = [&](Game& game) {
                if(run.styles.size() > 1) return;
                game.applyGraphicsStyle(GRAPHICS_STYLE_SEGA_HIGHRES, false);
                game.setNextGameInitSettings(campaignInit(house, 2));
            };
            run.play(campaignInit(house, 1));
            require(run.styles == std::vector<int>{GRAPHICS_STYLE_MEGADRIVE, GRAPHICS_STYLE_SEGA_HIGHRES},
                    "A Sega campaign did not start on Mega Drive graphics, or its next mission lost the player's pick");
            require(settings.video.graphicsStyle == GRAPHICS_STYLE_HIGHRES && savedStyle() == savedBefore,
                    "A Sega campaign changed the graphics style of other games");

            run.started = nullptr;
            run.play(GameInitSettings(save));
            require(run.styles == std::vector<int>{GRAPHICS_STYLE_MEGADRIVE}
                    && settings.video.graphicsStyle == GRAPHICS_STYLE_HIGHRES,
                    "A loaded Sega campaign did not open on Mega Drive graphics, or kept them afterwards");
            settings.video.graphicsStyle = styleBefore;
        }
        RazorCombatProbe::tankArt(out);
        require(ModManager::instance().setActiveMod(DuneCityCampaign::kMod) && usualSounds(),
                "The hack's sounds or music stayed after leaving the Razor mod");
    }

    SDL_Log("SCENARIO_PASS: dunecity_campaign");
    return MENU_QUIT_DEFAULT;
}
