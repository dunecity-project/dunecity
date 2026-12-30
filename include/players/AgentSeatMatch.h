// How a headless match is set up from text: its sides and a generated Random Skirmish map. Used by
// the installed game's Dune Bench matches (AgentSeat::playMatch) and by the scenario probes.
#pragma once
#include <DataTypes.h>
#include <GameInitSettings.h>
#include <MapEditor/SkirmishGenerator.h>

#include <string>
#include <vector>

class Game;

namespace AgentSeat::Match {

struct Side {
    int house = HOUSE_INVALID;
    int team = 0;
    std::string playerClass;
};

/// "house:team:class,..." (houses by number, classes as PlayerFactory names them); empty text: no sides.
std::vector<Side> parseSides(const std::string& text);

/// "key=value,...": a Random Skirmish multiplayer map with one start per side, every start alike
/// (the menu's start choices). Keys: size (64..256), base (none = MCV only, cy = Construction Yard
/// only, outpost, small, medium, large, fortress), army (kArmyBudgets index), city (kCityTargets
/// index), seed, tech, sand/rock/mountain (map percentages in steps of 5, summing to 100), spice
/// (index), credits, symmetric (0/1). The mode follows the active mod.
struct Skirmish {
    SkirmishGenerator::Params params;
    bool constructionYardOnly = false;
};
Skirmish parseSkirmish(const std::string& text, int starts);

/// The generated map as a custom game (houses are added by the caller, as for a map file).
GameInitSettings makeSkirmishInit(const Skirmish& skirmish, const SettingsClass::GameOptionsClass& options);

/// Construction Yard start: every MCV deploys where the map put it, before the first cycle, as a
/// player's first click would. An MCV that cannot deploy there stays an MCV (logged).
void deployMcvs(Game& game);

} // namespace AgentSeat::Match
