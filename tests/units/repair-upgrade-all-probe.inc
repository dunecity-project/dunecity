// The sidebar repair row (GameInterface::onRepairButton). Stefan, 2026-11-29: "we need a button for
// upgrade all, similar to repair all. so the repair button should have repair all and repair &
// upgrade all as options".
// The player's own path (CLAUDE.md, "Player features"): the real sidebar buttons clicked with SDL
// mouse events through Game::doInput in a Dune City game, game cycles run, and checked:
// layout       the main button and its option switch share the repair row inside the sidebar; the
//              stack below still ends on the screen; Repair all is the default option
// repair all   a click sends only CMD_HOUSE_AUTO_REPAIR(1) from the local player; the damaged Wind
//              Trap and builder are repaired back to full health; no builder starts an upgrade; a
//              second click switches automatic repair off again
// switch       the option switch shows Repair & upgrade, and switches back
// repair &     with credits for the two cheapest upgrades only: one click sends CMD_HOUSE_AUTO_REPAIR(1)
// upgrade all  and CMD_BUILDER_UPGRADE for exactly the two cheapest eligible own builders, cheapest
//              first; the status reads "Upgrading 2 of N (credits)"; the commands start those two
//              upgrades and repairs; the builder already upgrading, the one at its highest level, the
//              builders the technology gives no upgrade, the own zone and the enemy builder get no
//              command; the credits never go below zero
// authority    CMD_BUILDER_UPGRADE from the enemy player leaves an own builder alone
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Command.h>
#include <GameInterface.h>
#include <FileClasses/LoadSavePNG.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <structures/BuilderBase.h>
#include <structures/StructureBase.h>
#include <structures/ZoneStructure.h>
#include <misc/draw_util.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace RepairUpgradeAllProbe {

inline void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("REPAIR_UPGRADE_PROBE_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

constexpr int kMapSize = 64;
std::string gOut;
SettingsClass::GameOptionsClass gModOptions;

std::string fixtureMap() {
    std::string data = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=8\n[MAP]\nSizeX="
                       + std::to_string(kMapSize) + "\nSizeY=" + std::to_string(kMapSize) + "\n";
    for(int row = 0; row < kMapSize; ++row) {
        char key[16];
        std::snprintf(key, sizeof(key), "%03d=", row);
        data += key + std::string(kMapSize, '%') + "\n";
    }
    data += "[Player1]\nCredits=2000\nBrain=Team1\n[Player2]\nCredits=2000\nBrain=Team2\n"
            "[UNITS]\nID001=Player1,MCV,256,0,64,Guard\nID002=Player2,MCV,256,"
            + std::to_string(kMapSize * kMapSize - 1) + ",64,Guard\n";
    return data;
}

/// Atreides (the local human) against Harkonnen (another human), in a Dune City game.
struct Fixture {
    std::unique_ptr<Game> game;
    House* own = nullptr;
    House* enemy = nullptr;

    Fixture() {
        auto options = gModOptions;
        options.immortalHumanPlayer = false;
        settings.general.playerName = "Repair tester";
        GameInitSettings init("repair-upgrade-all.ini", fixtureMap(), "Repair and upgrade all", true, options);
        init.randomSeed = 29;
        GameInitSettings::HouseInfo a(HOUSE_ATREIDES, 1);
        a.addPlayerInfo({"Repair tester", "HumanPlayer"});
        init.addHouseInfo(a);
        GameInitSettings::HouseInfo h(HOUSE_HARKONNEN, 2);
        h.addPlayerInfo({"Enemy", "HumanPlayer"});
        init.addHouseInfo(h);
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true;   // Private fixture, never a public match-analytics sample.
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        own = game->getHouse(HOUSE_ATREIDES);
        enemy = game->getHouse(HOUSE_HARKONNEN);
        require(own && enemy, "fixture houses missing");
        require(game->isCitySimEnabled(), "the fixture is not a city game");
        require(pLocalHouse == own && pLocalPlayer != nullptr && !game->isObserving(),
                "the local player is not the playing Atreides human");
        game->getCitySimulation()->setCityEffectsEnabled(false);
    }

    ~Fixture() {
        game.reset();
        currentGame = nullptr;
    }

    StructureBase* building(House* house, int item, int x, int y) {
        auto* s = dynamic_cast<StructureBase*>(house->placeStructure(NONE_ID, item, x, y, true, true));
        require(s != nullptr, "cannot place structure " + std::to_string(item) + " at "
                + std::to_string(x) + "," + std::to_string(y));
        s->setVisible(VIS_ALL, true);
        return s;
    }

    void setCredits(House* house, int credits) {
        house->storedCredits = 0;
        house->cityCredits = 0;
        house->startingCredits = credits;
    }

    Uint8 playerOf(const House* house) const { return house->getPlayerList().front()->getPlayerID(); }

    /// Runs SECONDS of game time; the credits may never go below zero.
    void run(int seconds) {
        const Uint32 end = game->getGameCycleCount() + MILLI2CYCLES(seconds * 1000);
        while(game->getGameCycleCount() < end) {
            game->updateGameState();
            require(own->getCredits() >= 0, "the credits went below zero");
        }
    }

    template<class F> bool runUntil(int seconds, F done) {
        const Uint32 end = game->getGameCycleCount() + MILLI2CYCLES(seconds * 1000);
        while(game->getGameCycleCount() < end) {
            if(done()) return true;
            game->updateGameState();
            require(own->getCredits() >= 0, "the credits went below zero");
        }
        return done();
    }
};

void record(const std::string& name, const std::string& detail) {
    SDL_Log("REPAIR_UPGRADE_CASE: %s %s", name.c_str(), detail.c_str());
}

using Sent = std::tuple<Uint32, int, int, std::vector<Uint32>>;   // cycle, player, command, parameters

std::multiset<Sent> queued(Game& game) {
    std::multiset<Sent> commands;
    for(const auto& [cycle, slot] : game.cmdManager.timeslot)
        for(const auto& command : slot)
            commands.insert(Sent{cycle, static_cast<int>(command.getPlayerID()),
                                 static_cast<int>(command.getCommandID()), command.getParameter()});
    return commands;
}

/// The commands queued since BEFORE, in the order the game will run them.
std::vector<Sent> since(const std::multiset<Sent>& before, Game& game) {
    std::multiset<Sent> remaining = before;
    std::vector<Sent> added;
    for(const auto& [cycle, slot] : game.cmdManager.timeslot)
        for(const auto& command : slot) {
            const Sent sent{cycle, static_cast<int>(command.getPlayerID()),
                            static_cast<int>(command.getCommandID()), command.getParameter()};
            const auto old = remaining.find(sent);
            if(old != remaining.end()) remaining.erase(old);
            else added.push_back(sent);
        }
    return added;
}

void push(Uint32 type, Uint8 button, int x, int y) {
    SDL_Event event{};
    event.type = type;
    if(type == SDL_MOUSEMOTION) {
        event.motion.x = x;
        event.motion.y = y;
    } else {
        event.button.button = button;
        event.button.x = x;
        event.button.y = y;
        event.button.clicks = 1;
    }
    require(SDL_PushEvent(&event) == 1, "an SDL mouse event was rejected");
}

/// A real left click on a sidebar WIDGET through Game::doInput.
void clickWidget(Fixture& f, Widget& widget) {
    auto* data = f.game->pInterface->windowWidget.getWidgetDataFromWidget(&widget);
    require(data != nullptr, "the widget is not laid out in the interface");
    require(widget.isVisible() && widget.isEnabled(), "the widget is not shown and enabled");
    const int x = data->position.x + data->size.x / 2;
    const int y = data->position.y + data->size.y / 2;
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    push(SDL_MOUSEMOTION, 0, x, y);
    push(SDL_MOUSEBUTTONDOWN, SDL_BUTTON_LEFT, x, y);
    push(SDL_MOUSEBUTTONUP, SDL_BUTTON_LEFT, x, y);
    f.game->doInput();
    f.game->pInterface->updateObjectInterface();
}

void screenshot(Fixture& f, const std::string& picture) {
    SDL_SetRenderTarget(renderer, screenTexture);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    f.game->drawScreen();
    auto image = renderReadSurface(renderer);
    SDL_SetRenderTarget(renderer, nullptr);
    require(image != nullptr, "could not read back " + picture);
    require(SavePNG(image.get(), (gOut + "/" + picture).c_str()) == 0, "could not save " + picture);
}

std::string commandName(int command) {
    switch(command) {
        case CMD_HOUSE_AUTO_REPAIR: return "CMD_HOUSE_AUTO_REPAIR";
        case CMD_BUILDER_UPGRADE:   return "CMD_BUILDER_UPGRADE";
        default:                    return std::to_string(command);
    }
}

void checkRow(const std::string& size) {
    Fixture f;
    Game& game = *f.game;
    GameInterface& ui = *game.pInterface;
    const int me = pLocalPlayer->getPlayerID();

    // Own builders the Dune City technology lets upgrade, and the ones it does not.
    std::vector<BuilderBase*> builders;
    for(const auto& [item, x, y] : std::vector<std::tuple<int, int, int>>{
            {Structure_ConstructionYard, 4, 4}, {Structure_LightFactory, 8, 4}, {Structure_HeavyFactory, 12, 4},
            {Structure_HighTechFactory, 16, 4}, {Structure_Barracks, 20, 4}, {Structure_WOR, 24, 4},
            {Structure_StarPort, 28, 4}})
        builders.push_back(dynamic_cast<BuilderBase*>(f.building(f.own, item, x, y)));
    for(const auto* builder : builders) require(builder != nullptr, "an own builder is not a builder");
    // Ineligible on purpose: one upgrading already, one at its highest level.
    auto* upgrading = dynamic_cast<BuilderBase*>(f.building(f.own, Structure_LightFactory, 4, 10));
    auto* topLevel = dynamic_cast<BuilderBase*>(f.building(f.own, Structure_HeavyFactory, 8, 10));
    auto* windTrap = f.building(f.own, Structure_WindTrap, 12, 10);
    auto* zone = dynamic_cast<ZoneStructure*>(f.own->placeStructure(NONE_ID, Structure_ZoneResidential, 16, 10, true, true));
    auto* enemyYard = dynamic_cast<BuilderBase*>(f.building(f.enemy, Structure_ConstructionYard, 50, 50));
    require(upgrading && topLevel && zone && enemyYard, "the ineligible fixture is incomplete");
    zone->setStartingLevel(2);
    require(upgrading->isAllowedToUpgrade() && topLevel->getMaxUpgradeLevel() > 0 && enemyYard->isAllowedToUpgrade(),
            "the fixture's ineligible builders have no upgrade to withhold");
    f.setCredits(f.own, 20000);
    topLevel->curUpgradeLev = static_cast<Uint8>(topLevel->getMaxUpgradeLevel());
    require(!topLevel->isAllowedToUpgrade(), "the top-level Heavy Factory can still upgrade");
    // The Light Factory upgrading already: started just before the click, and nearly paid so it
    // takes almost nothing from the credits the click budgets.
    auto armUpgrading = [&]() {
        upgrading->upgrading = true;
        upgrading->upgradeProgress = FixPoint(upgrading->getUpgradeCost() - 1);
        upgrading->upgradeProgressFromStartingCredits = 0;
    };

    // The own builders that can be upgraded now, by the rule the row must follow, cheapest first.
    auto eligibleNow = [&]() {
        std::vector<std::pair<int, Uint32>> eligible;
        for(const StructureBase* s : structureList) {
            if(s->getOwner() != f.own || !s->isABuilder()) continue;
            const auto* builder = static_cast<const BuilderBase*>(s);
            if(!builder->isUpgrading() && builder->isAllowedToUpgrade())
                eligible.emplace_back(builder->getUpgradeCost(), builder->getObjectID());
        }
        std::sort(eligible.begin(), eligible.end());
        return eligible;
    };
    std::set<Uint32> noUpgrade;   // own builders the technology gives no upgrade
    for(const auto* builder : builders)
        if(!builder->isAllowedToUpgrade()) noUpgrade.insert(builder->getObjectID());
    {
        armUpgrading();
        const auto eligible = eligibleNow();
        require(eligible.size() >= 3, "fewer than three own builders can upgrade at tech 8: " + std::to_string(eligible.size()));
        require(eligible[2].first > 0, "the third cheapest upgrade costs nothing");
        std::string costs;
        for(const auto& [cost, id] : eligible) {
            require(id != upgrading->getObjectID() && id != topLevel->getObjectID(), "an ineligible builder counts as eligible");
            costs += " " + std::to_string(cost);
        }
        record("fixture", size + " eligible upgrade costs" + costs + "; " + std::to_string(noUpgrade.size())
               + " own builders without an upgrade");
        upgrading->upgrading = false;
        upgrading->upgradeProgress = 0;
    }

    auto damage = [&]() {
        for(StructureBase* s : std::initializer_list<StructureBase*>{windTrap, builders[2]}) {
            s->setHealth(s->getMaxHealth() / 2);
            s->repairing = false;
        }
    };
    auto upgradingIDs = [&]() {
        std::set<Uint32> ids;
        for(const StructureBase* s : structureList)
            if(s->isABuilder() && static_cast<const BuilderBase*>(s)->isUpgrading()) ids.insert(s->getObjectID());
        return ids;
    };

    // --- layout ---
    game.unselectAll(game.selectedList);
    game.selectedList.clear();
    game.selectionChanged();
    ui.updateObjectInterface();
    require(!ui.repairUpgradeOption && ui.autoRepairButton.getText() == "Repair all: off",
            "the row does not default to Repair all (" + ui.autoRepairButton.getText() + ")");
    {
        auto data = [&](Widget& widget) { return ui.windowWidget.getWidgetDataFromWidget(&widget); };
        const auto* main = data(ui.autoRepairButton);
        const auto* option = data(ui.repairOptionButton);
        const auto* stats = data(ui.statsButton);
        const int sidebarLeft = getRendererWidth() - SIDEBARWIDTH;
        require(main && option && stats && ui.autoRepairButton.isVisible() && ui.repairOptionButton.isVisible(),
                "the repair row is not shown");
        require(main->position.y == option->position.y && main->size.y == option->size.y
                    && main->position.x >= sidebarLeft && main->position.x + main->size.x < option->position.x
                    && option->position.x + option->size.x <= getRendererWidth() && option->size.x >= 20
                    && main->size.y >= 36,
                "the main button and the option switch do not share one row inside the sidebar");
        require(stats->position.y + stats->size.y <= getRendererHeight(), "Stats falls off the screen");
        record("layout", size + " main " + std::to_string(main->position.x) + "," + std::to_string(main->position.y)
               + " " + std::to_string(main->size.x) + "x" + std::to_string(main->size.y) + " switch x "
               + std::to_string(option->position.x) + " stats bottom " + std::to_string(stats->position.y + stats->size.y));
    }
    screenshot(f, "repair-row-" + size + "-repair-all.png");

    // --- repair all ---
    f.own->setAutoRepairEnabled(false);
    damage();
    require(upgradingIDs().empty(), "a builder is upgrading before Repair all");
    auto before = queued(game);
    clickWidget(f, ui.autoRepairButton);
    auto sent = since(before, game);
    require(sent.size() == 1 && std::get<1>(sent[0]) == me && std::get<2>(sent[0]) == CMD_HOUSE_AUTO_REPAIR
                && std::get<3>(sent[0]) == std::vector<Uint32>{1},
            "Repair all did not send exactly CMD_HOUSE_AUTO_REPAIR(1) from the local player");
    require(f.runUntil(60, [&] { return windTrap->getHealth() == windTrap->getMaxHealth()
                                        && builders[2]->getHealth() == builders[2]->getMaxHealth(); }),
            "Repair all did not repair the damaged Wind Trap and builder");
    ui.updateObjectInterface();
    require(upgradingIDs().empty(), "Repair all started an upgrade");
    require(f.own->isAutoRepairEnabled() && ui.autoRepairButton.getText() == "Repair all: on",
            "the row does not show Repair all on");
    before = queued(game);
    clickWidget(f, ui.autoRepairButton);
    sent = since(before, game);
    require(sent.size() == 1 && std::get<2>(sent[0]) == CMD_HOUSE_AUTO_REPAIR && std::get<3>(sent[0]) == std::vector<Uint32>{0},
            "a second Repair all click did not switch automatic repair off");
    require(f.runUntil(5, [&] { return !f.own->isAutoRepairEnabled(); }), "automatic repair stayed on");
    record("repair_all", size + " one CMD_HOUSE_AUTO_REPAIR, Wind Trap and builder at full health, no upgrade started");

    // --- switch ---
    before = queued(game);
    clickWidget(f, ui.repairOptionButton);
    require(ui.repairUpgradeOption && ui.autoRepairButton.getText() == "Repair & upgrade"
                && since(before, game).empty(),
            "the option switch did not choose Repair & upgrade all without a command");
    screenshot(f, "repair-row-" + size + "-repair-upgrade.png");
    clickWidget(f, ui.repairOptionButton);
    require(!ui.repairUpgradeOption && ui.autoRepairButton.getText() == "Repair all: off",
            "the option switch did not switch back to Repair all");
    clickWidget(f, ui.repairOptionButton);
    require(ui.repairUpgradeOption, "the option switch did not choose Repair & upgrade all again");

    // --- repair & upgrade all ---
    damage();
    const FixPoint trapHealth = windTrap->getHealth();
    armUpgrading();
    const auto eligible = eligibleNow();
    const int credits = eligible[0].first + eligible[1].first + eligible[2].first - 1;
    f.setCredits(f.own, credits);
    before = queued(game);
    clickWidget(f, ui.autoRepairButton);
    sent = since(before, game);
    std::vector<Uint32> upgradeOrder;
    bool autoRepairOn = false;
    for(const auto& [cycle, player, command, parameters] : sent) {
        require(player == me, "Repair & upgrade all sent a command for another player");
        if(command == CMD_HOUSE_AUTO_REPAIR && parameters == std::vector<Uint32>{1}) autoRepairOn = true;
        else if(command == CMD_BUILDER_UPGRADE && parameters.size() == 1) upgradeOrder.push_back(parameters[0]);
        else require(false, "Repair & upgrade all sent an unexpected " + commandName(command));
    }
    const std::vector<Uint32> cheapestTwo{eligible[0].second, eligible[1].second};
    require(autoRepairOn && upgradeOrder == cheapestTwo,
            "Repair & upgrade all did not send automatic repair and the two cheapest upgrades in order ("
            + std::to_string(upgradeOrder.size()) + " upgrades)");
    const std::string status = "Repair all on. Upgrading 2 of " + std::to_string(eligible.size()) + " (credits)";
    require(ui.repairUpgradeStatus == status, "the status reads \"" + ui.repairUpgradeStatus + "\", not \"" + status + "\"");
    const std::set<Uint32> expected{eligible[0].second, eligible[1].second, upgrading->getObjectID()};
    require(f.runUntil(5, [&] { return f.own->isAutoRepairEnabled() && upgradingIDs().count(eligible[1].second); }),
            "the commands did not run");
    std::set<Uint32> started = upgradingIDs();
    started.erase(enemyYard->getObjectID());
    require(std::includes(expected.begin(), expected.end(), started.begin(), started.end())
                && started.count(eligible[0].second) && started.count(eligible[1].second),
            "the commands did not start exactly the two cheapest upgrades");
    require(!enemyYard->isUpgrading() && !topLevel->isUpgrading(), "an ineligible builder started upgrading");
    for(std::size_t i = 2; i < eligible.size(); ++i)
        require(!dynamic_cast<BuilderBase*>(game.getObjectManager().getObject(eligible[i].second))->isUpgrading(),
                "an upgrade the credits did not cover started");
    for(const Uint32 id : noUpgrade)
        require(!dynamic_cast<BuilderBase*>(game.getObjectManager().getObject(id))->isUpgrading(),
                "a builder without an upgrade started one");
    f.run(10);
    require(windTrap->getHealth() > trapHealth && (windTrap->isRepairing() || windTrap->getHealth() == windTrap->getMaxHealth()),
            "Repair & upgrade all did not repair the Wind Trap");
    for(std::size_t i = 2; i < eligible.size(); ++i)
        require(!dynamic_cast<BuilderBase*>(game.getObjectManager().getObject(eligible[i].second))->isUpgrading(),
                "an upgrade the credits did not cover started later");
    record("repair_upgrade_all", size + " " + std::to_string(credits) + " credits: auto repair on, upgrades "
           + std::to_string(upgradeOrder.size()) + " of " + std::to_string(eligible.size())
           + " cheapest first; status \"" + ui.repairUpgradeStatus + "\"; credits now " + std::to_string(f.own->getCredits()));

    // --- authority ---
    auto* target = dynamic_cast<BuilderBase*>(game.getObjectManager().getObject(eligible.back().second));
    f.setCredits(f.own, 20000);
    Command(f.playerOf(f.enemy), CMD_BUILDER_UPGRADE, target->getObjectID()).executeCommand();
    require(!target->isUpgrading(), "the enemy player's CMD_BUILDER_UPGRADE upgraded an own builder");
    record("authority", size + " an enemy CMD_BUILDER_UPGRADE leaves an own builder alone");
}

} // namespace RepairUpgradeAllProbe

int runRepairUpgradeAllProbe() {
    using namespace RepairUpgradeAllProbe;
    try {
        const char* outEnv = std::getenv("REPAIR_UPGRADE_OUT");
        const char* sizeEnv = std::getenv("REPAIR_UPGRADE_SIZE");
        require(outEnv != nullptr && sizeEnv != nullptr, "Missing REPAIR_UPGRADE_OUT or REPAIR_UPGRADE_SIZE");
        gOut = outEnv;
        const std::string size = std::to_string(getRendererWidth()) + "x" + std::to_string(getRendererHeight());
        require(size == sizeEnv, "the game runs at " + size + ", not the requested " + sizeEnv);
        require(ModManager::instance().setActiveMod("dunecity"), "Missing the dunecity mod");
        settings.general.playerName = "Repair tester";
        gModOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        checkRow(size);
        SDL_Log("REPAIR_UPGRADE_PROBE_PASS: %s layout, Repair all, option switch, Repair & upgrade all and authority",
                size.c_str());
    } catch(const std::exception& error) {
        SDL_Log("REPAIR_UPGRADE_PROBE_EXCEPTION: %s", error.what());
        currentGame = nullptr;
    }
    return -1;
}
