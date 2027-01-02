// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RAZORMISSIONRULES_H
#define RAZORMISSIONRULES_H

#include <SDL2/SDL_stdinc.h>
#include <DataTypes.h>
#include <players/DeviationReward.h>
#include <fixmath/FixPoint.h>
#include <string>
#include <utility>
#include <vector>

class Game;
class INIFile;
class UnitBase;

/// How a Razor mission is won and lost. The hack has its own condition bits, more than Dune II's
/// (its code at 0x1203E tests the win bits and at 0x120C2 the lose bits). Any one win condition
/// is enough. A mission file stores them 16 bits up in WinFlags and LoseFlags, so the classic
/// low bits stay clear and the classic rules stay out of the way.
namespace RazorMissionRules {

inline constexpr int kFlagShift = 16;

enum WinBit : Uint32 {
    EnemyBase       = 1,    ///< no enemy building left
    EnemyGone       = 2,    ///< no enemy building or unit left
    Quota           = 4,    ///< the treasury reached the quota
    Survive         = 8,    ///< the time is up
    EnemyBaseQuota  = 16,   ///< no enemy building left and the quota reached
    EnemyUnits      = 32,   ///< no enemy unit left
    EnemyUnitsQuota = 64,   ///< no enemy unit left and the quota reached
    HouseBase       = 128   ///< this house (Harkonnen, Atreides, Ordos, Fremen, Sardaukar: << 0..4) has no building left
};

/// 1 and 16 both mean "the player has nothing left" (the hack's bit 16 also looks at the ally
/// but the result does not depend on it), and that always loses here.
enum LoseBit : Uint32 {
    AllyBase   = 2,         ///< the ally has no building left
    PlayerBase = 4,         ///< the player has no building left
    TimeUp     = 8          ///< the time is up
};

/// True when the running mission uses these rules.
bool active(const Game& game);

/// Grows the imported mission's random spice and ends it when a condition holds. Deterministic; goals are checked four times a second.
void update(Game& game);

/// The mission's goals for the objectives panel, with whether each holds now.
std::vector<std::pair<std::string, bool>> describe(const Game& game);

/// The goals as the Mentat tells them, from the mission file. Empty for any other map.
std::vector<std::string> briefing(const INIFile& inifile);

/// The Mega Drive hack's damage multiplier of a weapon against a class of units (ROM table 0x25C3A, 8.8 fixed point,
/// 256 = 100%). Strict no-op outside those mods.
/// \param openSand  the shot burst on sand with nothing on it (Full Version's rockets are weaker or stronger there)
int scaleUnitDamage(int damage, Uint32 bulletID, Uint32 sourceItemID, const UnitBase& target, bool openSand = false);

/// Whether this unit takes its surroundings with it when it dies, as the hack's rules say, and the blast itself
/// (MegaDriveRules::WreckBlast). Razor's Devastator keeps DuneCity's own.
bool wreckBlows(int itemID);
void blowUpWreck(const UnitBase& wreck, const DeviationReward::Provenance& provenance);

/// A Saboteur's charge (0x6236) also hurts every unit within a tile of it, its own side's too. Sandworms and the
/// Frigate are spared. What he sabotaged is not this function's business.
void blastUnits(const UnitBase& source, const ObjectBase* sabotaged, const Coord& at);

/// Whether a Deviator's gas can turn \a target at all, and how likely one cloud does (ROM 0x1D664, table 0x252D6).
/// Razor turns a computer's unit nearly always and a human's one time in three. Games without its unit rules
/// use GasDeviationPolicy.
bool gasCanConvert(const UnitBase& target);
FixPoint gasChance(const UnitBase& target);

} // namespace RazorMissionRules

#endif // RAZORMISSIONRULES_H
