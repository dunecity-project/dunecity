// The Palace panel's READY button, clicked as the player clicks it (run-palace-ready-click-probe.py).
//
// Stefan, 2026-11-29: "the deploy button on freeman worms does not work. it has obviously never been
// tested". The older palace-worm probe pressed the button object directly; here every click is a real
// SDL mouse press and release at the button's place on the sidebar, through Game::doInput, so the panel
// layout, the interface's routing and the command all take part.
//
// 64x64 map: rock in the west (x 0-23) where the Palace stands at 10,30, sand in the east.
//
//  - Fremen (human): READY calls the worm, the charge restarts, the button goes;
//  - a second charged Fremen Palace while the house's worm is out: when the rules refuse it the button
//    is disabled and says WORM OUT, not READY, and its click sends nothing; when they allow it, it
//    says READY and the click calls the worm (the label and the enabled state are one choice);
//  - spectating an AI Fremen house: the charged button says SPECTATING and the click sends nothing;
//  - Atreides warriors, Ordos saboteur, Fremen warriors with the worm rule off: READY fires them;
//  - Harkonnen Death Hand: READY opens the target cursor, a map click launches the missile;
//  - QuantBot: a charged Fremen, Ordos and Harkonnen Palace is fired by the AI itself.
#include <Game.h>
#include <GameInterface.h>
#include <ScreenBorder.h>
#include <GUI/HBox.h>
#include <GUI/VBox.h>
#include <GUI/ObjectInterfaces/PalaceInterface.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <Command.h>
#include <Bullet.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <structures/Palace.h>
#include <units/SandWorm.h>
#include <units/UnitBase.h>
#include <cstdlib>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

namespace PalaceReadyClickProbe {

inline void require(bool ok, const std::string& why) {
    if(!ok) throw std::runtime_error("PALACE_READY_PROBE_FAIL: " + why);
}

struct Fixture {
    std::unique_ptr<Game> game;
    House* owner = nullptr;
    House* enemy = nullptr;
    Palace* palace = nullptr;
    std::string label;

    /// OWNERCLASS plays HOUSE against a second house; SPECTATE makes every house an AI and the local
    /// player an observer.
    Fixture(const std::string& ownerClass, HOUSETYPE house, const std::string& caseName, bool wormRule = true,
            bool spectate = false)
        : label(caseName) {
        std::ostringstream map;
        map << "[BASIC]\nVersion=2\nTechLevel=8\n[MAP]\nSizeX=64\nSizeY=64\n";
        for(int y = 0; y < 64; ++y) {
            map << std::setw(3) << std::setfill('0') << y << '=';
            for(int x = 0; x < 64; ++x) map << (x < 24 ? '%' : '-');
            map << '\n';
        }
        map << "[Player1]\nCredits=0\nBrain=Team1\n[Player2]\nCredits=0\nBrain=Team2\n";
        const bool humanOwner = ownerClass == "HumanPlayer";
        settings.general.playerName = humanOwner ? "Owner" : "Enemy";
        settings.gameOptions.fremenPalaceWorm = wormRule;
        game = std::make_unique<Game>();
        currentGame = game.get();
        GameInitSettings init("palace-ready.ini", map.str(), false, settings.gameOptions);
        init.randomSeed = 29;
        init.setLocalSpectator(spectate);
        const HOUSETYPE enemyHouse = house == HOUSE_HARKONNEN ? HOUSE_ATREIDES : HOUSE_HARKONNEN;
        GameInitSettings::HouseInfo own(house, 1);
        own.addPlayerInfo({"Owner", ownerClass});
        init.addHouseInfo(own);
        GameInitSettings::HouseInfo foe(enemyHouse, 2);
        // A human enemy stands still (a local game makes the last HumanPlayer the local one, so the
        // owner is made local below); a spectated game has no human at all.
        foe.addPlayerInfo({"Enemy", spectate ? "qBotHard" : "HumanPlayer"});
        init.addHouseInfo(foe);
        game->initGame(init);
        game->initializeGameLoop();
        owner = game->getHouse(house);
        enemy = game->getHouse(enemyHouse);
        require(owner != nullptr && enemy != nullptr, label + ": fixture houses missing");
        require(owner->isAI() == !humanOwner, label + ": the owner is not the requested kind of player");
        require(game->isObserving() == spectate, label + ": spectating did not reach the match");
        if(humanOwner) {
            for(const auto& player : owner->getPlayerList())
                if(auto* human = dynamic_cast<HumanPlayer*>(player.get())) { pLocalHouse = owner; pLocalPlayer = human; }
            require(pLocalHouse == owner && pLocalPlayer != nullptr, label + ": the owner is not the local player");
        }
        palace = static_cast<Palace*>(owner->placeStructure(NONE_ID, Structure_Palace, 10, 30, true, true));
        require(palace != nullptr, label + ": cannot place the Palace");
        SDL_Log("PALACE_READY_CASE_BEGIN: %s", label.c_str());
    }

    ~Fixture() {
        game.reset();
        currentGame = nullptr;
        pLocalHouse = nullptr;
        pLocalPlayer = nullptr;
    }

    void run(int milliseconds) {
        for(int i = 0; i < MILLI2CYCLES(milliseconds); ++i) game->updateGameState();
    }

    int count(House* house, int itemID) const {
        int n = 0;
        for(const auto* u : unitList) if(u->getOwner() == house && u->getItemID() == itemID) ++n;
        return n;
    }
};

int queued(Game& game, CMDTYPE type) {
    int n = 0;
    for(const auto& [cycle, slot] : game.cmdManager.timeslot)
        for(const auto& command : slot) if(command.getCommandID() == type) ++n;
    return n;
}

/// A real left (or right) click at screen X,Y: SDL events through Game::doInput.
void clickScreen(Game& game, int x, int y, Uint8 button = SDL_BUTTON_LEFT) {
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_Event event{};
    event.type = SDL_MOUSEMOTION;
    event.motion.x = x;
    event.motion.y = y;
    require(SDL_PushEvent(&event) == 1, "the mouse motion was rejected");
    event = SDL_Event{};
    event.type = SDL_MOUSEBUTTONDOWN;
    event.button.button = button;
    event.button.x = x;
    event.button.y = y;
    event.button.clicks = 1;
    require(SDL_PushEvent(&event) == 1, "the mouse press was rejected");
    event.type = SDL_MOUSEBUTTONUP;
    require(SDL_PushEvent(&event) == 1, "the mouse release was rejected");
    game.doInput();
}

/// A real click on TILE of the map view.
void clickMap(Fixture& f, Coord tile, Uint8 button = SDL_BUTTON_LEFT) {
    currentGameMap->viewMap(f.owner->getHouseID(), tile, 6);
    screenborder->setNewScreenCenter(Coord(tile.x * TILESIZE + TILESIZE / 2, tile.y * TILESIZE + TILESIZE / 2));
    const int x = screenborder->world2screenX(tile.x * TILESIZE + TILESIZE / 2);
    const int y = screenborder->world2screenY(tile.y * TILESIZE + TILESIZE / 2);
    require(screenborder->isScreenCoordInsideMap(x, y), f.label + ": the click point is outside the map view");
    clickScreen(*f.game, x, y, button);
}

/// Where WIDGET is drawn on the screen: its offsets through every container up to the interface window.
Point screenPosition(Widget& widget) {
    Point position(0, 0);
    for(Widget* child = &widget; child->getParent() != nullptr; child = child->getParent()) {
        Widget* parent = child->getParent();
        Point step;
        if(auto* s = dynamic_cast<StaticContainer*>(parent)) step = s->getWidgetPosition(child);
        else if(auto* v = dynamic_cast<VBox*>(parent)) step = v->getWidgetPosition(child);
        else if(auto* h = dynamic_cast<HBox*>(parent)) step = h->getWidgetPosition(child);
        else if(auto* w = dynamic_cast<Window*>(parent)) step = w->getPosition();
        else require(false, "the Palace button sits in an unexpected container");
        position = position + step;
    }
    return position;
}

/// The Palace panel the player sees after a real click on the Palace.
PalaceInterface* selectPalace(Fixture& f, Palace* palace) {
    Game& game = *f.game;
    game.unselectAll(game.selectedList);
    game.selectedList.clear();
    game.setCursorMode(Game::CursorMode_Normal);
    clickMap(f, palace->getLocation() + Coord(1, 1));
    require(game.selectedList.size() == 1 && game.selectedList.count(palace->getObjectID()) == 1,
            f.label + ": a click on the Palace did not select it");
    game.pInterface->updateObjectInterface();
    auto* panel = dynamic_cast<PalaceInterface*>(game.pInterface->pObjectContainer);
    require(panel != nullptr, f.label + ": selecting the Palace did not open the Palace panel");
    game.drawScreen(); // lays the sidebar out as the player sees it
    require(panel->update(), f.label + ": the Palace panel closed");
    return panel;
}

/// A real click on the middle of the panel's weapon button where it is drawn.
void clickWeaponButton(Fixture& f, PalaceInterface* panel) {
    PictureButton& button = panel->weaponSelectButton;
    require(button.getSize().x > 0 && button.getSize().y > 0, f.label + ": the weapon button has no size");
    const Point at = screenPosition(button);
    const int x = at.x + button.getSize().x / 2;
    const int y = at.y + button.getSize().y / 2;
    require(x >= getRendererWidth() - SIDEBARWIDTH && x < getRendererWidth() && y >= 0 && y < getRendererHeight(),
            f.label + ": the weapon button is not on the sidebar (" + std::to_string(x) + "," + std::to_string(y) + ")");
    clickScreen(*f.game, x, y);
}

/// The panel of a charged PALACE: shown, and READY when it can be pressed.
PalaceInterface* chargedPanel(Fixture& f, Palace* palace) {
    palace->specialWeaponTimer = 0;
    auto* panel = selectPalace(f, palace);
    require(panel->weaponSelectButton.isVisible(), f.label + ": the charged Palace shows no weapon button");
    return panel;
}

SDL_Texture* shown(PalaceInterface* panel) { return panel->weaponSelectButton.pUnpressedTexture.get(); }

/// After the weapon fired: the charge restarted and the button went.
void requireRecharging(Fixture& f, Palace* palace, PalaceInterface* panel, Uint32 firedAtCycle) {
    require(!palace->isSpecialWeaponReady(), f.label + ": the Palace kept its charge");
    const int elapsed = static_cast<int>(f.game->getGameCycleCount() - firedAtCycle);
    require(palace->specialWeaponTimer >= palace->getMaxSpecialWeaponTimer() - elapsed - 1,
            f.label + ": the charge did not restart in full (" + std::to_string(palace->specialWeaponTimer) + " of "
            + std::to_string(palace->getMaxSpecialWeaponTimer()) + ")");
    require(panel->update() && !panel->weaponSelectButton.isVisible(), f.label + ": the button is still shown after use");
}

/// Clicks READY on the charged Palace; returns the cycle the command was queued at.
Uint32 clickReady(Fixture& f, Palace* palace, PalaceInterface*& panel) {
    panel = chargedPanel(f, palace);
    require(panel->weaponSelectButton.isEnabled() && shown(panel) == panel->readyLabel_.get(),
            f.label + ": the charged button is not an enabled READY");
    const int before = queued(*f.game, CMD_PALACE_SPECIALWEAPON);
    const Uint32 cycle = f.game->getGameCycleCount();
    clickWeaponButton(f, panel);
    require(queued(*f.game, CMD_PALACE_SPECIALWEAPON) == before + 1, f.label + ": the click on READY sent no command");
    for(int i = 0; i < MILLI2CYCLES(3000) && palace->isSpecialWeaponReady(); ++i) f.game->updateGameState();
    return cycle;
}

inline void humanWorm() {
    Fixture f("HumanPlayer", HOUSE_FREMEN, "human-fremen-worm");
    f.run(1000);
    PalaceInterface* panel = nullptr;
    const Uint32 cycle = clickReady(f, f.palace, panel);
    Sandworm* worm = Palace::findPalaceWorm(f.owner);
    require(worm != nullptr && worm->getOwner() == f.owner && worm->isPalaceWorm(), f.label + ": READY called no Fremen worm");
    requireRecharging(f, f.palace, panel, cycle);
    SDL_Log("PALACE_READY_CASE: %s READY click -> worm %u at %d,%d, charge restarted (%d cycles)", f.label.c_str(),
            worm->getObjectID(), worm->getLocation().x, worm->getLocation().y, f.palace->specialWeaponTimer);
}

/// A second charged Palace while the first one's worm is out.
inline void humanSecondPalace() {
    Fixture f("HumanPlayer", HOUSE_FREMEN, "human-fremen-second-palace");
    auto* second = static_cast<Palace*>(f.owner->placeStructure(NONE_ID, Structure_Palace, 10, 20, true, true));
    require(second != nullptr, f.label + ": cannot place the second Palace");
    f.run(1000);
    PalaceInterface* panel = nullptr;
    clickReady(f, f.palace, panel);
    require(Palace::findPalaceWorm(f.owner) != nullptr, f.label + ": the first Palace called no worm");
    const int worms = f.count(f.owner, Unit_Sandworm);
    panel = chargedPanel(f, second);
    const int before = queued(*f.game, CMD_PALACE_SPECIALWEAPON);
    if(!panel->weaponSelectButton.isEnabled()) {
        require(shown(panel) == panel->wormOutLabel_.get(), f.label + ": the disabled button does not say WORM OUT");
        clickWeaponButton(f, panel);
        require(queued(*f.game, CMD_PALACE_SPECIALWEAPON) == before, f.label + ": the disabled button sent a command");
        f.run(1000);
        require(second->isSpecialWeaponReady() && f.count(f.owner, Unit_Sandworm) == worms,
                f.label + ": the refused Palace used its charge or called a worm");
        SDL_Log("PALACE_READY_CASE: %s worm out: second Palace says WORM OUT, its click sends nothing", f.label.c_str());
    } else {
        require(shown(panel) == panel->readyLabel_.get(), f.label + ": the enabled button does not say READY");
        const Uint32 cycle = f.game->getGameCycleCount();
        clickWeaponButton(f, panel);
        require(queued(*f.game, CMD_PALACE_SPECIALWEAPON) == before + 1, f.label + ": the second READY sent no command");
        for(int i = 0; i < MILLI2CYCLES(3000) && second->isSpecialWeaponReady(); ++i) f.game->updateGameState();
        require(f.count(f.owner, Unit_Sandworm) == worms + 1, f.label + ": the second READY called no worm");
        requireRecharging(f, second, panel, cycle);
        SDL_Log("PALACE_READY_CASE: %s worm out: second Palace says READY and its click called a second worm", f.label.c_str());
    }
}

/// An observer watching an AI Fremen house: the charged button is not READY and does nothing.
inline void spectating() {
    Fixture f("qBotHard", HOUSE_FREMEN, "spectating-fremen", true, true);
    auto* panel = chargedPanel(f, f.palace);
    require(!panel->weaponSelectButton.isEnabled() && shown(panel) == panel->spectatingLabel_.get(),
            f.label + ": a spectator's charged button does not say SPECTATING");
    const int before = queued(*f.game, CMD_PALACE_SPECIALWEAPON);
    clickWeaponButton(f, panel);
    require(queued(*f.game, CMD_PALACE_SPECIALWEAPON) == before && f.game->currentCursorMode == Game::CursorMode_Normal,
            f.label + ": the spectator's click sent a command or opened a cursor");
    SDL_Log("PALACE_READY_CASE: %s charged AI Palace says SPECTATING, the click sends nothing", f.label.c_str());
}

/// READY on a Palace that summons ITEM (warriors or saboteur) without a target.
inline void humanSummons(HOUSETYPE house, bool wormRule, int itemID, const std::string& name) {
    Fixture f("HumanPlayer", house, "human-" + name, wormRule);
    f.run(1000);
    const int before = f.count(f.owner, itemID);
    PalaceInterface* panel = nullptr;
    const Uint32 cycle = clickReady(f, f.palace, panel);
    const int after = f.count(f.owner, itemID);
    require(after > before && Palace::findPalaceWorm(f.owner) == nullptr, f.label + ": READY did not call the " + name);
    requireRecharging(f, f.palace, panel, cycle);
    SDL_Log("PALACE_READY_CASE: %s READY click -> %d %s, charge restarted", f.label.c_str(), after - before, name.c_str());
}

/// READY on the Harkonnen Palace opens the target cursor; a map click launches the Death Hand.
inline void humanDeathHand() {
    Fixture f("HumanPlayer", HOUSE_HARKONNEN, "human-death-hand");
    const auto* target = f.enemy->placeStructure(NONE_ID, Structure_WindTrap, 4, 4, true, true);
    require(target != nullptr, f.label + ": cannot place the target");
    f.run(1000);
    auto* panel = chargedPanel(f, f.palace);
    require(panel->weaponSelectButton.isEnabled() && shown(panel) == panel->readyLabel_.get(),
            f.label + ": the charged Death Hand is not an enabled READY");
    clickWeaponButton(f, panel);
    require(f.game->currentCursorMode == Game::CursorMode_Attack, f.label + ": READY did not open the target cursor");
    const int before = queued(*f.game, CMD_PALACE_DEATHHAND);
    const int bullets = static_cast<int>(bulletList.size());
    const Uint32 cycle = f.game->getGameCycleCount();
    clickMap(f, target->getLocation());
    require(queued(*f.game, CMD_PALACE_DEATHHAND) == before + 1, f.label + ": the target click sent no Death Hand");
    for(int i = 0; i < MILLI2CYCLES(3000) && f.palace->isSpecialWeaponReady(); ++i) f.game->updateGameState();
    require(static_cast<int>(bulletList.size()) > bullets, f.label + ": no missile was launched");
    panel->update();
    requireRecharging(f, f.palace, panel, cycle);
    SDL_Log("PALACE_READY_CASE: %s READY -> target cursor -> click on the Windtrap: missile launched, charge restarted",
            f.label.c_str());
}

/// QuantBot fires its own charged Palace.
inline void quantBotFires(HOUSETYPE house, const std::string& name) {
    Fixture f("qBotHard", house, "quantbot-" + name);
    require(f.enemy->placeStructure(NONE_ID, Structure_WindTrap, 4, 4, true, true) != nullptr, f.label + ": cannot place the target");
    f.run(1000);
    const int worms = f.count(f.owner, Unit_Sandworm), saboteurs = f.count(f.owner, Unit_Saboteur);
    const int bullets = static_cast<int>(bulletList.size());
    f.palace->specialWeaponTimer = 0;
    Uint32 firedAt = 0;
    for(int i = 0; i < MILLI2CYCLES(60000) && f.palace->isSpecialWeaponReady(); ++i) {
        firedAt = f.game->getGameCycleCount();
        f.game->updateGameState();
    }
    require(!f.palace->isSpecialWeaponReady(), f.label + ": QuantBot did not fire its charged Palace within 60 s");
    const int elapsed = static_cast<int>(f.game->getGameCycleCount() - firedAt);
    require(f.palace->specialWeaponTimer >= f.palace->getMaxSpecialWeaponTimer() - elapsed - 1, f.label + ": the charge did not restart");
    const bool effect = house == HOUSE_FREMEN ? f.count(f.owner, Unit_Sandworm) > worms
        : house == HOUSE_ORDOS ? f.count(f.owner, Unit_Saboteur) > saboteurs
        : static_cast<int>(bulletList.size()) > bullets;
    require(effect, f.label + ": QuantBot's Palace fired without its " + name);
    SDL_Log("PALACE_READY_CASE: %s QuantBot fired its Palace: %s, charge restarted", f.label.c_str(), name.c_str());
}

} // namespace PalaceReadyClickProbe

int runPalaceReadyClickProbe() {
    using namespace PalaceReadyClickProbe;
    const std::string mod = std::getenv("PALACE_READY_PROBE_MOD");
    require(ModManager::instance().setActiveMod(mod), "missing fixture mod " + mod);
    humanWorm();
    humanSecondPalace();
    spectating();
    humanSummons(HOUSE_ATREIDES, true, Unit_Trooper, "Atreides warriors");
    humanSummons(HOUSE_FREMEN, false, Unit_Trooper, "Fremen warriors (worm rule off)");
    humanSummons(HOUSE_ORDOS, true, Unit_Saboteur, "Ordos saboteur");
    humanDeathHand();
    quantBotFires(HOUSE_FREMEN, "worm");
    quantBotFires(HOUSE_ORDOS, "saboteur");
    quantBotFires(HOUSE_HARKONNEN, "missile");
    SDL_Log("PALACE_READY_PROBE_PASS: mod=%s READY clicks for the Fremen worm (one and a second Palace), spectating, "
            "Atreides and Fremen warriors, Ordos saboteur, Harkonnen Death Hand; QuantBot fires the worm, saboteur and missile",
            mod.c_str());
    return -1;
}
