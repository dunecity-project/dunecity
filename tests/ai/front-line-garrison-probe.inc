// Private real-engine acceptance entry point, included only by run-front-line-garrison-probe.py.
// Fixture construction changes terrain at the placed lots and deployment tiles, not the bundled map
// text. Every AI order, purchase, delivery, entry and release below comes from updateGameState().
#include <Game.h>
#include <globals.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <ScreenBorder.h>
#include <FileClasses/LoadSavePNG.h>
#include <misc/draw_util.h>
#include <mod/ModManager.h>
#include <players/QuantBot.h>
#include <players/HumanPlayer.h>
#include <players/QuantBotConfig.h>
#include <structures/BuilderBase.h>
#include <structures/ZoneStructure.h>
#include <units/UnitBase.h>
#include <dunecity/CitySimulation.h>
#include <dunecity/InfantrySquadPolicy.h>
#include <dunecity/ZoneFrontPolicy.h>
#include <dunecity/ZoneGarrisonPolicy.h>
#include <sand.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace FrontLineGarrisonProbe {
// Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
// Fixture lots are density 3 unless a case declares another density, so a full lot holds three;
// expectations read each lot's live capacity, which addZone checks against this independent rule.
constexpr int lotDensity = 3;
constexpr int densityCapacity(int density) { return std::clamp(density, 0, 3); }
SettingsClass::GameOptionsClass modOptions;
std::string outputDirectory;

void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("FRONT_LINE_GARRISON_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

void clearSwitches() {
    auto& f = getQuantBotConfig().force;
    f.zoneGarrison = f.zoneCaptureRaid = f.zoneCaptureLevy = false;
    f.zoneGarrisonReinforce = f.zoneFrontGarrison = f.zoneCaptureChain = false;
    f.squadOrders = f.infantryLanes = f.infantryInMix = false;
    f.garrisonHold = false;
}

struct Layout {
    std::vector<Coord> front, rear, enemy;
};

Layout east() {
    Layout layout;
    for(int y = 3; y <= 27; y += 4) {
        layout.front.emplace_back(24, y);
        layout.rear.emplace_back(18, y);
        layout.enemy.emplace_back(44, y);
    }
    return layout;
}

Layout west() {
    auto layout = east();
    for(auto& p : layout.front) p.x = 26;
    for(auto& p : layout.rear) p.x = 32;
    for(auto& p : layout.enemy) p.x = 6;
    return layout;
}

Layout diagonal() {
    Layout layout;
    for(int i = 0; i < 5; ++i) {
        layout.front.emplace_back(10 + 3 * i, 18 - 3 * i);
        layout.rear.emplace_back(6 + 3 * i, 14 - 3 * i);
        layout.enemy.emplace_back(20 + 3 * i, 28 - 3 * i);
    }
    return layout;
}

Layout concave() {
    auto layout = east();
    for(size_t i = 0; i < layout.front.size(); ++i) {
        layout.front[i].x = i >= 2 && i <= 4 ? 16 : 22;
        layout.rear[i].x = layout.front[i].x - 6;
    }
    return layout;
}

Layout clusters() {
    Layout layout;
    for(int i = 0; i < 3; ++i) {
        layout.front.emplace_back(14, 3 + 4 * i);
        layout.rear.emplace_back(10, 3 + 4 * i);
        layout.enemy.emplace_back(22, 3 + 4 * i);
        layout.front.emplace_back(38, 19 + 4 * i);
        layout.rear.emplace_back(34, 19 + 4 * i);
        layout.enemy.emplace_back(46, 19 + 4 * i);
    }
    return layout;
}

struct Fixture {
    std::unique_ptr<Game> game;
    House* own = nullptr;
    House* enemy = nullptr;
    QuantBot* bot = nullptr;
    std::string name;
    std::vector<Uint32> fronts, rears;
    struct Protected { Uint32 id, target; };
    std::vector<Protected> fighting;
    int passedCombatSamples = 0;

    Fixture(std::string label, bool option = false, bool configuredFront = true, bool fog = false,
            bool humanShared = false) : name(std::move(label)) {
        clearSwitches();
        getQuantBotConfig().force.zoneFrontGarrison = configuredFront;
        getQuantBotConfig().force.squadOrders = name == "shortage_squads"
            || name == "capture_reserve" || name == "capture_reserve_hold";
        getQuantBotConfig().force.garrisonHold = name == "capture_reserve_hold";
        auto rules = modOptions;
        rules.garrisoningAndCapturing = option || configuredFront;
        rules.fogOfWar = fog;
        rules.startWithExploredMap = !fog;
        rules.concreteRequired = false;
        rules.immortalHumanPlayer = false;
        std::ifstream source(FRONT_LINE_GARRISON_MAP_PATH);
        require(source.is_open(), name + ": bundled Habbanya-Autumn map missing");
        const std::string text((std::istreambuf_iterator<char>(source)), {});
        GameInitSettings init("2P - 51x31 - 1v1 - Habbanya-Autumn.ini", text, humanShared, rules);
        init.randomSeed = 20261128;
        GameInitSettings::HouseInfo ai(HOUSE_HARKONNEN, 1);
        ai.addPlayerInfo({"Frontline QuantBot", "qBotBrutal"});
        if(humanShared) ai.addPlayerInfo({"Frontline coplayer", HUMANPLAYERCLASS});
        init.addHouseInfo(ai);
        GameInitSettings::HouseInfo observer(HOUSE_ATREIDES, 2);
        observer.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
        init.addHouseInfo(observer);
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true; // A private fixture, not a scored or published match.
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        own = game->getHouse(HOUSE_HARKONNEN);
        enemy = game->getHouse(HOUSE_ATREIDES);
        require(own && enemy && game->isCitySimEnabled(), name + ": real city houses missing");
        // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
        // These synthetic front trials hold each lot's declared density, as the unit garrison fixture
        // does: city effects (zone growth/decline and the tax budget) stay off, so neither a
        // vacated lot nor city funding (repairs, extra troops) changes a trial's premise.
        game->getCitySimulation()->setCityEffectsEnabled(false);
        require(pLocalHouse == enemy, name + ": the local viewer is not the enemy observer");
        for(const auto& player : own->getPlayerList())
            if(auto* candidate = dynamic_cast<QuantBot*>(player.get())) bot = candidate;
        require(bot && bot->getRole() == AIRole::Both, name + ": normal QuantBot Both controller missing");
        require(bot->wantsGarrisonTactic(false) == (option || configuredFront)
                    && ZoneStructure::garrisonsEnabled() == (option || configuredFront),
                name + ": effective match permission differs from the requested arm");
        const bool hasHuman = std::any_of(own->getPlayerList().begin(), own->getPlayerList().end(), [](const auto& player) {
            return dynamic_cast<const HumanPlayer*>(player.get()) != nullptr;
        });
        require(hasHuman == humanShared, name + ": shared-human controller roster is not real");
        // No new city funding in the geometry arms; the map's original MCVs and worms remain real.
        own->startingCredits = 0;
        own->storedCredits = 0;
        own->cityCredits = 0;
        own->enforceCreditCeiling();
    }

    ~Fixture() {
        game.reset();
        currentGame = nullptr;
    }

    UnitBase* unit(Uint32 id) const {
        return dynamic_cast<UnitBase*>(game->getObjectManager().getObject(id));
    }

    ZoneStructure* zone(Uint32 id) const {
        auto* result = dynamic_cast<ZoneStructure*>(game->getObjectManager().getObject(id));
        require(result != nullptr, name + ": a fixture zone disappeared");
        return result;
    }

    StructureBase* place(House* house, Uint32 item, Coord at, bool visible = true) {
        const Coord size = getStructureSize(item);
        for(int y = at.y; y < at.y + size.y; ++y) for(int x = at.x; x < at.x + size.x; ++x) {
            require(currentGameMap->tileExists(x, y) && !currentGameMap->getTile(x, y)->hasAGroundObject(),
                    name + ": occupied or out-of-map fixture footprint");
            currentGameMap->getTile(x, y)->setType(Terrain_Rock);
        }
        auto* result = house->placeStructure(NONE_ID, item, at.x, at.y, true, true);
        require(result != nullptr, name + ": real structure placement failed");
        if(visible) result->setVisible(VIS_ALL, true);
        else {
            result->setVisible(VIS_ALL, false);
            result->setVisible(house->getTeamID(), true);
        }
        return result;
    }

    Uint32 addZone(House* house, Coord at, int item = Structure_ZoneResidential, int density = lotDensity) {
        auto* result = dynamic_cast<ZoneStructure*>(place(house, item, at));
        require(result != nullptr, name + ": real R/C/I placement failed");
        // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
        result->setStartingLevel(density);
        require(result->getGarrisonCapacity() == densityCapacity(density),
                name + ": the fixture lot's live capacity does not follow its density");
        // Keep an actual walkable ring even where the bundled map has a shoreline or mountain.
        for(int y = at.y - 1; y <= at.y + 2; ++y) for(int x = at.x - 1; x <= at.x + 2; ++x)
            if(currentGameMap->tileExists(x, y) && !currentGameMap->getTile(x, y)->hasAGroundObject())
                currentGameMap->getTile(x, y)->setType(Terrain_Rock);
        return result->getObjectID();
    }

    UnitBase* spawn(House* house, Uint32 item, Coord near) {
        Coord spot = Coord::Invalid();
        for(int radius = 0; radius <= 8 && spot.isInvalid(); ++radius)
            for(int dy = -radius; dy <= radius && spot.isInvalid(); ++dy)
                for(int dx = -radius; dx <= radius && spot.isInvalid(); ++dx) {
                    const Coord at = near + Coord(dx, dy);
                    if(!currentGameMap->tileExists(at)) continue;
                    auto* tile = currentGameMap->getTile(at);
                    if(tile->hasANonInfantryGroundObject() || !tile->infantryNotFull()) continue;
                    if(item != Unit_Trooper && item != Unit_Soldier && tile->hasAGroundObject()) continue;
                    tile->setType(Terrain_Rock);
                    spot = at;
                }
        require(spot.isValid(), name + ": no real deployment tile");
        auto* result = house->createUnit(item, true);
        require(result != nullptr, name + ": infantry creation failed");
        result->deploy(spot);
        result->setVisible(VIS_ALL, true);
        return result;
    }

    void layOut(const Layout& layout, bool soldiers = true) {
        const std::array<int, 3> kinds{Structure_ZoneResidential, Structure_ZoneCommercial, Structure_ZoneIndustrial};
        for(size_t i = 0; i < layout.front.size(); ++i) {
            fronts.push_back(addZone(own, layout.front[i], kinds[i % kinds.size()]));
            rears.push_back(addZone(own, layout.rear[i], kinds[(i + 1) % kinds.size()]));
        }
        for(const Coord& at : layout.enemy) place(enemy, Structure_WindTrap, at);
        for(size_t i = 0; i < layout.front.size(); ++i) {
            const Coord at = layout.front[i];
            const Coord foe = layout.enemy[i];
            const Coord away((at.x > foe.x) - (at.x < foe.x), (at.y > foe.y) - (at.y < foe.y));
            // Soldiers deliberately start closer. Troopers must be preferred over mere proximity.
            if(soldiers) spawn(own, Unit_Soldier, at + away);
            // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down
            // to 0": a Trooper for each of this front lot's live places.
            const Uint32 lot = fronts[fronts.size() - layout.front.size() + i];
            for(int n = 0, places = zone(lot)->getGarrisonCapacity(); n < places; ++n)
                spawn(own, Unit_Trooper, at + Coord(3 * away.x, 3 * away.y));
        }
    }

    // Independent inventory: actual owners, visibility and every owned lot, including captured lots.
    std::vector<Uint32> observedFront() const {
        using DuneCity::ZoneFront::Point;
        std::vector<const ZoneStructure*> owned;
        std::vector<const StructureBase*> hostile;
        for(const auto* building : structureList) {
            if(building->getHealth() <= 0) continue;
            if(building->getOwner() == own) {
                // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
                // Houses hold nobody: they are neither front lots nor a screen for the lots behind.
                if(const auto* lot = dynamic_cast<const ZoneStructure*>(building); lot && lot->getGarrisonCapacity() > 0)
                    owned.push_back(lot);
            } else if(building->getOwner()->getTeamID() != own->getTeamID() && building->isVisible(own->getTeamID())) {
                hostile.push_back(building);
            }
        }
        std::vector<Uint32> result;
        for(const auto* lot : owned) {
            const Coord p = lot->getLocation();
            const Point origin{p.x, p.y};
            const StructureBase* nearest = nullptr;
            int64_t distance = std::numeric_limits<int64_t>::max();
            for(const auto* candidate : hostile) {
                const Coord e = candidate->getLocation();
                const auto d = DuneCity::ZoneFront::distanceSquared(origin, {e.x, e.y});
                if(d < distance || (d == distance && nearest && candidate->getObjectID() < nearest->getObjectID())) {
                    nearest = candidate;
                    distance = d;
                }
            }
            if(!nearest) continue;
            const Coord e = nearest->getLocation();
            bool screened = false;
            for(const auto* other : owned) if(other != lot) {
                const Coord b = other->getLocation();
                if(DuneCity::ZoneFront::screened(origin, {e.x, e.y}, {b.x, b.y})) { screened = true; break; }
            }
            if(!screened) result.push_back(lot->getObjectID());
        }
        std::sort(result.begin(), result.end());
        return result;
    }
    bool inside(Uint32 man, Uint32 lot) const {
        const auto& occupants = zone(lot)->getGarrison();
        return std::find(occupants.begin(), occupants.end(), man) != occupants.end();
    }


    bool inside(Uint32 man, const std::vector<Uint32>& lots) const {
        for(const Uint32 id : lots) {
            const auto& occupants = zone(id)->getGarrison();
            if(std::find(occupants.begin(), occupants.end(), man) != occupants.end()) return true;
        }
        return false;
    }

    int occupied(const std::vector<Uint32>& lots) const {
        int n = 0;
        for(const Uint32 id : lots) n += zone(id)->getGarrisonHouse() == own && zone(id)->getGarrisonSize() > 0;
        return n;
    }

    int men(const std::vector<Uint32>& lots) const {
        int n = 0;
        for(const Uint32 id : lots) if(zone(id)->getGarrisonHouse() == own) n += zone(id)->getGarrisonSize();
        return n;
    }

    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    int places(const std::vector<Uint32>& lots) const {
        int n = 0;
        for(const Uint32 id : lots) n += zone(id)->getGarrisonCapacity();
        return n;
    }

    QuantBot::UnitRole role(const UnitBase* man) const {
        using R = QuantBot::UnitRole;
        return bot->unitRole(man, {R::BaseDefence, R::LiveDefence, R::Defence, R::Wave});
    }

    bool attacking(const UnitBase* man) const {
        const auto* target = man->getTarget();
        return man->getAttackMode() != CAPTURE && target && target->getHealth() > 0 && target->isActive()
            && target->getOwner()->getTeamID() != own->getTeamID()
            && (man->getAttackMode() == HUNT || man->wasForced() || man->isInWeaponRange(target));
    }

    void step(bool off = false, bool priority = true) {
        fighting.clear();
        for(const auto* man : unitList) if(man->getOwner() == own && man->isActive()
                && (man->getItemID() == Unit_Trooper || man->getItemID() == Unit_Soldier)) {
            const auto claim = role(man);
            if(claim != QuantBot::UnitRole::Free || attacking(man))
                fighting.push_back({man->getObjectID(), man->getTarget() ? man->getTarget()->getObjectID() : NONE_ID});
        }
        const Uint32 before = game->getGameCycleCount();
        game->updateGameState();
        require(game->getGameCycleCount() > before, name + ": real game cycle failed to advance");
        const bool emptyFront = occupied(fronts) < static_cast<int>(fronts.size());
        for(const Uint32 id : rears) if(priority && emptyFront)
            require(zone(id)->getGarrisonSize() == 0, name + ": a rear lot was funded while front remained empty");
        for(const auto* man : unitList) if(man->getOwner() == own && man->getHealth() > 0
                && (man->getItemID() == Unit_Trooper || man->getItemID() == Unit_Soldier)) {
            if(off) require(man->getAttackMode() != CAPTURE, name + ": OFF issued a real capture/garrison order");
            if(priority && emptyFront && man->getAttackMode() == CAPTURE && man->getTarget())
                require(std::find(rears.begin(), rears.end(), man->getTarget()->getObjectID()) == rears.end(),
                        name + ": a rear lot was ordered before an empty front lot");
        }
        if(off) for(const auto* building : structureList) if(const auto* lot = dynamic_cast<const ZoneStructure*>(building))
            require(lot->getGarrisonHouse() != own, name + ": OFF created a real garrison");
        for(const auto& previous : fighting) if(const auto* man = unit(previous.id)) {
            const auto* target = game->getObjectManager().getObject(previous.target);
            // A naturally ended fight may release a unit. A continuing live claim/contact may not.
            const bool continuing = role(man) != QuantBot::UnitRole::Free
                || (target && target->getHealth() > 0 && target->isActive());
            if(!continuing) continue;
            bool entered = false;
            for(const auto* building : structureList) if(const auto* lot = dynamic_cast<const ZoneStructure*>(building)) {
                const auto& occupants = lot->getGarrison();
                if(std::find(occupants.begin(), occupants.end(), previous.id) != occupants.end()) { entered = true; break; }
            }
            require(man->getAttackMode() != CAPTURE && !entered,
                    name + ": frontline controller stole a continuing attacking/defending unit");
            ++passedCombatSamples;
        }
    }

    void run(int seconds, bool off = false, bool priority = true) {
        const Uint32 stop = game->getGameCycleCount() + MILLI2CYCLES(seconds * 1000);
        while(game->getGameCycleCount() < stop) step(off, priority);
    }

    template<class Predicate> bool until(int seconds, Predicate done, bool priority = true) {
        const Uint32 stop = game->getGameCycleCount() + MILLI2CYCLES(seconds * 1000);
        while(game->getGameCycleCount() < stop && !done()) step(false, priority);
        return done();
    }

    void requireGeometry() const {
        auto expected = fronts;
        std::sort(expected.begin(), expected.end());
        require(observedFront() == expected, name + ": declared frontage differs from real placement/visibility geometry");
        require(fronts.size() > 4, name + ": no fixed-top-four regression is exercised");
    }

    void requireTrooperShare() const {
        using R = QuantBot::UnitRole;
        int eligible = 0, held = 0, combat = 0, reserved = 0;
        for(const auto* man : unitList) if(man->getOwner() == own && man->getItemID() == Unit_Trooper && man->getHealth() > 0) {
            if(inside(man->getObjectID(), fronts)) { ++eligible; ++held; continue; }
            bool rearGarrison = false;
            for(const auto* structure : structureList) {
                const auto* lot = dynamic_cast<const ZoneStructure*>(structure);
                if(!lot) continue;
                const auto& occupants = lot->getGarrison();
                if(std::find(occupants.begin(), occupants.end(), man->getObjectID()) != occupants.end()) {
                    rearGarrison = true;
                    break;
                }
            }
            if(rearGarrison) { ++eligible; continue; } // Hidden rear holders must not vanish from the denominator.
            if(role(man) != R::Free || attacking(man)) { ++combat; continue; }
            if(man->getHealth() * 2 < man->getMaxHealth()
               || bot->unitRole(man, {R::Human, R::Repair, R::Escort, R::ColonyGuard}) != R::Free) { ++reserved; continue; }
            if(man->isActive() && man->isRespondable()) ++eligible;
        }
        // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
        const int capacity = places(fronts);
        require(eligible > 0 && capacity >= eligible, name + ": no adequate-capacity eligible Trooper sample");
        require(held * 100 >= eligible * 80, name + ": fewer than 80% of eligible Troopers reached the front");
        SDL_Log("FRONT_LINE_GARRISON_MEASURE: name=%s front=%zu occupied=%d eligible=%d troopers_front=%d combat=%d reserved=%d capacity=%d",
                name.c_str(), fronts.size(), occupied(fronts), eligible, held, combat, reserved, capacity);
    }
};

void geometryPolicy() {
    using DuneCity::ZoneFront::screened;
    require(screened({0, 0}, {30, 0}, {12, 2}), "east inclusive corridor boundary");
    require(screened({30, 0}, {0, 0}, {18, -2}), "west inclusive corridor boundary");
    require(!screened({0, 0}, {30, 0}, {13, 0}), "separate clusters must not screen beyond twelve tiles");
    require(!screened({0, 0}, {30, 0}, {6, 3}), "another street must not screen the front");
    require(!screened({0, 0}, {30, 0}, {-1, 0}), "rearward zones must not screen the front");
    require(!screened({0, 0}, {6, 0}, {6, 0}), "an enemy-position blocker is not before the enemy");
    require(screened({0, 0}, {20, 20}, {6, 6}), "diagonal forward screen missing");
    require(!screened({0, 0}, {20, 20}, {9, 9}), "diagonal forward distance exceeded twelve tiles");
    require(!screened({0, 0}, {20, 20}, {0, 6}), "diagonal sideways corridor too wide");
    require(!screened({0, 0}, {0, 0}, {1, 0}), "unknown enemy direction fabricated a front");
}

int sandbagPixels(Fixture& f, Uint32 id, const std::string& filename) {
    require(pLocalHouse == f.enemy && f.zone(id)->getOwner() == f.own,
            "sandbags: not rendering an enemy-owned lot through the real opposing observer");
    const Coord at = f.zone(id)->getLocation();
    const auto* holder = f.zone(id)->getGarrisonHouse();
    const int slot = getHouseVisualHouse((holder ? holder : f.zone(id)->getOwner())->getHouseID());
    const SDL_Color body = getHouseColorSDL(slot, 3), highlight = getHouseColorSDL(slot, 0);
    currentZoomlevel = 1;
    screenborder->adjustScreenBorderToMapsize(currentGameMap->getSizeX(), currentGameMap->getSizeY());
    screenborder->setNewScreenCenter(Coord((at.x + 1) * TILESIZE, (at.y + 1) * TILESIZE));
    SDL_SetRenderTarget(renderer, screenTexture);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    f.game->drawScreen();
    auto image = renderReadSurface(renderer);
    SDL_SetRenderTarget(renderer, nullptr);
    require(image != nullptr, "sandbags: real renderer read-back failed");
    const int x0 = screenborder->world2screenX(at.x * TILESIZE);
    const int y0 = screenborder->world2screenY(at.y * TILESIZE);
    const int x1 = screenborder->world2screenX((at.x + 2) * TILESIZE);
    const int y1 = screenborder->world2screenY((at.y + 2) * TILESIZE);
    require(x0 >= 0 && y0 >= 0 && x1 <= image->w && y1 <= image->h,
            "sandbags: actual lot is outside the captured viewport");
    int pixels = 0;
    {
        sdl2::surface_lock lock{image.get()};
        const SDL_Color outline = getHouseColorSDL(slot, 7), tie = getHouseColorSDL(slot, 5);
        auto pixel = [&](int x, int y) {
            SDL_Color color{};
            SDL_GetRGBA(getPixel(image.get(), x, y), image->format, &color.r, &color.g, &color.b, &color.a);
            return color;
        };
        auto same = [](SDL_Color a, SDL_Color b) {
            return a.a == 255 && a.r == b.r && a.g == b.g && a.b == b.b;
        };
        // Check the real outer-course outline/highlight/tie pattern before counting its pixels;
        // generic house-coloured building pixels are not evidence of a garrison marker.
        const int bagL = std::max(5, (x1 - x0) / 7), bagS = std::max(3, (y1 - y0) / 10);
        const int count = (x1 - x0) / bagL;
        for(int i = 0; i < count; ++i) {
            if(i == count / 2) continue; // The native renderer leaves this firing slit.
            const int bx = x0 + i * bagL;
            if(!same(pixel(bx, y0), outline) || !same(pixel(bx + 1, y0 + 1), highlight)
                || !same(pixel(bx + bagL / 2, y0 + 1), tie)) continue;
            for(int y = y0; y < y0 + bagS - 1; ++y) for(int x = bx; x < bx + bagL; ++x) {
                const SDL_Color color = pixel(x, y);
                if(same(color, body) || same(color, highlight)) ++pixels;
            }
        }
    }
    require(SavePNG(image.get(), (outputDirectory + "/" + filename).c_str()) == 0,
            "sandbags: saving the real enemy-observer frame failed");
    return pixels;
}

void frontage(const std::string& name, const Layout& layout, bool option, bool configuredFront, bool picture = false) {
    Fixture f(name, option, configuredFront);
    f.layOut(layout);
    f.requireGeometry();
    const int emptyPixels = picture ? sandbagPixels(f, f.fronts.front(), "enemy-front-empty.png") : 0;
    const Uint32 start = f.game->getGameCycleCount();
    f.run(120);
    require(f.occupied(f.fronts) == static_cast<int>(f.fronts.size()), name + ": not every (>4) frontage lot was occupied within two minutes");
    require(f.occupied(f.fronts) * 100 >= static_cast<int>(f.fronts.size()) * 90, name + ": less than 90% frontage coverage");
    require(f.men(f.rears) == 0, name + ": rear garrisons consumed frontline infantry");
    require(f.game->getGameCycleCount() - start <= Uint32(MILLI2CYCLES(120000)), name + ": coverage deadline exceeded");
    f.requireTrooperShare();
    if(picture) {
        const int heldPixels = sandbagPixels(f, f.fronts.front(), "enemy-front-held.png");
        require(f.zone(f.fronts.front())->isVisible(f.enemy->getTeamID()) && heldPixels >= 16 && heldPixels > emptyPixels,
                "sandbags: the real enemy observer cannot see the occupied lot's sandbag pixels");
        SDL_Log("FRONT_LINE_GARRISON_VISIBILITY: enemy_observer=1 before=%d after=%d pass=1", emptyPixels, heldPixels);
    }
}

void off() {
    Fixture f("off", false, false);
    f.layOut(east());
    f.requireGeometry();
    f.run(120, true);
    require(f.men(f.fronts) == 0 && f.men(f.rears) == 0, "OFF garrison effect was nonzero");
}

void movement() {
    Fixture f("front_movement", true, false);
    auto layout = east();
    for(auto& p : layout.front) p.x = 18;
    for(auto& p : layout.rear) p.x = 12;
    f.layOut(layout, false);
    f.requireGeometry();
    f.run(120);
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    require(f.men(f.fronts) == f.places(f.fronts), "movement: original frontier never filled");
    std::vector<Uint32> originals;
    for(const Uint32 id : f.fronts) {
        const auto& ids = f.zone(id)->getGarrison();
        originals.insert(originals.end(), ids.begin(), ids.end());
    }
    const int lossesBeforeMove = f.own->getNumLostItems(Unit_Trooper);
    f.rears.insert(f.rears.end(), f.fronts.begin(), f.fronts.end());
    f.fronts.clear();
    for(const Coord& p : layout.front) f.fronts.push_back(f.addZone(f.own, {p.x + 6, p.y}));
    f.requireGeometry();
    // Old occupied lots are deliberately present at the start: evacuation itself is the assertion.
    f.run(120, false, false);
    require(f.men(f.rears) == 0 && f.occupied(f.fronts) == static_cast<int>(f.fronts.size()),
            "movement: old rear garrisons did not evacuate to the real newly placed frontier within two minutes");
    int moved = 0, died = 0;
    for(const Uint32 id : originals) {
        if(f.inside(id, f.fronts)) ++moved;
        else if(const auto* man = f.unit(id); !man || man->getHealth() <= 0) ++died;
    }
    const int recordedLosses = f.own->getNumLostItems(Unit_Trooper) - lossesBeforeMove;
    require(moved + died == static_cast<int>(originals.size()) && recordedLosses == died,
            "movement: a surviving old occupant failed to move, or a missing unit has no actual death accounting");
    f.requireTrooperShare();
    SDL_Log("FRONT_LINE_GARRISON_MOVEMENT: kind=placement original=%zu moved=%d died=%d recorded_losses=%d rear=%d minutes=2 pass=1",
            originals.size(), moved, died, recordedLosses, f.men(f.rears));

    // Ownership, not just placement: an ordinary AI Soldier takes a new enemy lot. A captured lot
    // must screen the old frontier and accept its released Troopers without releasing its holder.
    const Uint32 old = f.fronts.front();
    const Coord at = f.zone(old)->getLocation();
    const auto oldMen = f.zone(old)->getGarrison();
    const Uint32 taken = f.addZone(f.enemy, at + Coord(6, 0), Structure_ZoneCommercial);
    const Uint32 capturer = f.spawn(f.own, Unit_Soldier, at + Coord(5, 0))->getObjectID();
    require(f.until(60, [&] { return f.zone(taken)->getOwner() == f.own; }, false),
            "movement: normal AI capture never changed the real frontier ownership");
    require(f.zone(taken)->getGarrisonOriginalOwner() == f.enemy->getHouseID(), "movement: frontier was not really captured");
    f.fronts.front() = taken;
    f.rears.push_back(old);
    f.requireGeometry();
    f.run(120, false, false);
    int followed = 0;
    for(const Uint32 id : oldMen) followed += f.inside(id, taken);
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
    // the captured lot's live places, less its ownership-holding Soldier's.
    const int capacity = f.zone(taken)->getGarrisonCapacity();
    require(f.zone(old)->getGarrisonSize() == 0 && followed >= std::min(static_cast<int>(oldMen.size()), capacity - 1),
            "movement: old garrison did not follow captured ownership up to the available capacity");
    require(f.inside(capturer, taken) && f.zone(taken)->getOwner() == f.own,
            "movement: AI released the captured frontier's ownership-holding Soldier");
    SDL_Log("FRONT_LINE_GARRISON_MOVEMENT: kind=ownership original=%zu moved=%d captured_holder=1 capacity=%d minutes=2 pass=1",
            oldMen.size(), followed, capacity);

    // The captured block becomes rear too: keep only its ownership-holding Soldier, not all
    // its Troopers. Those same surviving Troopers must join the next enemy-facing lot.
    std::vector<Uint32> capturedTroopers;
    for(const Uint32 id : f.zone(taken)->getGarrison())
        if(const auto* man = f.unit(id); man && man->getItemID() == Unit_Trooper) capturedTroopers.push_back(id);
    require(!capturedTroopers.empty(), "movement: captured-front Troopers were never available to recycle");
    const int lossesBeforeCapturedMove = f.own->getNumLostItems(Unit_Trooper);
    const Coord capturedAt = f.zone(taken)->getLocation();
    const Uint32 next = f.addZone(f.own, capturedAt + Coord(6, 0));
    f.fronts.front() = next;
    f.rears.push_back(taken);
    f.requireGeometry();
    f.run(120, false, false);
    int recycled = 0, lost = 0;
    for(const Uint32 id : capturedTroopers) {
        if(f.inside(id, f.fronts)) ++recycled;
        else if(const auto* man = f.unit(id); !man || man->getHealth() <= 0) ++lost;
    }
    require(recycled > 0 && recycled + lost == static_cast<int>(capturedTroopers.size())
            && f.own->getNumLostItems(Unit_Trooper) - lossesBeforeCapturedMove == lost,
            "movement: captured rear lot stranded a live Trooper or hid an unaccounted disappearance");
    require(f.zone(taken)->getGarrisonSize() == 1 && f.inside(capturer, taken)
            && f.zone(taken)->getOwner() == f.own && f.zone(taken)->getGarrisonOriginalOwner() == f.enemy->getHouseID(),
            "movement: recycling captured-rear reserves lost its original capturing Soldier or ownership");
    SDL_Log("FRONT_LINE_GARRISON_MOVEMENT: kind=captured_rear original=%zu moved=%d died=%d retained=1 owned=1 minutes=2 pass=1",
            capturedTroopers.size(), recycled, lost);
}

void excludedLot(const std::string& name) {
    const bool unknown = name == "unknown_enemy";
    Fixture f(name, false, true, unknown);
    const Uint32 lot = f.addZone(f.own, {24, 15});
    f.fronts.push_back(lot);
    auto* anchor = f.place(f.enemy, Structure_WindTrap, {44, 15}, !unknown);
    if(name == "blocked") {
        for(int y = 14; y <= 17; ++y) for(int x = 23; x <= 26; ++x)
            if(x < 24 || x > 25 || y < 15 || y > 16) f.place(f.own, Structure_Wall, {x, y});
    }
    if(name == "hospital") {
        // Stefan: "make hospitals not be garrisoned"; keep three real free Troopers available.
        f.zone(lot)->setCivicOverlay(ZoneStructure::CivicOverlay::Hospital);
        require(f.zone(lot)->getGarrisonCapacity() == 0, "Hospital offered an AI garrison place");
    }
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    if(name != "no_idle")
        for(int i = 0, places = name == "hospital" ? 3 : f.zone(lot)->getGarrisonCapacity(); i < places; ++i)
            f.spawn(f.own, Unit_Trooper, {20, 15});
    if(unknown) require(!anchor->isVisible(f.own->getTeamID()) && f.observedFront().empty(), "unknown enemy fixture leaked a visible hostile building");
    // One update window suffices for unknown visibility; a full minute exercises blocked/Hospital/no-idle accounting.
    f.run(unknown ? 2 : 60);
    require(f.zone(lot)->getGarrisonSize() == 0, name + ": excluded frontage was actually garrisoned");
    if(unknown) require(!anchor->isVisible(f.own->getTeamID()) && f.observedFront().empty(), "unknown enemy became known during its observation window");
    for(const auto* man : unitList) if(man->getOwner() == f.own && man->getItemID() == Unit_Trooper)
        require(man->getAttackMode() != CAPTURE, name + ": an impossible garrison was nevertheless ordered");
    SDL_Log("FRONT_LINE_GARRISON_EXCLUSION: name=%s counted=1 occupied=0 capacity=%d supplied=%d pass=1",
            name.c_str(), f.zone(lot)->getGarrisonCapacity(), name == "hospital" ? 3 : 0);
}

void capacityLimit() {
    Fixture f("capacity");
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    // A density-2 front lot shows the AI fills its live limit of two, not a default lot's three.
    f.fronts.push_back(f.addZone(f.own, {24, 15}, Structure_ZoneResidential, 2));
    f.rears.push_back(f.addZone(f.own, {18, 15}));
    f.place(f.enemy, Structure_WindTrap, {44, 15});
    const int capacity = f.zone(f.fronts.front())->getGarrisonCapacity();
    std::vector<Uint32> men;
    for(int i = 0; i < capacity + 2; ++i) men.push_back(f.spawn(f.own, Unit_Trooper, {21, 15})->getObjectID());
    f.run(120);
    require(f.men(f.fronts) == capacity && f.men(f.rears) == 0, "capacity: front not filled exactly to its live capacity, or surplus funded the rear");
    int outside = 0;
    for(const Uint32 id : men) if(!f.inside(id, f.fronts)) {
        const auto* man = f.unit(id);
        outside += man && man->isActive() && man->getHealth() > 0;
    }
    require(outside == 2, "capacity: surplus Troopers were lost instead of counted as capacity limited");
    SDL_Log("FRONT_LINE_GARRISON_CAPACITY: capacity=%d supplied=%zu occupied=%d limited=%d pass=1", capacity, men.size(), f.men(f.fronts), outside);
}

void repairExemption() {
    Fixture f("repair_exemption");
    f.fronts.push_back(f.addZone(f.own, {24, 15}));
    f.place(f.enemy, Structure_WindTrap, {44, 15});
    auto* wounded = f.spawn(f.own, Unit_Trooper, {23, 15});
    const Uint32 id = wounded->getObjectID();
    wounded->setHealth(FixPoint(std::max(1, wounded->getMaxHealth() / 4)));
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    for(int i = 0, places = f.zone(f.fronts.front())->getGarrisonCapacity(); i < places; ++i)
        f.spawn(f.own, Unit_Trooper, {20, 15});
    f.run(60);
    wounded = f.unit(id);
    require(wounded && wounded->isActive() && wounded->getHealth() * 2 < wounded->getMaxHealth()
            && wounded->getAttackMode() != CAPTURE && !f.inside(id, f.fronts), "repair exemption: damaged infantry was stolen by the frontline controller");
    require(f.occupied(f.fronts) == 1, "repair exemption: healthy alternative infantry never entered");
    SDL_Log("FRONT_LINE_GARRISON_REPAIR: exempt=1 healthy_entered=%d pass=1", f.men(f.fronts));
}

void shortage() {
    Fixture f("shortage_squads", true, false);
    f.fronts.push_back(f.addZone(f.own, {24, 15}));
    f.rears.push_back(f.addZone(f.own, {18, 15}));
    f.place(f.enemy, Structure_WindTrap, {44, 15});
    for(int x : {2, 5, 8, 11}) f.place(f.own, Structure_WindTrap, {x, 2});
    f.place(f.own, Structure_Radar, {2, 6});
    f.place(f.own, Structure_Barracks, {6, 6});
    auto* wor = dynamic_cast<BuilderBase*>(f.place(f.own, Structure_WOR, {12, 12}));
    require(wor != nullptr, "shortage: real WOR missing");
    wor->updateBuildList();
    int single = -1, price = -1;
    for(const BuildItem& offer : wor->getBuildList()) {
        if(offer.itemID == Unit_Trooper) single = static_cast<int>(offer.price);
        if(offer.itemID == Unit_Troopers) price = static_cast<int>(offer.price);
    }
    const int squadSize = DuneCity::InfantrySquad::orderSize(Unit_Troopers);
    require(squadSize == 3 && single == 100 && price == 200 && price < single * squadSize,
            "shortage: shipped WOR does not offer the actual discounted three-man Trooper squad");
    f.own->startingCredits = 20000;
    f.own->enforceCreditCeiling();
    std::set<Uint32> known;
    for(const auto* man : unitList) if(man->getOwner() == f.own && man->getItemID() == Unit_Trooper) known.insert(man->getObjectID());
    require(known.empty(), "shortage: fixture already had Troopers");
    std::vector<Uint32> firstSquad;
    FixPoint paid = 0;
    bool queued = false;
    const int buildSeconds = f.game->objectData.data[Unit_Troopers][f.own->getHouseID()].buildtime * 15 / 62 + 38;
    const Uint32 stop = f.game->getGameCycleCount() + MILLI2CYCLES(std::max(60, buildSeconds) * 1000);
    while(f.game->getGameCycleCount() < stop && firstSquad.empty()) {
        const bool producingSquad = wor->getCurrentProducedItem() == Unit_Troopers;
        const bool finishedSquad = producingSquad && wor->getProductionProgress() >= price;
        for(const auto& order : wor->getProductionQueue()) if(order.itemID == Unit_Troopers) {
            require(static_cast<int>(order.price) == price, "shortage: AI queued a non-discounted squad");
            queued = true;
        }
        if(producingSquad) paid = std::max(paid, wor->getProductionProgress());
        f.step();
        std::vector<Uint32> fresh;
        for(const auto* man : unitList) if(man->getOwner() == f.own && man->getItemID() == Unit_Trooper
                && known.insert(man->getObjectID()).second) fresh.push_back(man->getObjectID());
        if(!fresh.empty()) {
            require(finishedSquad && static_cast<int>(fresh.size()) == squadSize,
                    "shortage: observed men did not come from one completed real three-man WOR order");
            firstSquad = fresh;
        }
    }
    require(queued && paid.lround() == price && static_cast<int>(firstSquad.size()) == squadSize,
            "shortage: normal QuantBot path did not pay for and deliver a discounted Trooper squad");
    for(const Uint32 id : firstSquad)
        SDL_Log("FRONT_LINE_GARRISON_DELIVERY: builder=%u unit=%u squad_item=%d cycle=%u", wor->getObjectID(), id,
                Unit_Troopers, f.game->getGameCycleCount());
    require(f.until(120, [&] {
        return std::all_of(firstSquad.begin(), firstSquad.end(), [&](Uint32 id) { return f.inside(id, f.fronts); });
    }), "shortage: the actually delivered squad did not enter frontline garrisons within two minutes of delivery");
    SDL_Log("FRONT_LINE_GARRISON_SUPPLY: wor=%u squad_item=%d men=%d price=%d paid=%d delivered_inside=%zu pass=1",
            wor->getObjectID(), Unit_Troopers, squadSize, price, paid.lround(), firstSquad.size());
}

void captureReserve(bool hold) {
    Fixture f(hold ? "capture_reserve_hold" : "capture_reserve", true, false);
    // Stefan's density=capacity rule leaves only three target places. The Trooper-reserve
    // assertion must not race unrelated field Soldiers/levy squads for all three places.
    // Soldier preference and levy behavior have their own cases; retain every original Trooper.
    f.layOut(east(), false);
    for(int x : {2, 5, 8, 11}) f.place(f.own, Structure_WindTrap, {x, 2});
    f.place(f.own, Structure_Radar, {2, 6});
    auto* wor = dynamic_cast<BuilderBase*>(f.place(f.own, Structure_WOR, {12, 12}));
    require(wor != nullptr, f.name + ": real WOR missing");
    wor->updateBuildList();
    require(f.bot->infantryOrderFor(wor, Unit_Trooper) == Unit_Troopers,
            f.name + ": real discounted squad not available");
    f.run(120);
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    require(f.men(f.fronts) == f.places(f.fronts),
            f.name + ": initial front was not completely full");
    std::set<Uint32> originals;
    for(Uint32 id : f.fronts) for(Uint32 man : f.zone(id)->getGarrison()) originals.insert(man);
    require(f.own->getNumItems(Unit_Soldier) == 0 && f.own->getNumItems(Structure_Barracks) == 0,
            f.name + ": a competing Soldier/levy producer invalidates the Trooper-reserve opportunity");
    const Uint32 targetID = f.addZone(f.enemy, {38, 15});
    f.own->startingCredits = 1000;
    f.own->enforceCreditCeiling();
    std::set<Uint32> missions, arrivals;
    require(f.until(120, [&] {
        for(Uint32 id : originals)
            require(f.unit(id) && f.unit(id)->getHealth() > 0 && f.inside(id, f.fronts),
                    f.name + ": a full-front original was pulled out or lost");
        for(const auto* man : unitList) {
            if(man->getOwner() != f.own || man->getItemID() != Unit_Trooper
                || originals.count(man->getObjectID())) continue;
            if(man->getAttackMode() == CAPTURE && man->getTarget()
                && man->getTarget()->getObjectID() == targetID && f.zone(targetID)->getOwner() == f.enemy)
                missions.insert(man->getObjectID());
            if(missions.count(man->getObjectID()) && f.inside(man->getObjectID(), targetID))
                arrivals.insert(man->getObjectID());
        }
        return !arrivals.empty() && f.zone(targetID)->getOwner() == f.own
            && f.zone(targetID)->getGarrisonOriginalOwner() == f.enemy->getHouseID();
    }), f.name + ": full front starved the real funded Trooper capture");
    SDL_Log("FRONT_LINE_GARRISON_CAPTURE_RESERVE: hold=%d originals=%zu retained=%zu"
            " enemy_zone=%u missions=%zu arrivals=%zu owned=1 wor=%u pass=1",
        int(hold), originals.size(), originals.size(), targetID, missions.size(), arrivals.size(), wor->getObjectID());
}


void captureObservation(const std::string& name) {
    Fixture f(name, true, false);
    f.fronts.push_back(f.addZone(f.own, {24, 15}));
    f.place(f.enemy, Structure_WindTrap, {44, 15});
    for (int i = 0; i < densityCapacity(lotDensity); ++i) f.spawn(f.own, Unit_Trooper, {22, 15});
    f.run(120);
    require(f.men(f.fronts) == f.places(f.fronts), name + ": original front was not full");
    const bool far = name == "capture_observation_far";
    const Uint32 target = f.addZone(f.enemy, far ? Coord(42, 15) : Coord(38, 15));
    auto* man = f.spawn(f.own, Unit_Soldier, far ? Coord(17, 15) : Coord(30, 15));
    const Uint32 unit = man->getObjectID();
    if (name == "capture_observation_unit_guard") f.spawn(f.enemy, Unit_Soldier, {41, 15});
    if (name == "capture_observation_turret_guard") f.place(f.enemy, Structure_RocketTurret, {43, 15});
    const FixPoint distance = blockDistance(man->getLocation(), f.zone(target)->getClosestPoint(man->getLocation()));
    require(distance == (far ? 25 : 8) && f.bot->spareForZoneGarrison(man)
            && f.zone(target)->isVisible(f.own->getTeamID()) && f.zone(target)->mayEnterGarrison(man),
            name + ": actual free/visible/permitted distance premise failed");
    require(f.until(5, [&] {
        return f.unit(unit)->getAttackMode() == CAPTURE && f.unit(unit)->getTarget() == f.zone(target);
    }), name + ": normal controller never dispatched the real Capture command");
    const bool eligible = name == "capture_observation_clear";
    if (eligible)
        require(f.until(90, [&] {
            return f.inside(unit, target) && f.zone(target)->getOwner() == f.own;
        }), name + ": the confirmed undefended capture never reached its real entry and ownership change");
    SDL_Log("FRONT_LINE_GARRISON_CAPTURE_OBSERVATION: unit=%u zone=%u eligible=%d distance10=%d"
            " entered=%d owned=%d pass=1",
        unit, target, int(eligible), (distance * 10).lround(), int(f.inside(unit, target)),
        int(f.zone(target)->getOwner() == f.own));
}

void combatExemption(bool defence) {
    // The bot creates the claims itself: an ordinary initial wave or a real enemy hitting its base.
    // A small configured army ceiling exercises the same real wave path without generating a
    // map-sized army merely to obtain one protected combat assignment.
    const auto& limits = getQuantBotConfig().brutal;
    struct Restore {
        int delay, unitLimit;
        std::array<int, 4> limits;
        ~Restore() {
            getQuantBotConfig().attackTimerMs = delay;
            modOptions.maximumNumberOfUnitsOverride = unitLimit;
            auto& b = getQuantBotConfig().brutal;
            b.militaryValueLimitCustomSmallMap = limits[0];
            b.militaryValueLimitCustomMediumMap = limits[1];
            b.militaryValueLimitCustomLargeMap = limits[2];
            b.militaryValueLimitCustomHugeMap = limits[3];
        }
    } restore{getQuantBotConfig().attackTimerMs, modOptions.maximumNumberOfUnitsOverride,
        {limits.militaryValueLimitCustomSmallMap, limits.militaryValueLimitCustomMediumMap,
         limits.militaryValueLimitCustomLargeMap, limits.militaryValueLimitCustomHugeMap}};
    auto& budget = getQuantBotConfig().brutal;
    budget.militaryValueLimitCustomSmallMap = budget.militaryValueLimitCustomMediumMap =
        budget.militaryValueLimitCustomLargeMap = budget.militaryValueLimitCustomHugeMap = 1500;
    modOptions.maximumNumberOfUnitsOverride = -1;
    getQuantBotConfig().attackTimerMs = defence ? restore.delay : 0;
    Fixture f(defence ? "defending_exemption" : "attacking_exemption");
    f.place(f.enemy, Structure_WindTrap, {44, 15});
    auto* asset = f.place(f.own, Structure_WindTrap, {6, 12});
    f.place(f.own, Structure_ConstructionYard, {3, 17});
    // Establish the real initial army ceiling before adding the stimulus army. The wave must be
    // launchable under that actual ceiling, not merely large relative to a hardcoded credit guess.
    f.run(2);
    std::vector<Uint32> candidates;
    const int price = f.game->objectData.data[Unit_Trooper][f.own->getHouseID()].price;
    require(price > 0, "combat fixture: no real Trooper military value");
    const int readiness = std::max(f.bot->militaryValueLimit, f.bot->minWaveValue());
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
    // the defence arm's squad fills one density-3 front lot.
    const int count = defence ? densityCapacity(lotDensity) : std::max(36, (readiness + price - 1) / price);
    for(int i = 0; i < count; ++i)
        candidates.push_back(f.spawn(f.own, Unit_Trooper, {16 + i % 4, 15 + i / 12})->getObjectID());
    if(defence) {
        auto* enemy = f.spawn(f.enemy, Unit_Devastator, {10, 12});
        enemy->doAttackObject(asset, true); // Fixture stimulus; the AI's defence orders are not injected.
    }
    auto hasClaim = [&] {
        for(const Uint32 id : candidates) if(const auto* man = f.unit(id); man && man->isActive()) {
            const auto role = f.role(man);
            if(defence ? role == QuantBot::UnitRole::BaseDefence || role == QuantBot::UnitRole::LiveDefence
                            || role == QuantBot::UnitRole::Defence
                       : role == QuantBot::UnitRole::Wave) return true;
        }
        return false;
    };
    require(f.until(defence ? 30 : 120, hasClaim), f.name + ": normal AI never acquired the actual combat role under test");
    f.fronts.push_back(f.addZone(f.own, {24, 15}));
    const int protectedBefore = f.passedCombatSamples;
    f.run(3);
    require(f.passedCombatSamples > protectedBefore, f.name + ": no continuing live combat-role sample while a front lot was available");
    SDL_Log("FRONT_LINE_GARRISON_COMBAT: kind=%s protected_samples=%d real_claim=1 pass=1",
            defence ? "defence" : "attack", f.passedCombatSamples - protectedBefore);
}

void humanShared() {
    Fixture f("human_shared", false, true, false, true);
    f.fronts.push_back(f.addZone(f.own, {18, 15}));
    f.place(f.enemy, Structure_WindTrap, {44, 15});
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    for(int i = 0, places = f.zone(f.fronts.front())->getGarrisonCapacity(); i < places; ++i)
        f.spawn(f.own, Unit_Trooper, {15, 15});
    f.run(120);
    require(f.men(f.fronts) > 0, "human shared: no real original garrison to protect");
    const Uint32 old = f.fronts.front();
    const auto occupants = f.zone(old)->getGarrison();
    f.rears = f.fronts;
    f.fronts = {f.addZone(f.own, {24, 15})};
    f.run(120, false, false);
    require(f.zone(old)->getGarrison() == occupants, "human shared: AI evacuated the human-shared house's rear garrison");
    SDL_Log("FRONT_LINE_GARRISON_SHARED: retained=%zu released=0 pass=1", occupants.size());
}

void housesFront() {
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    // Own houses on the enemy-facing street hold nobody, so they neither take nor screen the front:
    // the density-1 lot behind them is the real front lot. Main's rule: a density-0 enemy house can
    // still be captured; its capturer takes ownership and stands outside (garrison 0).
    Fixture f("houses_front");
    const Uint32 houses = f.addZone(f.own, {24, 15}, Structure_ZoneResidential, 0);
    const Uint32 enemyHouses = f.addZone(f.enemy, {38, 15}, Structure_ZoneResidential, 0);
    for(const Uint32 id : {houses, enemyHouses}) f.zone(id)->setResidentialPopulation(8); // eight houses: density 0
    f.fronts.push_back(f.addZone(f.own, {18, 15}, Structure_ZoneResidential, 1));
    f.place(f.enemy, Structure_WindTrap, {44, 15});
    require(f.observedFront() == f.fronts, f.name + ": houses took or screened the real front lot");
    const int capacity = f.zone(f.fronts.front())->getGarrisonCapacity();
    std::vector<Uint32> men;
    for(int i = 0; i < densityCapacity(lotDensity); ++i) men.push_back(f.spawn(f.own, Unit_Trooper, {21, 15})->getObjectID());
    int samples = 0;
    f.until(60, [&] {
        // Main's rule allows that capture when offence is enabled, so only a garrison is banned: no
        // house, whoever owns it now, ever holds anyone, and no own soldier is sent into own houses.
        for(const Uint32 id : {houses, enemyHouses})
            require(f.zone(id)->getGarrisonCapacity() == 0 && !f.zone(id)->isGarrisoned(), f.name + ": houses held a garrison");
        for(const auto* man : unitList) {
            const auto* target = man->getOwner() == f.own && man->getAttackMode() == CAPTURE ? man->getTarget() : nullptr;
            require(!target || target->getObjectID() != houses, f.name + ": a garrison order targeted own houses");
        }
        ++samples;
        return false;
    });
    int outside = 0;
    for(const Uint32 id : men) if(!f.inside(id, f.fronts)) {
        const auto* man = f.unit(id);
        outside += man && man->isActive() && man->getHealth() > 0;
    }
    require(capacity == 1 && f.men(f.fronts) == capacity && outside == static_cast<int>(men.size()) - capacity,
            f.name + ": the lot behind the houses was not filled to exactly its live capacity");
    const bool captured = f.zone(enemyHouses)->getOwner() == f.own;
    SDL_Log("FRONT_LINE_GARRISON_HOUSES: own_houses=%u enemy_houses=%u houses_capacity=0 front_capacity=%d"
            " occupied=%d supplied=%zu limited=%d house_garrisons=0 enemy_house_captured=%d samples=%d pass=1",
            houses, enemyHouses, capacity, f.men(f.fronts), men.size(), outside, int(captured), samples);
}
} // namespace FrontLineGarrisonProbe

int runFrontLineGarrisonProbe() {
    using namespace FrontLineGarrisonProbe;
    const char* out = std::getenv("FRONT_LINE_GARRISON_OUT");
    require(out && *out, "Missing isolated probe output directory");
    outputDirectory = out;
    settings.general.playerName = "Frontline enemy observer";
    require(ModManager::instance().setActiveMod("dunecity"), "Normal bundled Dune City content missing");
    modOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    const QuantBotConfig savedConfig = getQuantBotConfig();
    struct Restore { QuantBotConfig value; ~Restore() { getQuantBotConfig() = value; } } restore{savedConfig};
    int failures = 0, cases = 0;
    auto check = [&](const char* name, const std::function<void()>& test) {
        ++cases;
        SDL_Log("FRONT_LINE_GARRISON_CASE: name=%s begin=1", name);
        try {
            test();
            SDL_Log("FRONT_LINE_GARRISON_CASE: name=%s pass=1", name);
        } catch(const std::exception& error) {
            ++failures;
            currentGame = nullptr;
            SDL_Log("FRONT_LINE_GARRISON_CASE: name=%s pass=0 reason=%s", name, error.what());
        }
    };
    check("geometry_policy", geometryPolicy);
    check("off", off);
    check("east_option", [] { frontage("east_option", east(), true, false, true); });
    check("west_configured", [] { frontage("west_configured", west(), false, true); });
    check("diagonal", [] { frontage("diagonal", diagonal(), false, true); });
    check("concave", [] { frontage("concave", concave(), true, false); });
    check("separate_clusters", [] { frontage("separate_clusters", clusters(), false, true); });
    check("front_movement", movement);
    for(const std::string name : {"unknown_enemy", "blocked", "hospital", "no_idle"})
        check(name.c_str(), [&] { excludedLot(name); });
    check("capacity", capacityLimit);
    check("repair_exemption", repairExemption);
    check("shortage_squads", shortage);
    check("capture_reserve", [] { captureReserve(false); });
    check("capture_reserve_hold", [] { captureReserve(true); });
    for (const std::string name : {"capture_observation_clear", "capture_observation_unit_guard",
                                  "capture_observation_turret_guard", "capture_observation_far"})
        check(name.c_str(), [&] { captureObservation(name); });
    check("attacking_exemption", [] { combatExemption(false); });
    check("defending_exemption", [] { combatExemption(true); });
    check("human_shared", humanShared);
    check("houses_front", housesFront);
    require(failures == 0, std::to_string(failures) + " of " + std::to_string(cases) + " frontline acceptance cases failed");
    SDL_Log("FRONT_LINE_GARRISON_PASS: cases=%d all_front=1 troopers=1 forward=1 supply=1 combat=1 exclusions=1 visibility=1", cases);
    return MENU_QUIT_DEFAULT;
}
