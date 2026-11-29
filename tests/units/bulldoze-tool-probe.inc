// The sidebar Bulldoze tool (include/BulldozeTool.h). Stefan: "need a little set of icons at top of
// menu one for bulldoze. for mass destroying buildings when renovating for human".
// The player's own path (CLAUDE.md, "Player features"): the real sidebar icon clicked with SDL mouse
// events through Game::doInput, a real left-button drag on the map, game cycles run, and checked:
// sidebar    the icon row sits at the top of the empty-selection stack, inside the sidebar and above
//            the Ornithopter button; the stack still ends on the screen; a second click closes the
//            cursor; a selection hides the row and closes the cursor
// sweep      one drag over own R/C/I zones (one garrisoned), a Wind Trap, Barracks, Construction Yard,
//            a Wall and own roads, among an own Nuclear Plant, a zone an own garrison holds, enemy and
//            ally buildings, zones and roads and a road nobody owns: the preview is exactly what the
//            release sends; only the own things go (Destroy: no sale, no refund); the garrison walks
//            out at full health first; everything else is untouched; the cursor stays open
// click      a single click removes the one own building under it
// cancel     right click and Esc close the cursor (Esc opens no menu); a right click during a drag
//            sends nothing
// authority  CMD_CITY_TOOL bulldoze from an enemy, an ally or no player leaves an own road; the
//            owner's command leaves enemy, ally and unowned roads and a plain tile, and removes its own
// captured   an enemy Wind Trap taken by infantry and an enemy zone taken by a garrison keep their
//            builder beside their holder; their panels say "Captured from Harkonnen" with no Destroy
//            or Sell; Destroy, Sell, the zone demolition and the Bulldoze city tool from the captor or
//            the builder, and a sweep, leave both standing; the builder retaking it ends the state
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <Command.h>
#include <ScreenBorder.h>
#include <GameInterface.h>
#include <BulldozeTool.h>
#include <FileClasses/LoadSavePNG.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <structures/StructureBase.h>
#include <structures/ZoneStructure.h>
#include <units/UnitBase.h>
#include <dunecity/CitySimulation.h>
#include <dunecity/CityConstants.h>
#include <misc/draw_util.h>
#include <GUI/ObjectInterfaces/DefaultStructureInterface.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace BulldozeToolProbe {

inline void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("BULLDOZE_TOOL_PROBE_FAIL: %s", why.c_str());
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
    // The MCVs keep the houses alive, in far corners.
    data += "[Player1]\nCredits=2000\nBrain=Team1\n[Player2]\nCredits=2000\nBrain=Team2\n"
            "[Player3]\nCredits=2000\nBrain=Team1\n"
            "[UNITS]\nID001=Player1,MCV,256,0,64,Guard\nID002=Player2,MCV,256,"
            + std::to_string(kMapSize * kMapSize - 1) + ",64,Guard\nID003=Player3,MCV,256,"
            + std::to_string(kMapSize - 1) + ",64,Guard\n";
    return data;
}

/// Atreides (the local human, team 1) and its ally Ordos (team 1) against Harkonnen (team 2).
struct Fixture {
    std::unique_ptr<Game> game;
    House* own = nullptr;
    House* enemy = nullptr;
    House* ally = nullptr;

    Fixture() {
        auto options = gModOptions;
        options.immortalHumanPlayer = false;
        // The held zone's Trooper sits 5 tiles from the enemy zone and Wind Trap the sweep must leave;
        // with Dune City's default building fire (protocol 206) it shoots them during the sweep.
        // The sweep is checked on its own, so this fixture keeps the unit-only combat premise.
        options.turretsFireOnBuildings = false;
        settings.general.playerName = "Bulldoze tester";
        GameInitSettings init("bulldoze-tool.ini", fixtureMap(), "Bulldoze tool", true, options);
        init.randomSeed = 23;
        GameInitSettings::HouseInfo a(HOUSE_ATREIDES, 1);
        a.addPlayerInfo({"Bulldoze tester", "HumanPlayer"});
        init.addHouseInfo(a);
        GameInitSettings::HouseInfo h(HOUSE_HARKONNEN, 2);
        h.addPlayerInfo({"Enemy", "HumanPlayer"});
        init.addHouseInfo(h);
        GameInitSettings::HouseInfo o(HOUSE_ORDOS, 1);
        o.addPlayerInfo({"Ally", "HumanPlayer"});
        init.addHouseInfo(o);
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true;   // Private fixture, never a public match-analytics sample.
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        own = game->getHouse(HOUSE_ATREIDES);
        enemy = game->getHouse(HOUSE_HARKONNEN);
        ally = game->getHouse(HOUSE_ORDOS);
        require(own && enemy && ally, "fixture houses missing");
        require(game->isCitySimEnabled(), "the fixture is not a city game");
        require(pLocalHouse == own && pLocalPlayer != nullptr && game->mayUseBulldozeTool(),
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

    ZoneStructure* zone(House* house, int item, int x, int y, int level = 2) {
        auto* z = dynamic_cast<ZoneStructure*>(house->placeStructure(NONE_ID, item, x, y, true, true));
        require(z != nullptr, "cannot place a zone at " + std::to_string(x) + "," + std::to_string(y));
        z->setStartingLevel(level);
        z->setVisible(VIS_ALL, true);
        return z;
    }

    UnitBase* unit(House* house, int item, int x, int y) {
        auto* u = house->createUnit(item, true);
        require(u != nullptr, "cannot create a unit");
        u->deploy(Coord(x, y));
        u->setVisible(VIS_ALL, true);
        u->doSetAttackMode(GUARD);
        return u;
    }

    Uint8 playerOf(const House* house) const { return house->getPlayerList().front()->getPlayerID(); }

    void capture(const UnitBase* soldier, const ZoneStructure* z) {
        Command(playerOf(soldier->getOwner()), CMD_INFANTRY_CAPTURE, soldier->getObjectID(), z->getObjectID())
            .executeCommand();
    }

    bool alive(Uint32 id) const { return game->getObjectManager().getObject(id) != nullptr; }

    void run(int seconds) {
        const Uint32 end = game->getGameCycleCount() + MILLI2CYCLES(seconds * 1000);
        while(game->getGameCycleCount() < end) game->updateGameState();
    }

    template<class F> bool runUntil(int seconds, F done) {
        const Uint32 end = game->getGameCycleCount() + MILLI2CYCLES(seconds * 1000);
        while(game->getGameCycleCount() < end) {
            if(done()) return true;
            game->updateGameState();
        }
        return done();
    }
};

void record(const std::string& name, const std::string& detail) {
    SDL_Log("BULLDOZE_TOOL_CASE: %s %s", name.c_str(), detail.c_str());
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

std::vector<Sent> since(const std::multiset<Sent>& before, Game& game) {
    const auto after = queued(game);
    std::vector<Sent> added;
    std::set_difference(after.begin(), after.end(), before.begin(), before.end(), std::back_inserter(added));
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

Point tileOnScreen(Coord tile) {
    const int x = screenborder->world2screenX(tile.x * TILESIZE + TILESIZE / 2);
    const int y = screenborder->world2screenY(tile.y * TILESIZE + TILESIZE / 2);
    require(screenborder->isScreenCoordInsideMap(x, y),
            "tile " + std::to_string(tile.x) + "," + std::to_string(tile.y) + " is outside the map view");
    return Point(x, y);
}

/// Shows the map around CENTER at the smallest zoom level, so a whole sweep fits on the screen.
void view(Fixture& f, Coord center) {
    currentGameMap->viewMap(f.own->getHouseID(), center, 20);
    currentZoomlevel = 0;
    screenborder->adjustScreenBorderToMapsize(kMapSize, kMapSize);
    screenborder->setNewScreenCenter(Coord(center.x * TILESIZE + TILESIZE / 2, center.y * TILESIZE + TILESIZE / 2));
}

/// A real left click on a sidebar WIDGET through Game::doInput.
void clickWidget(Fixture& f, Widget& widget) {
    auto* data = f.game->pInterface->windowWidget.getWidgetDataFromWidget(&widget);
    require(data != nullptr, "the widget is not laid out in the interface");
    const int x = data->position.x + data->size.x / 2;
    const int y = data->position.y + data->size.y / 2;
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    push(SDL_MOUSEMOTION, 0, x, y);
    push(SDL_MOUSEBUTTONDOWN, SDL_BUTTON_LEFT, x, y);
    push(SDL_MOUSEBUTTONUP, SDL_BUTTON_LEFT, x, y);
    f.game->doInput();
    f.game->pInterface->updateObjectInterface();
}

/// A real left-button drag from tile FROM to tile TO. One frame is drawn while the button is held
/// (saved as PICTURE unless empty); returns the preview that frame drew.
BulldozeTool::Plan drag(Fixture& f, Coord from, Coord to, const std::string& picture) {
    Game& game = *f.game;
    const Point a = tileOnScreen(from);
    const Point b = tileOnScreen(to);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    push(SDL_MOUSEMOTION, 0, a.x, a.y);
    push(SDL_MOUSEBUTTONDOWN, SDL_BUTTON_LEFT, a.x, a.y);
    push(SDL_MOUSEMOTION, 0, b.x, b.y);
    game.doInput();
    require(game.bulldozeDragging, "the press on the map did not start a sweep");
    SDL_SetRenderTarget(renderer, screenTexture);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    game.drawScreen();
    auto image = renderReadSurface(renderer);
    SDL_SetRenderTarget(renderer, nullptr);
    require(image != nullptr, "could not read back the preview frame");
    if(!picture.empty())
        require(SavePNG(image.get(), (gOut + "/" + picture).c_str()) == 0, "could not save " + picture);
    const BulldozeTool::Plan preview = game.bulldozePreview;
    push(SDL_MOUSEBUTTONUP, SDL_BUTTON_LEFT, b.x, b.y);
    game.doInput();
    require(!game.bulldozeDragging, "the release did not end the sweep");
    return preview;
}

void checkTool(const std::string& size) {
    Fixture f;
    Game& game = *f.game;
    GameInterface& ui = *game.pInterface;
    const Uint8 me = pLocalPlayer->getPlayerID();

    // Inside the sweep (tiles 15,15 to 40,33).
    auto* garrisoned = f.zone(f.own, Structure_ZoneResidential, 16, 16);
    auto* commercial = f.zone(f.own, Structure_ZoneCommercial, 21, 16);
    auto* industrial = f.zone(f.own, Structure_ZoneIndustrial, 26, 16);
    auto* enemyZone = f.zone(f.enemy, Structure_ZoneResidential, 31, 16);
    auto* heldZone = f.zone(f.enemy, Structure_ZoneCommercial, 36, 16);
    auto* windTrap = f.building(f.own, Structure_WindTrap, 16, 21);
    auto* barracks = f.building(f.own, Structure_Barracks, 21, 21);
    auto* yard = f.building(f.own, Structure_ConstructionYard, 26, 21);
    auto* reactor = f.building(f.own, Structure_NuclearPlant, 31, 21);
    auto* enemyTrap = f.building(f.enemy, Structure_WindTrap, 36, 21);
    auto* allyTrap = f.building(f.ally, Structure_WindTrap, 16, 26);
    auto* allyZone = f.zone(f.ally, Structure_ZoneResidential, 21, 26);
    auto* wall = f.building(f.own, Structure_Wall, 26, 26);
    const std::set<std::pair<int, int>> ownRoads{{16, 31}, {17, 31}, {18, 31}};
    for(const auto& [x, y] : ownRoads) f.own->placeStructure(NONE_ID, Structure_Road, x, y, true, true);
    const Coord unownedRoad(20, 31), enemyRoad(22, 31), allyRoad(24, 31);
    currentGameMap->getTile(unownedRoad)->setRoad(true);
    f.enemy->placeStructure(NONE_ID, Structure_Road, enemyRoad.x, enemyRoad.y, true, true);
    f.ally->placeStructure(NONE_ID, Structure_Road, allyRoad.x, allyRoad.y, true, true);
    for(const auto& [x, y] : ownRoads)
        require(currentGameMap->getTile(x, y)->isRoad() && currentGameMap->getTile(x, y)->getOwner() == f.own->getHouseID(),
                "an own road was not laid");
    require(currentGameMap->getTile(unownedRoad)->getOwner() != f.own->getHouseID()
                && currentGameMap->getTile(enemyRoad)->getOwner() == f.enemy->getHouseID()
                && currentGameMap->getTile(allyRoad)->getOwner() == f.ally->getHouseID(),
            "the foreign roads do not have their owners");
    // Outside the sweep, for the single click.
    const Uint32 outsideID = f.building(f.own, Structure_WindTrap, 50, 50)->getObjectID();

    // Two Soldiers hold the own Residential zone; a Trooper takes the enemy Commercial zone.
    std::vector<UnitBase*> occupants{f.unit(f.own, Unit_Soldier, 20, 19), f.unit(f.own, Unit_Soldier, 21, 19)};
    for(auto* soldier : occupants) f.capture(soldier, garrisoned);
    f.capture(f.unit(f.own, Unit_Trooper, 40, 16), heldZone);
    require(f.runUntil(40, [&] { return garrisoned->getGarrisonSize() == 2 && heldZone->getOwner() == f.own; }),
            "the garrisons did not form: own " + std::to_string(garrisoned->getGarrisonSize())
            + " held owner " + std::to_string(heldZone->getOwner()->getHouseID()));
    require(heldZone->getGarrisonOriginalOwner() == f.enemy->getHouseID(), "the held zone does not remember its owner");
    f.run(1);

    const Uint32 garrisonedID = garrisoned->getObjectID();
    const std::set<Uint32> removed{garrisonedID, commercial->getObjectID(), industrial->getObjectID(),
                                   windTrap->getObjectID(), barracks->getObjectID(), yard->getObjectID(),
                                   wall->getObjectID()};
    std::map<Uint32, std::pair<const House*, FixPoint>> kept;
    for(const ObjectBase* object : std::initializer_list<const ObjectBase*>{enemyZone, heldZone, reactor, enemyTrap,
                                                                             allyTrap, allyZone})
        kept[object->getObjectID()] = {object->getOwner(), object->getHealth()};
    const Uint32 heldID = heldZone->getObjectID();
    const Uint32 reactorID = reactor->getObjectID();
    std::vector<std::pair<Uint32, FixPoint>> occupantHealth;
    for(const auto* soldier : occupants) occupantHealth.emplace_back(soldier->getObjectID(), soldier->getHealth());

    // --- sidebar ---
    game.unselectAll(game.selectedList);
    game.selectedList.clear();
    game.selectionChanged();
    ui.updateObjectInterface();
    require(ui.toolRowShown && ui.bulldozeButton.isVisible() && ui.bulldozeButton.isEnabled(),
            "the Bulldoze icon is not shown and enabled for the playing human");
    require(ui.bulldozeButton.getTooltipText().find("Bulldoze") != std::string::npos,
            "the Bulldoze icon's tooltip does not say Bulldoze");
    {
        auto data = [&](Widget& widget) { return ui.windowWidget.getWidgetDataFromWidget(&widget); };
        const auto* tool = data(ui.bulldozeButton);
        const auto* ornithopter = data(ui.ornithopterSelectButton);
        const auto* stats = data(ui.statsButton);
        const int sidebarLeft = getRendererWidth() - SIDEBARWIDTH;
        require(tool && ornithopter && stats, "the sidebar stack is not laid out");
        require(tool->position.x >= sidebarLeft && tool->position.x + tool->size.x <= getRendererWidth()
                    && tool->position.y >= 146 && tool->size.x >= 26 && tool->size.y >= 26,
                "the tool row is not a full-size icon inside the sidebar below the credits");
        require(ornithopter->position.y >= tool->position.y + tool->size.y,
                "the tool row overlaps the Ornithopter button");
        require(stats->position.y + stats->size.y <= getRendererHeight(), "Stats falls off the screen");
        for(auto& button : ui.builderButtons) {
            if(!button.isVisible()) continue;
            const auto* row = data(button);
            require(row && row->position.y + row->size.y <= getRendererHeight() - 2, "a builder shortcut falls off the screen");
        }
        record("sidebar", size + " icon " + std::to_string(tool->position.x) + "," + std::to_string(tool->position.y)
               + " ornithopter y " + std::to_string(ornithopter->position.y)
               + " stats bottom " + std::to_string(stats->position.y + stats->size.y));
    }
    clickWidget(f, ui.bulldozeButton);
    require(game.currentCursorMode == Game::CursorMode_Bulldoze && ui.bulldozeButton.getToggleState(),
            "a click on the Bulldoze icon did not open its cursor");
    clickWidget(f, ui.bulldozeButton);
    require(game.currentCursorMode == Game::CursorMode_Normal && !ui.bulldozeButton.getToggleState(),
            "a second click on the Bulldoze icon did not close its cursor");
    clickWidget(f, ui.bulldozeButton);
    game.selectedList.insert(reactorID);
    reactor->setSelected(true);
    game.selectionChanged();
    require(game.currentCursorMode == Game::CursorMode_Normal && !ui.bulldozeButton.isVisible(),
            "a selection did not close the Bulldoze cursor and hide the tool row");
    game.unselectAll(game.selectedList);
    game.selectedList.clear();
    game.selectionChanged();
    require(ui.bulldozeButton.isVisible(), "the tool row did not come back with an empty selection");
    clickWidget(f, ui.bulldozeButton);
    require(game.currentCursorMode == Game::CursorMode_Bulldoze, "the Bulldoze icon did not reopen its cursor");

    // --- sweep ---
    view(f, Coord(28, 24));
    const auto beforeSweep = queued(game);
    const Uint32 soldBefore = f.own->getStructuresSold();
    const Uint32 saleBefore = f.own->getSaleCredits();
    const BulldozeTool::Plan preview = drag(f, Coord(15, 15), Coord(40, 33), "bulldoze-preview-" + size + ".png");
    const auto sent = since(beforeSweep, game);
    std::set<Uint32> previewed;
    std::set<std::pair<int, int>> previewedRoads;
    for(const auto& target : preview.targets) {
        if(target.kind == BulldozeTool::Target::Kind::Road) previewedRoads.insert({target.location.x, target.location.y});
        else previewed.insert(target.objectID);
        require(target.kind != BulldozeTool::Target::Kind::Sell, "a city sweep sells instead of destroying");
        require((target.kind == BulldozeTool::Target::Kind::GarrisonedZone) == (target.objectID == garrisonedID),
                "only the garrisoned zone is evacuated first");
    }
    require(previewed == removed && previewedRoads == ownRoads && !preview.truncated
                && preview.zones == 3 && preview.buildings == 4 && preview.roads == 3,
            "the preview is not exactly the own buildings, zones and roads: " + std::to_string(previewed.size())
            + " structures, " + std::to_string(previewedRoads.size()) + " roads");
    // Buildings go by the panels' Destroy; zones and roads by the Bulldoze city tool on their tile,
    // which leaves a zone standing while anyone is still inside.
    const std::set<Uint32> ownZones{garrisonedID, commercial->getObjectID(), industrial->getObjectID()};
    std::set<std::pair<int, int>> expectedTiles = previewedRoads;
    for(const ZoneStructure* z : {garrisoned, commercial, industrial})
        expectedTiles.insert({z->getLocation().x, z->getLocation().y});
    std::set<Uint32> demolished, evacuated;
    std::set<std::pair<int, int>> bulldozed;
    for(const auto& [cycle, player, command, parameters] : sent) {
        require(player == me, "the sweep sent a command for another player");
        if(command == CMD_STRUCTURE_DEMOLISH && parameters.size() == 1) demolished.insert(parameters[0]);
        else if(command == CMD_ZONE_EVACUATE && parameters.size() == 1) evacuated.insert(parameters[0]);
        else if(command == CMD_CITY_TOOL && parameters.size() == 3 && parameters[2] == DuneCity::CityTool_Bulldoze)
            bulldozed.insert({static_cast<int>(parameters[0]), static_cast<int>(parameters[1])});
        else require(false, "the sweep sent an unexpected command " + std::to_string(command));
    }
    std::set<Uint32> previewedBuildings;
    std::set_difference(previewed.begin(), previewed.end(), ownZones.begin(), ownZones.end(),
                        std::inserter(previewedBuildings, previewedBuildings.end()));
    require(demolished == previewedBuildings && bulldozed == expectedTiles
                && evacuated == std::set<Uint32>{garrisonedID} && sent.size() == removed.size() + ownRoads.size() + 1,
            "the release did not send exactly what the preview showed");
    const std::vector<Uint32> garrisonedBulldoze{static_cast<Uint32>(garrisoned->getLocation().x),
        static_cast<Uint32>(garrisoned->getLocation().y), static_cast<Uint32>(DuneCity::CityTool_Bulldoze)};
    bool evacuateFirst = false;
    for(const auto& [cycle, slot] : game.cmdManager.timeslot) {
        int evacuate = -1, demolish = -1;
        for(std::size_t i = 0; i < slot.size(); ++i) {
            const auto& p = slot[i].getParameter();
            if(slot[i].getCommandID() == CMD_ZONE_EVACUATE && p == std::vector<Uint32>{garrisonedID}) evacuate = static_cast<int>(i);
            if(slot[i].getCommandID() == CMD_CITY_TOOL && p == garrisonedBulldoze) demolish = static_cast<int>(i);
        }
        evacuateFirst = evacuateFirst || (evacuate >= 0 && demolish > evacuate);
    }
    require(evacuateFirst, "the garrisoned zone is not evacuated before it is demolished");
    require(game.currentCursorMode == Game::CursorMode_Bulldoze, "the cursor closed after a sweep");
    require(f.runUntil(10, [&] {
                for(const Uint32 id : removed) if(f.alive(id)) return false;
                for(const auto& [x, y] : ownRoads) if(currentGameMap->getTile(x, y)->isRoad()) return false;
                return true;
            }), "the sweep's commands did not remove the own buildings, zones and roads");
    f.run(1);
    for(const auto& [id, state] : kept) {
        const auto* object = game.getObjectManager().getObject(id);
        require(object != nullptr && object->getOwner() == state.first && object->getHealth() == state.second,
                "the sweep touched something it must leave: object " + std::to_string(id));
    }
    const auto* held = dynamic_cast<const ZoneStructure*>(game.getObjectManager().getObject(heldID));
    require(held && held->getOwner() == f.own && held->getGarrisonSize() == 1
                && held->getGarrisonOriginalOwner() == f.enemy->getHouseID(),
            "the zone an own garrison holds was not left as it was");
    require(currentGameMap->getTile(unownedRoad)->isRoad() && currentGameMap->getTile(enemyRoad)->isRoad()
                && currentGameMap->getTile(allyRoad)->isRoad()
                && currentGameMap->getTile(enemyRoad)->getOwner() == f.enemy->getHouseID()
                && currentGameMap->getTile(allyRoad)->getOwner() == f.ally->getHouseID(),
            "the sweep removed a road that is not the player's");
    for(const auto& [id, health] : occupantHealth) {
        const auto* soldier = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(id));
        require(soldier != nullptr && soldier->isActive() && !soldier->isPickedUp()
                    && soldier->getOwner() == f.own && soldier->getHealth() == health,
                "a garrison Soldier did not walk out unharmed");
    }
    require(f.own->getStructuresSold() == soldBefore && f.own->getSaleCredits() == saleBefore,
            "a city sweep refunded a building; Destroy pays nothing");
    record("sweep", size + " 4 buildings, 3 zones (garrison out unharmed), 3 roads; reactor, held zone, enemy/ally/unowned kept");

    // --- single click ---
    view(f, Coord(51, 51));
    const auto beforeClick = queued(game);
    const BulldozeTool::Plan click = drag(f, Coord(51, 51), Coord(51, 51), "");
    require(click.targets.size() == 1 && click.targets.front().objectID == outsideID
                && since(beforeClick, game).size() == 1,
            "a single click did not send the one own building under it");
    require(f.runUntil(5, [&] { return !f.alive(outsideID); }), "a single click did not remove the building");
    record("click", size + " one Wind Trap");

    // --- cancel ---
    const Point at = tileOnScreen(Coord(51, 51));
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    push(SDL_MOUSEBUTTONDOWN, SDL_BUTTON_RIGHT, at.x, at.y);
    push(SDL_MOUSEBUTTONUP, SDL_BUTTON_RIGHT, at.x, at.y);
    game.doInput();
    ui.updateObjectInterface();
    require(game.currentCursorMode == Game::CursorMode_Normal && !ui.bulldozeButton.getToggleState(),
            "a right click did not close the Bulldoze cursor");
    clickWidget(f, ui.bulldozeButton);
    require(game.currentCursorMode == Game::CursorMode_Bulldoze, "the Bulldoze icon did not reopen its cursor");
    SDL_KeyboardEvent escape{};
    escape.type = SDL_KEYDOWN;
    escape.keysym.sym = SDLK_ESCAPE;
    game.handleKeyInput(escape);
    require(game.currentCursorMode == Game::CursorMode_Normal && game.pInGameMenu == nullptr,
            "Esc did not just close the Bulldoze cursor");
    const Uint32 wallID = f.building(f.own, Structure_Wall, 52, 52)->getObjectID();
    clickWidget(f, ui.bulldozeButton);
    const auto beforeDrop = queued(game);
    const Point wallAt = tileOnScreen(Coord(52, 52));
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    push(SDL_MOUSEMOTION, 0, wallAt.x, wallAt.y);
    push(SDL_MOUSEBUTTONDOWN, SDL_BUTTON_LEFT, wallAt.x, wallAt.y);
    game.doInput();
    require(game.bulldozeDragging, "the press did not start a sweep");
    push(SDL_MOUSEBUTTONDOWN, SDL_BUTTON_RIGHT, wallAt.x, wallAt.y);
    push(SDL_MOUSEBUTTONUP, SDL_BUTTON_RIGHT, wallAt.x, wallAt.y);
    push(SDL_MOUSEBUTTONUP, SDL_BUTTON_LEFT, wallAt.x, wallAt.y);
    game.doInput();
    require(!game.bulldozeDragging && game.currentCursorMode == Game::CursorMode_Normal
                && since(beforeDrop, game).empty(),
            "a right click during a sweep sent commands or left the cursor open");
    f.run(1);
    require(f.alive(wallID), "a cancelled sweep removed a building");
    record("cancel", size + " right click, Esc (no menu), right click during a drag");

    // --- road command authority (protocol 203) ---
    const Coord mine(30, 40), plain(32, 40);
    f.own->placeStructure(NONE_ID, Structure_Road, mine.x, mine.y, true, true);
    const auto bulldoze = [](Uint8 player, Coord tile) {
        Command(player, CMD_CITY_TOOL, static_cast<Uint32>(tile.x), static_cast<Uint32>(tile.y),
                static_cast<Uint32>(DuneCity::CityTool_Bulldoze)).executeCommand();
    };
    bulldoze(f.playerOf(f.enemy), mine);
    bulldoze(f.playerOf(f.ally), mine);
    bulldoze(250, mine);   // No such player.
    require(currentGameMap->getTile(mine)->isRoad() && currentGameMap->getTile(mine)->getOwner() == f.own->getHouseID(),
            "an enemy, an ally or no player removed an own road");
    for(const Coord road : {enemyRoad, allyRoad, unownedRoad}) bulldoze(me, road);
    require(currentGameMap->getTile(enemyRoad)->isRoad() && currentGameMap->getTile(allyRoad)->isRoad()
                && currentGameMap->getTile(unownedRoad)->isRoad(),
            "the player removed a road that is not theirs");
    const int plainType = currentGameMap->getTile(plain)->getType();
    bulldoze(me, plain);
    require(!currentGameMap->getTile(plain)->isRoad() && currentGameMap->getTile(plain)->getType() == plainType,
            "bulldozing a plain tile changed it");
    bulldoze(me, mine);
    require(!currentGameMap->getTile(mine)->isRoad(), "the owner's bulldoze command left its own road");
    record("authority", "enemy/ally/no-player refused on an own road; own command refused on enemy/ally/unowned roads");
}

/// Stefan's sweep is for "renovating"; it must not hurt the player's own crew. With every way out
/// blocked, Evacuate leaves the Soldiers inside and the zone's demolition is refused, so the zone
/// stands with them unharmed - through the public command alone and through a real sweep.
void checkBlockedExit(const std::string& size) {
    Fixture f;
    Game& game = *f.game;
    const Uint8 me = pLocalPlayer->getPlayerID();
    auto* zone = f.zone(f.own, Structure_ZoneResidential, 30, 30);
    const std::vector<UnitBase*> crew{f.unit(f.own, Unit_Soldier, 30, 35), f.unit(f.own, Unit_Soldier, 31, 35)};
    for(auto* soldier : crew) f.capture(soldier, zone);
    require(f.runUntil(40, [&] { return zone->getGarrisonSize() == 2; }), "blocked exit: the garrison did not form");
    f.run(1);
    const Uint32 zoneID = zone->getObjectID();
    std::vector<std::pair<Uint32, FixPoint>> health;
    for(const auto* soldier : crew) health.emplace_back(soldier->getObjectID(), soldier->getHealth());
    const auto unharmedInside = [&](const std::string& path) {
        require(f.alive(zoneID) && zone->getOwner() == f.own && zone->getGarrisonSize() == 2,
                path + ": the occupied zone came down or lost its crew");
        for(const auto& [id, before] : health) {
            const auto* soldier = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(id));
            require(soldier != nullptr && soldier->getHealth() == before, path + ": an occupant was hurt");
        }
    };

    // The public command alone, exits free: the Bulldoze city tool is refused while anyone is inside.
    const std::vector<Uint32> bulldozeZone{static_cast<Uint32>(zone->getLocation().x),
        static_cast<Uint32>(zone->getLocation().y), static_cast<Uint32>(DuneCity::CityTool_Bulldoze)};
    Command(me, CMD_CITY_TOOL, bulldozeZone[0], bulldozeZone[1], bulldozeZone[2]).executeCommand();
    unharmedInside("CMD_CITY_TOOL bulldoze on an occupied zone");

    // Every free tile becomes an allied wall (allies draw no garrison fire), so nobody can come out.
    int walls = 0;
    for(int y = 0; y < currentGameMap->getSizeY(); ++y)
        for(int x = 0; x < currentGameMap->getSizeX(); ++x)
            if(!currentGameMap->getTile(x, y)->hasAGroundObject()
               && f.ally->placeStructure(NONE_ID, Structure_Wall, x, y, true, true) != nullptr) ++walls;
    for(int y = 0; y < currentGameMap->getSizeY(); ++y)
        for(int x = 0; x < currentGameMap->getSizeX(); ++x)
            require(currentGameMap->getTile(x, y)->hasAGroundObject(), "blocked exit: a tile stayed free");

    // A real sweep: the sidebar icon, then one click on the zone.
    clickWidget(f, game.pInterface->bulldozeButton);
    require(game.currentCursorMode == Game::CursorMode_Bulldoze, "blocked exit: the icon did not open the tool");
    view(f, Coord(31, 31));
    const auto before = queued(game);
    const BulldozeTool::Plan preview = drag(f, Coord(31, 31), Coord(31, 31), "");
    const auto sent = since(before, game);
    require(preview.targets.size() == 1 && preview.targets.front().kind == BulldozeTool::Target::Kind::GarrisonedZone
                && sent.size() == 2 && std::get<2>(sent[0]) != std::get<2>(sent[1]),
            "blocked exit: the sweep did not send Evacuate and Demolish for the zone");
    for(const auto& [cycle, player, command, parameters] : sent)
        require(player == me && ((command == CMD_ZONE_EVACUATE && parameters == std::vector<Uint32>{zoneID})
                                 || (command == CMD_CITY_TOOL && parameters == bulldozeZone)),
                "blocked exit: the sweep sent an unexpected command");
    f.run(3);
    unharmedInside("sweep with every exit blocked");
    record("blocked_exit", size + " " + std::to_string(walls)
           + " allied walls: CMD_CITY_TOOL bulldoze and a real sweep leave the zone with 2 unharmed Soldiers inside");
}

/// Stefan: "you can't bulldoze buildings not originally owned by you. capturing enemy buildings should
/// have a state similar to deviated units where both attributes are maintained".
void checkCaptured(const std::string& size) {
    Fixture f;
    Game& game = *f.game;
    const Uint8 me = pLocalPlayer->getPlayerID();
    const Uint8 builder = f.playerOf(f.enemy);
    const auto structureAt = [&](Coord at, const House* house) -> StructureBase* {
        auto* s = const_cast<StructureBase*>(dynamic_cast<const StructureBase*>(currentGameMap->getTile(at)->getGroundObject()));
        return s != nullptr && s->getOwner() == house ? s : nullptr;
    };
    // Infantry capture (InfantryBase): an enemy Wind Trap in the red with a Soldier beside it.
    auto* enemyTrap = f.building(f.enemy, Structure_WindTrap, 20, 30);
    const Coord trapAt = enemyTrap->getLocation();
    enemyTrap->setHealth(enemyTrap->getMaxHealth() / 5);
    auto* soldier = f.unit(f.own, Unit_Soldier, trapAt.x - 1, trapAt.y);
    Command(me, CMD_INFANTRY_CAPTURE, soldier->getObjectID(), enemyTrap->getObjectID()).executeCommand();
    require(f.runUntil(40, [&] { return structureAt(trapAt, f.own) != nullptr; }),
            "captured: the Soldier did not take the enemy Wind Trap");
    StructureBase* trap = structureAt(trapAt, f.own);
    // Garrison capture (ZoneStructure::transferOwnership): a Trooper walks into an enemy zone.
    auto* zone = f.zone(f.enemy, Structure_ZoneCommercial, 36, 30);
    f.capture(f.unit(f.own, Unit_Trooper, 40, 30), zone);
    require(f.runUntil(40, [&] { return zone->getOwner() == f.own; }), "captured: the Trooper did not take the enemy zone");
    f.run(1);
    const Uint32 trapID = trap->getObjectID(), zoneID = zone->getObjectID();
    for(const StructureBase* s : std::initializer_list<const StructureBase*>{trap, zone})
        require(s->isCaptured() && s->getOwner() == f.own && s->getOriginalHouseID() == f.enemy->getHouseID()
                    && !s->mayBeRemovedBy(f.own) && !s->mayBeRemovedBy(f.enemy) && !s->canSell(),
                "captured: a captured structure does not keep its builder beside its holder");

    // The panels name the builder and offer no Destroy or Sell.
    for(StructureBase* s : {trap, static_cast<StructureBase*>(zone)}) {
        game.unselectAll(game.selectedList);
        game.selectedList.clear();
        game.selectedList.insert(s->getObjectID());
        s->setSelected(true);
        game.selectionChanged();
        game.pInterface->updateObjectInterface();
        auto* panel = dynamic_cast<DefaultStructureInterface*>(game.pInterface->pObjectContainer);
        require(panel != nullptr, "captured: no owner panel for a captured structure");
        panel->update();
        require(panel->getCapturedText() == "Captured from Harkonnen" && panel->capturedLabel.isVisible()
                    && !panel->destroyButton.isVisible() && !panel->sellButton.isVisible(),
                "captured: the panel shows '" + panel->getCapturedText() + "' or offers Destroy/Sell");
    }
    game.unselectAll(game.selectedList);
    game.selectedList.clear();
    game.selectionChanged();

    // Every removal path, from the captor and from the builder (another peer's player): refused.
    const std::vector<Uint32> bulldozeZone{static_cast<Uint32>(zone->getLocation().x),
        static_cast<Uint32>(zone->getLocation().y), static_cast<Uint32>(DuneCity::CityTool_Bulldoze)};
    for(const Uint8 player : {me, builder}) {
        Command(player, CMD_STRUCTURE_DEMOLISH, trapID).executeCommand();
        Command(player, CMD_STRUCTURE_SELL, trapID).executeCommand();
        Command(player, CMD_STRUCTURE_DEMOLISH, zoneID).executeCommand();
        Command(player, CMD_ZONE_DEMOLISH, zoneID).executeCommand();
        Command(player, CMD_CITY_TOOL, bulldozeZone[0], bulldozeZone[1], bulldozeZone[2]).executeCommand();
    }
    BulldozeTool::Plan plan;
    BulldozeTool::plan(*f.own, 15, 25, 45, 35, plan);
    require(plan.targets.empty(), "captured: the Bulldoze sweep plans to remove a captured structure");
    f.run(1);
    require(f.alive(trapID) && f.alive(zoneID) && trap->getOwner() == f.own && zone->getOwner() == f.own,
            "captured: a removal command took a captured structure down");

    // The builder retakes its Wind Trap: the state ends, and it may remove it again.
    trap->setHealth(trap->getMaxHealth() / 5);
    auto* back = f.unit(f.enemy, Unit_Soldier, trapAt.x - 1, trapAt.y);
    Command(builder, CMD_INFANTRY_CAPTURE, back->getObjectID(), trapID).executeCommand();
    require(f.runUntil(40, [&] { return structureAt(trapAt, f.enemy) != nullptr; }),
            "captured: the builder did not retake its Wind Trap");
    StructureBase* retaken = structureAt(trapAt, f.enemy);
    require(!retaken->isCaptured() && retaken->getOriginalHouseID() == f.enemy->getHouseID()
                && retaken->mayBeRemovedBy(f.enemy) && !retaken->mayBeRemovedBy(f.own),
            "captured: the builder's recapture did not end the captured state");
    const Uint32 retakenID = retaken->getObjectID();
    Command(builder, CMD_STRUCTURE_DEMOLISH, retakenID).executeCommand();
    f.run(1);
    require(!f.alive(retakenID), "captured: the builder could not demolish its retaken Wind Trap");
    record("captured", size + " infantry-captured Wind Trap and garrison-captured zone: 'Captured from Harkonnen', no"
           " Destroy/Sell, 5 removal commands x 2 players and a sweep refused; builder recapture clears");
}

} // namespace BulldozeToolProbe

int runBulldozeToolProbe() {
    using namespace BulldozeToolProbe;
    try {
        const char* outEnv = std::getenv("BULLDOZE_TOOL_OUT");
        const char* sizeEnv = std::getenv("BULLDOZE_TOOL_SIZE");
        require(outEnv != nullptr && sizeEnv != nullptr, "Missing BULLDOZE_TOOL_OUT or BULLDOZE_TOOL_SIZE");
        gOut = outEnv;
        const std::string size = std::to_string(getRendererWidth()) + "x" + std::to_string(getRendererHeight());
        require(size == sizeEnv, "the game runs at " + size + ", not the requested " + sizeEnv);
        require(ModManager::instance().setActiveMod("dunecity"), "Missing the dunecity mod");
        settings.general.playerName = "Bulldoze tester";
        gModOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        checkTool(size);
        checkBlockedExit(size);
        checkCaptured(size);
        SDL_Log("BULLDOZE_TOOL_PROBE_PASS: %s sidebar, sweep, click, cancel, blocked exit, road authority and captured",
                size.c_str());
    } catch(const std::exception& error) {
        SDL_Log("BULLDOZE_TOOL_PROBE_EXCEPTION: %s", error.what());
        currentGame = nullptr;
    }
    return -1;
}
