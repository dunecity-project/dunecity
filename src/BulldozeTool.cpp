#include <BulldozeTool.h>

#include <globals.h>

#include <Command.h>
#include <CommandManager.h>
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <ScreenBorder.h>
#include <Tile.h>
#include <dunecity/CityConstants.h>
#include <FileClasses/GFXManager.h>
#include <misc/DrawingRectHelper.h>
#include <misc/draw_util.h>
#include <mod/ModManager.h>
#include <structures/StructureBase.h>
#include <structures/ZoneStructure.h>

#include <algorithm>
#include <utility>

namespace BulldozeTool {

namespace {

/// Where buildings are sold (Tornie family with Selling Buildings on) the panels offer Sell
/// instead of Destroy, so a sweep sells too.
bool buildingsAreSold() {
    return ModManager::instance().isTornieFamilyContentActive()
        && currentGame->getGameInitSettings().getGameOptions().sellingBuildings;
}

/// How an own structure comes down, or false when the sweep leaves it standing.
bool removalOf(const StructureBase& structure, bool sold, Target::Kind& kind) {
    // Captured: held but not built by this house, so not its to remove (CommandAuthorization::mayRemoveStructure).
    if(structure.getHealth() <= 0 || structure.isCaptured()) return false;
    if(const auto* zone = dynamic_cast<const ZoneStructure*>(&structure)) {
        // A zone held only by its garrison is still the other house's: the occupants leaving
        // would hand it back, and demolishing it with them inside would hurt them.
        if(zone->getGarrisonOriginalOwner() >= 0) return false;
        kind = zone->isGarrisoned() ? Target::Kind::GarrisonedZone : Target::Kind::Zone;
        return true;
    }
    if(sold) {
        if(!structure.canSell()) return false;
        kind = Target::Kind::Sell;
        return true;
    }
    // Destroy detonates a Nuclear Plant, which damages every house's objects around it.
    if(structure.getItemID() == Structure_NuclearPlant) return false;
    kind = Target::Kind::Demolish;
    return true;
}

int commandsOf(Target::Kind kind) {
    return kind == Target::Kind::GarrisonedZone ? 2 : 1;
}

} // namespace

void plan(const House& house, int x1, int y1, int x2, int y2, Plan& result) {
    // Reuses RESULT's storage: the preview replans while the cursor moves.
    result.clear();
    if(currentGame == nullptr || currentGameMap == nullptr) return;
    x1 = std::max(x1, 0);
    y1 = std::max(y1, 0);
    x2 = std::min(x2, currentGameMap->getSizeX() - 1);
    y2 = std::min(y2, currentGameMap->getSizeY() - 1);
    const bool sold = buildingsAreSold();
    // Targets are taken in scan order until the next one would pass the command limit.
    const auto add = [&](const Target& target) {
        const int needed = commandsOf(target.kind);
        if(result.truncated || result.commands + needed > kMaxCommands) {
            result.truncated = true;
            return false;
        }
        result.commands += needed;
        result.targets.push_back(target);
        return true;
    };
    for(int y = y1; y <= y2; ++y) {
        for(int x = x1; x <= x2; ++x) {
            const Tile* tile = currentGameMap->getTile(x, y);
            for(const Uint32 objectID : tile->getNonInfantryGroundObjectList()) {
                const auto* structure = dynamic_cast<const StructureBase*>(currentGame->getObjectManager().getObject(objectID));
                if(structure == nullptr || structure->getOwner() != &house) continue;
                // A structure counts once, at the first of its tiles inside the rectangle in scan order.
                const Coord location = structure->getLocation();
                if(x != std::max(x1, location.x) || y != std::max(y1, location.y)) continue;
                Target::Kind kind;
                if(!removalOf(*structure, sold, kind)
                   || !add(Target{kind, objectID, location, structure->getStructureSize()})) continue;
                if(dynamic_cast<const ZoneStructure*>(structure) != nullptr) ++result.zones;
                else ++result.buildings;
            }
            // Roads are tile state; only one the house laid (and so owns) is its to remove.
            if(tile->isRoad() && tile->getOwner() == house.getHouseID()
               && add(Target{Target::Kind::Road, NONE_ID, Coord(x, y), Coord(1, 1)})) {
                ++result.roads;
            }
        }
    }
}

void issue(const Plan& plan, Uint8 playerID, CommandManager& commandManager) {
    for(const Target& target : plan.targets) {
        switch(target.kind) {
            case Target::Kind::GarrisonedZone:
                // As the zone panel's Evacuate: the occupants come out beside the zone unharmed.
                // The Bulldoze city tool after it leaves the zone standing while anyone is still inside.
                commandManager.addCommand(Command(playerID, CMD_ZONE_EVACUATE, target.objectID));
                [[fallthrough]];
            case Target::Kind::Zone:
                commandManager.addCommand(Command(playerID, CMD_CITY_TOOL, static_cast<Uint32>(target.location.x),
                    static_cast<Uint32>(target.location.y), static_cast<Uint32>(DuneCity::CityTool_Bulldoze)));
                break;
            case Target::Kind::Demolish:
                commandManager.addCommand(Command(playerID, CMD_STRUCTURE_DEMOLISH, target.objectID));
                break;
            case Target::Kind::Sell:
                commandManager.addCommand(Command(playerID, CMD_STRUCTURE_SELL, target.objectID));
                break;
            case Target::Kind::Road:
                commandManager.addCommand(Command(playerID, CMD_CITY_TOOL, static_cast<Uint32>(target.location.x),
                    static_cast<Uint32>(target.location.y), static_cast<Uint32>(DuneCity::CityTool_Bulldoze)));
                break;
        }
    }
}

void drawPreview(const Plan& plan, const SDL_Rect& tiles, bool dragging) {
    SDL_Texture* tint = pGFXManager->getUIGraphic(currentZoomlevel == 0 ? UI_InvalidPlace_Zoomlevel0
        : (currentZoomlevel == 1 ? UI_InvalidPlace_Zoomlevel1 : UI_InvalidPlace_Zoomlevel2));
    const auto area = [](int x, int y, int w, int h) {
        SDL_Rect rect{screenborder->world2screenX(x * TILESIZE), screenborder->world2screenY(y * TILESIZE), 0, 0};
        rect.w = screenborder->world2screenX((x + w) * TILESIZE) - rect.x;
        rect.h = screenborder->world2screenY((y + h) * TILESIZE) - rect.y;
        return rect;
    };
    Uint8 previousAlpha = SDL_ALPHA_OPAQUE;
    SDL_GetTextureAlphaMod(tint, &previousAlpha);
    SDL_SetTextureAlphaMod(tint, 150);
    for(const Target& target : plan.targets) {
        for(int dy = 0; dy < target.size.y; ++dy) {
            for(int dx = 0; dx < target.size.x; ++dx) {
                SDL_Rect tile = calcDrawingRect(tint, screenborder->world2screenX((target.location.x + dx) * TILESIZE),
                                                screenborder->world2screenY((target.location.y + dy) * TILESIZE));
                SDL_RenderCopy(renderer, tint, nullptr, &tile);
            }
        }
        SDL_Rect outline = area(target.location.x, target.location.y, target.size.x, target.size.y);
        renderDrawRect(renderer, &outline, COLOR_RGB(255, 60, 60));
    }
    SDL_SetTextureAlphaMod(tint, previousAlpha);
    if(dragging) {
        SDL_Rect outline = area(tiles.x, tiles.y, tiles.w, tiles.h);
        renderDrawRect(renderer, &outline, COLOR_RGB(255, 190, 40));
    }
}

} // namespace BulldozeTool
