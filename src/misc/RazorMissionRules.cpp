// SPDX-License-Identifier: GPL-2.0-or-later
#include <misc/RazorMissionRules.h>

#include <FileClasses/INIFile.h>
#include <FileClasses/TextManager.h>
#include <Game.h>
#include <GasDeviationPolicy.h>
#include <House.h>
#include <MissionObjectives.h>
#include <ObjectData.h>
#include <globals.h>
#include <misc/format.h>
#include <mod/ModManager.h>
#include <sand.h>
#include <units/UnitBase.h>

#include <algorithm>
#include <cctype>
#include <functional>

namespace RazorMissionRules {

namespace {

constexpr Uint32 kEvaluateEveryCycles = 16;
constexpr HOUSETYPE kHouseBits[] = {HOUSE_HARKONNEN, HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_FREMEN, HOUSE_SARDAUKAR};

Uint32 winBits(const Game& game) { return static_cast<Uint32>(game.winFlags) >> kFlagShift; }
Uint32 loseBits(const Game& game) { return static_cast<Uint32>(game.loseFlags) >> kFlagShift; }

int buildings(const House& house) {
    return house.getNumStructures() - house.getNumItems(Structure_Wall);
}

/// A few houses start with an MCV and build their base during the mission. Such a house still
/// has a base as long as the MCV that will found it lives.
bool hasBase(const House& house) {
    return buildings(house) > 0 || house.getNumItems(Unit_MCV) > 0;
}

int groundForces(const House& house) {
    return house.getNumUnits() - house.getNumItems(Unit_Carryall) - house.getNumItems(Unit_Frigate);
}

struct State {
    int enemyBases = 0;     ///< enemy houses with a base
    int enemiesAlive = 0;   ///< enemy houses with a building or a fighting unit
    int enemyUnits = 0;
    bool allyExists = false, allyBase = false;
    bool playerAlive = false, playerBase = false;
    bool quota = false;
};

State look(const Game& game, const House& player) {
    State s;
    for(int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        if(house == nullptr || house == &player || house->isNatives() || house->getTeamID() == 0) continue;
        if(house->getTeamID() == player.getTeamID()) {
            s.allyExists = true;
            s.allyBase |= hasBase(*house);
        } else {
            s.enemyBases += hasBase(*house);
            s.enemiesAlive += house->isAlive();
            s.enemyUnits += std::max(0, groundForces(*house));
        }
    }
    s.playerAlive = player.isAlive();
    s.playerBase = buildings(player) > 0;
    // The hack compares the whole treasury it shows, starting credits included.
    s.quota = player.getCredits() >= player.getQuota();
    return s;
}

bool houseBaseGone(const Game& game, HOUSETYPE id) {
    const House* house = game.getHouse(id);
    return house == nullptr || !hasBase(*house);
}

/// Calls add(text, condition) for every win condition of the mission.
void eachWin(Uint32 win, int quota, const std::string& clock,
             const std::function<void(const std::string&, Uint32)>& add) {
    const std::string credits = MissionObjectivePolicy::groupedNumber(quota);
    if(win & EnemyBase) add(_("destroy every enemy building"), EnemyBase);
    if(win & EnemyGone) add(_("destroy every enemy building and unit"), EnemyGone);
    if(win & EnemyBaseQuota) add(fmt::sprintf(_("destroy every enemy building and hold %s credits"), credits), EnemyBaseQuota);
    if(win & EnemyUnits) add(_("destroy every enemy unit"), EnemyUnits);
    if(win & EnemyUnitsQuota) add(fmt::sprintf(_("destroy every enemy unit and hold %s credits"), credits), EnemyUnitsQuota);
    for(Uint32 i = 0; i < std::size(kHouseBits); ++i)
        if(win & (HouseBase << i))
            add(fmt::sprintf(_("destroy every building of House %s"), getLocalizedHouseName(kHouseBits[i])), HouseBase << i);
    if(win & Quota) add(fmt::sprintf(_("hold %s credits"), credits), Quota);
    if(win & Survive) add(fmt::sprintf(_("hold out for %s"), clock), Survive);
}

bool holds(const Game& game, const State& s, Uint32 bit, bool timeUp) {
    switch(bit) {
        case EnemyBase:       return s.enemyBases == 0;
        case EnemyGone:       return s.enemyBases == 0 && s.enemiesAlive == 0;
        case Quota:           return s.quota;
        case Survive:         return timeUp;
        case EnemyBaseQuota:  return s.enemyBases == 0 && s.quota;
        case EnemyUnits:      return s.enemyUnits == 0;
        case EnemyUnitsQuota: return s.enemyUnits == 0 && s.quota;
        default:
            for(Uint32 i = 0; i < std::size(kHouseBits); ++i)
                if(bit == HouseBase << i) return houseBaseGone(game, kHouseBits[i]);
            return false;
    }
}

} // namespace

bool active(const Game& game) {
    return (winBits(game) | loseBits(game)) != 0;
}

void update(Game& game) {
    if(!active(game) || game.isGameFinished() || game.getGameCycleCount() % kEvaluateEveryCycles != 0) return;
    const House* player = game.getOutcomeHouse();
    if(player == nullptr) return;
    const State s = look(game, *player);
    const Uint32 win = winBits(game), lose = loseBits(game);
    const Uint32 deadline = game.getMissionObjectives().deadlineCycle;
    const bool timeUp = deadline > 0 && game.getGameCycleCount() >= deadline;

    bool won = false;
    for(Uint32 bit = 1; bit <= win && !won; bit <<= 1) won = (win & bit) != 0 && holds(game, s, bit, timeUp);
    const bool lost = !s.playerAlive || ((lose & PlayerBase) && !s.playerBase)
        || ((lose & AllyBase) && s.allyExists && !s.allyBase) || ((lose & TimeUp) && timeUp);
    if(won) game.setGameWon();
    else if(lost) game.setGameLost();
}

std::vector<std::pair<std::string, bool>> describe(const Game& game) {
    std::vector<std::pair<std::string, bool>> lines;
    const House* player = game.getOutcomeHouse();
    if(!active(game) || player == nullptr) return lines;
    const State s = look(game, *player);
    const Uint32 deadline = game.getMissionObjectives().deadlineCycle, now = game.getGameCycleCount();
    const int left = MissionObjectivePolicy::cyclesToSeconds(deadline > now ? deadline - now : 0);
    const std::string clock = fmt::sprintf("%d:%02d", left / 60, left % 60);
    eachWin(winBits(game), player->getQuota(), clock, [&](std::string text, Uint32 bit) {
        text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
        if(!lines.empty()) text = _("Or: ") + text;
        lines.emplace_back(text, holds(game, s, bit, deadline > 0 && left == 0));
    });
    const Uint32 lose = loseBits(game);
    if((lose & AllyBase) && s.allyExists) lines.emplace_back(_("Keep your ally's base standing"), s.allyBase);
    if(lose & PlayerBase) lines.emplace_back(_("Keep a building of your own"), s.playerBase);
    if((lose & TimeUp) && deadline > 0) lines.emplace_back(fmt::sprintf(_("Time left: %s"), clock), false);
    return lines;
}

std::vector<std::string> briefing(const INIFile& inifile) {
    std::vector<std::string> lines;
    const Uint32 win = static_cast<Uint32>(inifile.getIntValue("BASIC", "WinFlags", 0)) >> kFlagShift;
    const Uint32 lose = static_cast<Uint32>(inifile.getIntValue("BASIC", "LoseFlags", 0)) >> kFlagShift;
    if((win | lose) == 0) return lines;
    int quota = 0;
    for(const HOUSETYPE house : kHouseBits) {
        const std::string section = getHouseNameByNumber(house);
        if(inifile.getStringValue(section, "Brain", "") == "Team1") quota = std::max(quota, inifile.getIntValue(section, "Quota", 0));
    }
    const int seconds = inifile.getIntValue("BASIC", "TimeoutSeconds", 0);
    const std::string minutes = seconds % 60 == 0 ? fmt::sprintf(_("%d minutes"), seconds / 60)
        : fmt::sprintf(_("%d:%02d minutes"), seconds / 60, seconds % 60);
    eachWin(win, quota, minutes, [&](const std::string& text, Uint32) {
        lines.push_back((lines.empty() ? _("Goal: ") : _("Or ")) + text + ".");
    });
    if(lose & AllyBase) lines.push_back(_("Your ally must keep a base."));
    if(lose & PlayerBase) lines.push_back(_("You must keep a building."));
    if(lose & TimeUp) lines.push_back(fmt::sprintf(_("Time limit: %s."), minutes));
    return lines;
}

int scaleUnitDamage(int damage, Uint32 bulletID, Uint32 sourceItemID, const UnitBase& target) {
    if(damage <= 0 || !ModManager::instance().isMegaDriveContentActive()) return damage;

    // Map projectile + shooter to the exact Razor Missions R82 V25 damage table row (ROM 0x25C3A):
    // 0=SmallArms (row 0), 1=LightRocket (row 2), 2=HeavyRocket (row 3),
    // 3=CannonShell (row 16), 4=StingrayOrka and Rocket Turret (row 17), 5=SonicWave (row 20).
    int weaponClass = -1;
    if(sourceItemID == Unit_SonicTrike || sourceItemID == Unit_EliteOrnithopter
       || (bulletID == Bullet_TurretRocket && currentGame && currentGame->usesRazorUnitRules())) {    // the turret's rocket, too
        weaponClass = 4;
    } else {
        switch(bulletID) {
            case Bullet_ShellSmall:
                weaponClass = 0;
                break;
            case Bullet_SmallRocket:
            case Bullet_TurretRocket:
                weaponClass = 1;
                break;
            case Bullet_Rocket:
                weaponClass = 2;
                break;
            case Bullet_ShellMedium:
            case Bullet_ShellLarge:
            case Bullet_ShellTurret:
                weaponClass = 3;
                break;
            case Bullet_Sonic:
            case Bullet_SonicTrike:
                weaponClass = 5;
                break;
            default:
                return damage;
        }
    }

    // Map target unit to the exact 6 Mega Drive movement classes (UNIT_INFO + 0x3E):
    // 0=Foot, 1=Tracked, 2=Harvester, 3=Wheeled, 4=Air, 5=Sandworm.
    int targetClass = 1;
    const Uint32 itemID = target.getItemID();
    if(target.isAFlyingUnit()) {
        targetClass = 4;
    } else if(target.isInfantry()) {
        targetClass = 0;
    } else if(itemID == Unit_Harvester) {
        targetClass = 2;
    } else if(itemID == Unit_Sandworm || itemID == Unit_TameSandworm) {
        targetClass = 5;
    } else if(itemID == Unit_Trike || itemID == Unit_RaiderTrike || itemID == Unit_Quad
              || itemID == Unit_MCV || itemID == Unit_RocketTrike) {
        targetClass = 3;
    }

    // Default V25 ROM 0x25C3A multipliers (used if an older Razor save was loaded without INI).
    static constexpr int kDefaultV25[ObjectData::kRazorWeaponClasses][ObjectData::kRazorTargetClasses] = {
        { 1536,  64, 256, 256,   16, 256 }, // SmallArms    (row  0)
        {   64, 512, 256, 256, 1280, 256 }, // LightRocket  (row  2)
        {  192, 192, 256, 192,   16, 256 }, // HeavyRocket  (row  3)
        {   96, 256, 256, 384,   16, 256 }, // CannonShell  (row 16)
        {  256, 256, 256, 256,  128, 256 }, // StingrayOrka (row 17)
        {   64, 144, 144, 101,  144, 256 }, // SonicWave    (row 20)
    };
    int mult = kDefaultV25[weaponClass][targetClass];
    if(currentGame && currentGame->objectData.hasRazorDamageMultipliers) {
        mult = currentGame->objectData.razorDamageMultipliers[weaponClass][targetClass];
    }
    if(mult == 256) return damage;
    return static_cast<int>((static_cast<long long>(damage) * mult) >> 8);
}

static bool humanHouse(const House& house) {
    const auto& players = house.getPlayerList();
    return std::any_of(players.begin(), players.end(), [](const auto& player) { return player && player->getPlayerclass() == HUMANPLAYERCLASS; });
}

bool gasCanConvert(const UnitBase& target) {
    const Uint32 itemID = target.getItemID();
    if(!GasDeviationPolicy::eligibleTarget(itemID)) return false;
    if(!currentGame->usesRazorUnitRules()) return true;
    if(target.wasDeviated() || itemID == Unit_Carryall || itemID == Unit_Deviator || itemID == Unit_ChemicalSiegeTank) return false;
    // The squads an Atreides Palace calls are Fremen in the hack: the only Rocket Troopers that take no orders.
    if(itemID == Unit_Trooper && !target.isRespondable()) return false;
    return target.getOwner()->getHouseID() != HOUSE_FREMEN || (itemID != Unit_Trooper && itemID != Unit_EliteSiegeTank);
}

FixPoint gasChance(const UnitBase& target) {
    if(!currentGame->usesRazorUnitRules()) return GasDeviationPolicy::conversionChance();
    return FixPoint(humanHouse(*target.getOwner()) ? 85 : 255)/256;
}

} // namespace RazorMissionRules
