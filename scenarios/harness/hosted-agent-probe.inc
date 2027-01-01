// A configured agent profile plays inside the game: the AI player lists offer it in local games
// only, starting the game starts its bridge (dunecity-agent.py play) and turns on Plan Building
// Sites, the bridge's orders place a real building while the game runs at its own pace, setting the
// AI role to None stops it from building, as Fighter it only attacks when it's strong enough, and the
// bridge reports the game once it ends. scenario.py writes the profile, a scripted decision command.
#include <FileClasses/LoadSavePNG.h>
#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Menu/AIModelsMenu.h>
#include <Menu/RandomSkirmishMenu.h>
#include <misc/draw_util.h>
#include <misc/fnkdat.h>
#include <mod/ModManager.h>
#include <players/AgentSeat.h>
#include <players/PlayerFactory.h>
#include <players/QuantBot.h>
#include <structures/BuilderBase.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace HostedAgentProbe {

void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("HOSTED_AGENT_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

bool offered(bool includeLocalOnly) {
    const auto families = PlayerFactory::getAIFamilies(includeLocalOnly);
    return std::find(families.begin(), families.end(), "Scenario Agent") != families.end();
}

/// Whether a bridge has written its game's score.json under <user dir>/agent-games.
bool reported() {
    char tmp[FILENAME_MAX];
    fnkdat("agent-games", tmp, FILENAME_MAX, FNKDAT_USER);
    std::error_code error;
    for(const auto& entry : std::filesystem::directory_iterator(tmp, error))
        if(std::filesystem::exists(entry.path() / "score.json", error)) return true;
    return false;
}

double millisecondsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

} // namespace HostedAgentProbe

int runHostedAgentProbe() {
    using namespace HostedAgentProbe;
    // Connect Your AI must let a player renew even when Claude reports an existing account.
    {
        AIModelsMenu menu;
        const auto wait = [&] {
            const auto start = std::chrono::steady_clock::now();
            while(menu.call) {
                require(millisecondsSince(start) < 15000, "Connect Your AI timed out");
                menu.update();
                SDL_Delay(5);
            }
        };
        wait();
        for(std::size_t i = 0; i < menu.providers.size(); ++i)
            if(menu.providers[i].id == "claude") menu.providerDropDown.setSelectedItem(static_cast<int>(i), true);
        menu.update();
        auto& login = menu.accountButtons.front();
        require(menu.hintText.getText().find("old@example.org") != std::string::npos
                && login.getParent() && login.isEnabled() && login.getText() == "Sign in again",
                "A signed-in Claude account has no way to sign in again");
        menu.modelTextBox.setText("sonnet");
        menu.nameTextBox.setText("My Sonnet", true);
        if(const char* shotDir = std::getenv("SCENARIO_OUT"); shotDir && *shotDir) {
            menu.draw();
            if(auto img = renderReadSurface(renderer))
                SavePNG(img.get(), (std::string(shotDir) + "/connect-ai.png").c_str());
        }
        login.handleMouseLeft(5, 5, true);
        login.handleMouseLeft(5, 5, false);
        wait();
        require(menu.hintText.getText().find("new@example.org") != std::string::npos
                && menu.modelTextBox.getText() == "sonnet" && menu.nameTextBox.getText() == "My Sonnet",
                "Renewal lost the account, model or name");
        std::ofstream("expired").close();
        menu.onAdd();
        wait();
        require(!menu.selectedProvider()->ready && login.getText() == "Sign in"
                && menu.statusText.getText().find("not signed in") != std::string::npos,
                "Failed Test and add left a stale Claude account on screen");
    }
    const auto& profiles = AgentSeat::profiles();
    require(profiles.size() == 1 && profiles.front().id == "scenario" && profiles.front().label == "Scenario Agent",
            "Dune City Agents.ini did not yield the scenario profile");
    std::string agentClass = AgentSeat::playerClass("scenario");
    const auto* choice = PlayerFactory::getByPlayerClass(agentClass);
    require(choice && choice->isLocalOnly() && choice->getName() == "Scenario Agent",
            "The profile is not an AI player choice");
    require(offered(true) && !offered(false), "Local games must offer the profile and network games must not");
    // Follow Connect Your AI -> Watch it. Play the game below with the class chosen by the menu.
    {
        RandomSkirmishMenu skirmish;
        require(skirmish.seatAI(agentClass, true), "Cannot watch the model in Random Skirmish");
        auto& effort = skirmish.spectateAI.difficultyBox;
        require(effort.isEnabled() && effort.getSelectedEntry() == "Low" && effort.getNumEntries() == 4,
                "The difficulty box did not offer reasoning starting at the profile's Low");
        for(int i = 0; i < effort.getNumEntries(); ++i)
            if(effort.getEntry(i) == "High") effort.setSelectedItem(i, true);
        agentClass = skirmish.readParams().spectateClass;
        require(skirmish.seatAI(agentClass, true) && effort.getSelectedEntry() == "High",
                "Random Skirmish lost the selected reasoning level");
        if(const char* dir = std::getenv("SCENARIO_OUT")) {
            effort.onOpenListBoxButton();
            skirmish.draw();
            if(auto img = renderReadSurface(renderer))
                SavePNG(img.get(), (std::string(dir) + "/reasoning.png").c_str());
        }
    }
    const auto* removed = PlayerFactory::getByPlayerClass(AgentSeat::playerClass("removed"));
    require(removed && removed->getPlayerClass() == "qBotHard", "A removed profile does not load as QuantBot Hard");

    require(ModManager::instance().setActiveMod("dunecity"), "Missing dunecity mod");
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.concreteRequired = false; options.fogOfWar = false; options.planBuildingSites = false;
    settings.gameOptions.gameSpeed = GAMESPEED_MIN;  // eight times normal speed, the seat's real time
    std::string map = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=8\n[MAP]\nSizeX=32\nSizeY=32\n";
    for(int y = 0; y < 32; ++y) { char row[16]; std::snprintf(row, sizeof(row), "%03d=", y); map += row + std::string(32, '%') + "\n"; }
    const bool opening = std::getenv("SCENARIO_OPENING") != nullptr;
    if(!opening) map += "[STRUCTURES]\nID000=Atreides,Const Yard,256,132\n";
    map += "[Harkonnen]\nCredits=5000\n[Atreides]\nCredits=5000\n[UNITS]\nID001=Harkonnen,MCV,256,1023,64,Guard\n";
    if(opening) map += "ID002=Atreides,MCV,256,132,64,Guard\n";  // (4, 4)
    GameInitSettings init("hosted-agent.ini", map, true, options);
    init.randomSeed = 42;
    GameInitSettings::HouseInfo human(HOUSE_HARKONNEN, 1);
    human.addPlayerInfo({settings.general.playerName, "HumanPlayer"});
    init.addHouseInfo(human);
    GameInitSettings::HouseInfo agentHouse(HOUSE_ATREIDES, 2);
    agentHouse.addPlayerInfo({"Scenario Agent", agentClass});
    init.addHouseInfo(agentHouse);

    auto game = std::make_unique<Game>();
    currentGame = game.get();
    game->bReplay = true;  // Private fixture, never a public match-analytics sample.
    game->initGame(init);
    game->bReplay = false;
    game->initializeGameLoop();  // starts the seat's bridge
    require(game->getGameInitSettings().getGameOptions().planBuildingSites, "The seat did not turn on Plan Building Sites");
    House* agent = game->getHouse(HOUSE_ATREIDES);
    const Player* seat = agent->getPlayerList().front().get();
    require(AgentSeat::ownsBuild(seat), "The seat does not play the house's builds");

    // The game's own pace, a cycle every game-speed milliseconds with the seat served between frames:
    // the game never waits for the bridge. The scripted agent's first choice is a Windtrap.
    const auto started = std::chrono::steady_clock::now();
    Uint32 cycles = 0;
    const auto frame = [&] {
        for(const auto due = Uint32(millisecondsSince(started) / game->getGameSpeed()); cycles < due; ++cycles) {
            game->updateGameState();
            AgentSeat::afterCycle(*game);
        }
        AgentSeat::serviceFrame(*game);
        SDL_Delay(1);
    };
    const auto finish = [&] {
        game->finished = true;  // The seat tells its bridge the game is over; the bridge reports it.
        const auto ended = std::chrono::steady_clock::now();
        while(!reported()) {
            require(millisecondsSince(ended) < 30000, "The bridge wrote no score.json within 30 seconds of the game's end");
            AgentSeat::serviceFrame(*game);
            SDL_Delay(5);
        }
        game.reset(); currentGame = nullptr; pLocalHouse = nullptr; pLocalPlayer = nullptr;
    };
    if(opening) {
        // Only the deployment reply gives building instructions. Its plan must survive both unlocks.
        bool queuedTogether = false;
        while(agent->getNumItems(Structure_Refinery) == 0) {
            require(millisecondsSince(started) < 90000, "Deployment plan never reached the Refinery");
            frame();
            for(const auto* structure : structureList)
                if(const auto* yard = dynamic_cast<const BuilderBase*>(structure);
                   yard && yard->getOwner() == agent && yard->getItemID() == Structure_ConstructionYard)
                    queuedTogether |= std::count_if(yard->getProductionQueue().begin(), yard->getProductionQueue().end(),
                        [](const auto& order) { return order.itemID == Structure_WindTrap; }) >= 2;
        }
        // While the seat plays, QuantBot's own build orders are blocked: the Windtrap is the agent's.
        require(queuedTogether && AgentSeat::ownsBuild(seat) && agent->getNumItems(Structure_WindTrap) == 2,
                "The yard must queue both Windtraps together and build the conditional Refinery");
        finish();
        SDL_Log("SCENARIO_PASS: hosted_opening");
        return MENU_QUIT_DEFAULT;
    }
    while(agent->getNumItems(Structure_WindTrap) == 0) {
        require(millisecondsSince(started) < 90000, "The agent placed no Windtrap in 90 seconds (12 game minutes)");
        frame();
    }
    // While the seat plays, QuantBot's own build orders are blocked: the Windtrap is the agent's.
    require(AgentSeat::ownsBuild(seat), "The seat stopped before its Windtrap appeared; QuantBot built it");
    SDL_Log("HOSTED_AGENT_BUILDING: cycle=%u wall_ms=%.0f", game->getGameCycleCount(), millisecondsSince(started));

    // With the role on None it can finish what it started, but nothing new for a game minute.
    const auto begun = [&] {
        size_t count = agent->getNumStructures();
        for(const auto* structure : structureList)
            if(const auto* builder = dynamic_cast<const BuilderBase*>(structure); builder && builder->getOwner() == agent)
                count += builder->getProductionQueue().size();
        return count;
    };
    auto* bot = dynamic_cast<QuantBot*>(agent->getPlayerList().front().get());
    bot->setRole(AIRole::Off);
    const size_t before = begun();
    for(const Uint32 until = cycles + MILLI2CYCLES(60000); cycles < until;) frame();
    require(begun() == before, "The agent kept building with the AI role on None");
    require(AgentSeat::ownsBuild(seat), "The seat shut down when the AI role was set to None");

    // As Fighter it wants the enemy's only building with every reply. Three tanks have to stay home as long as eight
    // are standing there. With 24 more and eight Quads it has to win, and the Quads have to wait for the tanks.
    House* rival = game->getHouse(HOUSE_HARKONNEN);
    rival->placeStructure(NONE_ID, Structure_WindTrap, 26, 26, true, true);
    const auto place = [](House* house, int item, int count, int x, int y) {
        for(int i = 0; i < count; ++i) house->placeUnit(item, x + i % 6, y + i / 6, true);
    };
    place(rival, Unit_Tank, 8, 21, 23);
    place(agent, Unit_Tank, 3, 10, 4);
    bot->setRole(AIRole::Fighter);
    for(const Uint32 until = cycles + MILLI2CYCLES(40000); cycles < until;) {
        frame();
        for(const auto* unit : unitList)
            require(unit->getOwner() != agent || unit->getX() + unit->getY() < 28, "Three tanks went off to attack eight");
    }
    place(agent, Unit_Tank, 24, 2, 14);
    place(agent, Unit_Quad, 8, 16, 10);
    bool close = false;
    for(const Uint32 until = cycles + MILLI2CYCLES(400000); rival->getNumItems(Structure_WindTrap) > 0;) {
        require(cycles < until, "27 tanks and eight Quads didn't get the Windtrap from eight tanks in six game minutes");
        frame();
        const UnitBase* first = nullptr; int all = 0, near = 0;
        for(const auto* unit : unitList)
            if(unit->getOwner() == agent && blockDistance(unit->getLocation(), Coord(26, 26)) <= 13) first = unit;
        if(close || !first) continue;
        close = true;
        for(const auto* unit : unitList) if(unit->getOwner() == agent) {
            ++all; near += blockDistance(unit->getLocation(), first->getLocation()) <= 12;
        }
        require(near * 2 >= all, "The Quads attacked without waiting for the tanks");
    }

    finish();

    // Verify DuneBenchMenu loads multiple configured agents without "missing field: message",
    // lets the player switch between agents, disables Run for unconfigured/broken agents, and draws cleanly.
    {
        char cfgPath[FILENAME_MAX];
        fnkdat("Dune City Agents.ini", cfgPath, FILENAME_MAX, FNKDAT_USER);
        std::ofstream extra(cfgPath, std::ios::app);
        extra << "\n[Agent second]\nlabel = Second Agent\nprovider = command\ncommand = echo {}\n"
              << "\n[Agent broken]\nlabel = Missing Key AI\nprovider = openai\nmodel = gpt-4o\n";
        extra.close();

        DuneBenchMenu bench;
        const auto waitStart = std::chrono::steady_clock::now();
        while(bench.call) {
            require(millisecondsSince(waitStart) < 15000, "DuneBenchMenu status load timed out");
            bench.update();
            SDL_Delay(10);
        }
        const auto says = [&] { return bench.statusText.getText(); };
        const auto canRun = [&] { return bench.runButton.isEnabled() && bench.runButton.getText() == "Run"; };
        const auto choose = [&](const std::string& id) {
            for(std::size_t i = 0; i < bench.agents.size(); ++i)
                if(bench.agents[i].id == id) bench.agentList.setSelectedItem(static_cast<int>(i));
            require(bench.selectedAgent() && bench.selectedAgent()->id == id, "DuneBenchMenu failed to switch to the agent " + id);
        };
        require(bench.agents.size() == 3, "DuneBenchMenu did not list all 3 configured agents");
        require(bench.tests.size() > 1, "DuneBenchMenu offers no sets and single games to choose from: " + says());
        require(bench.selectedAgent() && bench.selectedAgent()->id == "scenario", "DuneBenchMenu did not select the first usable agent");
        require(says().find("missing field") == std::string::npos, "DuneBenchMenu reported a missing-field error on a fresh agent: " + says());
        require(canRun(), "DuneBenchMenu did not enable Run on a ready agent: " + says());
        choose("second");
        require(canRun(), "DuneBenchMenu did not enable Run after switching to second agent");
        choose("broken");
        require(!canRun(), "DuneBenchMenu left Run enabled for an agent missing its API key");
        require(says().find("Cannot benchmark") != std::string::npos,
                "DuneBenchMenu did not explain why the broken agent cannot run: " + says());
        choose("scenario");
        require(canRun(), "DuneBenchMenu failed to switch back to scenario agent");
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        bench.draw();
        if(const char* shotDir = std::getenv("SCENARIO_OUT"); shotDir && *shotDir) {
            if(auto img = renderReadSurface(renderer)) {
                SavePNG(img.get(), (std::string(shotDir) + "/dune-bench.png").c_str());
            }
        }
    }

    SDL_Log("SCENARIO_PASS: hosted_agent");
    return MENU_QUIT_DEFAULT;
}
