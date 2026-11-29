#ifndef BULLDOZETOOL_H
#define BULLDOZETOOL_H

#include <DataTypes.h>

#include <SDL.h>

#include <vector>

class CommandManager;
class House;

/**
    The sidebar Bulldoze tool. Stefan: "need a little set of icons at top of menu one for bulldoze.
    for mass destroying buildings when renovating for human". The local human drags a rectangle
    over the map; every structure, zone and road of their own house inside it comes down through
    the commands the building and zone panels already send, so lockstep, ownership checks and
    refunds stay those of the panels. Nothing of another house, an ally or no one is touched.
*/
namespace BulldozeTool {

/// One thing a sweep removes.
struct Target {
    enum class Kind : Uint8 {
        Demolish,       ///< CMD_STRUCTURE_DEMOLISH, the building panels' Destroy: no refund
        Sell,           ///< CMD_STRUCTURE_SELL, the $ button where buildings are sold: its refund
        Zone,           ///< CMD_CITY_TOOL bulldoze on its top-left tile: no refund; refused while occupied
        GarrisonedZone, ///< CMD_ZONE_EVACUATE (occupants walk out unharmed), then the bulldoze, which
                        ///< leaves the zone standing with anyone who could not get out still inside
        Road            ///< CMD_CITY_TOOL bulldoze on a road tile the house owns
    };
    Kind kind;
    Uint32 objectID;    ///< the structure; NONE_ID for a road
    Coord location;     ///< top-left tile
    Coord size;         ///< footprint in tiles (1x1 for a road)
};

/// What a sweep over a tile rectangle removes, in the order its commands are sent.
struct Plan {
    std::vector<Target> targets;
    int commands = 0;       ///< commands the targets need
    int buildings = 0;      ///< structures other than zones
    int zones = 0;
    int roads = 0;
    bool truncated = false; ///< more lay in the rectangle than one sweep sends; a second sweep takes the rest

    /// Empties the plan, keeping its storage.
    void clear() {
        targets.clear();
        commands = buildings = zones = roads = 0;
        truncated = false;
    }
};

/// Commands one sweep sends at most: half of what one player may send in one cycle
/// (CommandValidation::kMaxCommandsPerEntry), so a sweep never makes peers refuse the cycle.
constexpr int kMaxCommands = 256;

/**
    Fills RESULT (reusing its storage) with the structures, zones and roads of HOUSE inside the
    inclusive tile rectangle that a sweep removes, row by row from the top-left tile. Left standing:
    anything of another house, roads nobody owns, anything this house holds but did not build (a
    captured structure or zone, StructureBase::isCaptured: Stefan, "you can't bulldoze buildings not
    originally owned by you"), a zone this house holds only by its garrison (the occupants leaving
    would hand it back), a Nuclear Plant where buildings are destroyed rather than sold (it detonates
    on everyone around it), and a building the sell rule refuses where buildings are sold.
*/
void plan(const House& house, int x1, int y1, int x2, int y2, Plan& result);

/// Queues the plan's commands for PLAYERID in the plan's order.
void issue(const Plan& plan, Uint8 playerID, CommandManager& commandManager);

/**
    Draws the plan on the map: every target's tiles tinted red and outlined, and the dragged
    rectangle (inclusive tiles) outlined while the button is held.
*/
void drawPreview(const Plan& plan, const SDL_Rect& tiles, bool dragging);

}

#endif // BULLDOZETOOL_H
