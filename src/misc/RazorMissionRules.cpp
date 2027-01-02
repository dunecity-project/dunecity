// SPDX-License-Identifier: GPL-2.0-or-later
#include <misc/RazorMissionRules.h>

#include <FileClasses/INIFile.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/TextManager.h>
#include <Explosion.h>
#include <Game.h>
#include <GameInitSettings.h>
#include <GasDeviationPolicy.h>
#include <House.h>
#include <Map.h>
#include <MissionObjectives.h>
#include <ObjectData.h>
#include <ScreenBorder.h>
#include <SoundPlayer.h>
#include <globals.h>
#include <misc/format.h>
#include <mod/ModManager.h>
#include <sand.h>
#include <units/UnitBase.h>
#include <units/Harvester.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>

namespace RazorMissionRules {

namespace {

constexpr Uint32 kEvaluateEveryCycles = 16;

/// ROM 0x6FDC schedules 0x1F728 every 10,800 frames. The saved game cycle and random generator are all the state
/// required: loading a save neither repeats the last growth nor postpones the next one. The imported mission
/// stores its own house/mission probability (0x24D74) and its original coordinate frame, including cropped maps.
void growSpice(Game& game) {
    constexpr Uint32 interval = 180000 / GAMESPEED_DEFAULT;
    if(!game.usesRazorUnitRules() || game.getGameCycleCount() % interval != 0) return;
    const auto& init = game.getGameInitSettings();
    const auto& data = init.getFiledata();
    auto input = data.empty() ? pFileManager->openCampaignFile(init.getFilename())
        : sdl2::RWops_ptr{SDL_RWFromConstMem(data.data(), static_cast<int>(data.size()))};
    if(!input) return;
    const INIFile mission(input.get());
    const int chance = mission.getIntValue("BASIC", "SpiceGrowthChance", 0);
    if(chance == 0 || game.randomGen.rand(0, 255) >= chance) return;
    const int mask = mission.getIntValue("BASIC", "SpiceGrowthCoordinateMask", 63);
    const int offset = mission.getIntValue("BASIC", "SpiceGrowthMapOffset", 1);
    Coord last = Coord::Invalid();
    for(int field = 0; field < 3; ++field) {
        Coord centre = Coord::Invalid();
        // 0x1F802 clamps rather than rerolling. Missions 2's 0x1F912 uses 127 and 121 instead of 63 and 57.
        for(int attempt = 0; attempt < 255; ++attempt) {
            const int x = std::clamp(game.randomGen.rand(0, 255) & mask, 7, mask - 6) - offset;
            const int y = std::clamp(game.randomGen.rand(0, 255) & mask, 7, mask - 6) - offset;
            if(currentGameMap->tileExists(x, y) && currentGameMap->getTile(x, y)->getType() == Terrain_Sand) {
                centre = Coord(x, y);
                break;
            }
        }
        if(!centre.isValid()) break;
        // 0xF47A: max(dx,dy)+min(dx,dy)/2, a coin flip on the perimeter, only bare sand, no dunes and no
        // replenishing existing fields. The last increment makes only the centre thick (0xEF10).
        for(int dy = -5; dy <= 5; ++dy) for(int dx = -5; dx <= 5; ++dx) {
            const int a = std::abs(dx), b = std::abs(dy);
            const int distance = std::max(a, b) + std::min(a, b) / 2;
            if(distance > 5 || (distance == 5 && (game.randomGen.rand(0, 255) & 1) == 0)) continue;
            const Coord at = centre + Coord(dx, dy);
            if(!currentGameMap->tileExists(at)) continue;
            auto* tile = currentGameMap->getTile(at);
            if(tile->getType() == Terrain_Sand) tile->setType(Terrain_Spice);
        }
        currentGameMap->getTile(centre)->setType(Terrain_ThickSpice);
        last = centre;
    }
    if(!last.isValid()) return;
    soundPlayer->playSoundAt(Sound_Bloom, last);
    // 0x1F790 wakes idle harvesters of every house, but never interrupts an order or a return to the refinery.
    for(UnitBase* unit : unitList) {
        auto* harvester = dynamic_cast<Harvester*>(unit);
        if(!harvester || !harvester->isActive() || harvester->isReturning() || harvester->isHarvesting()
           || (harvester->getAttackMode() != GUARD && harvester->getAttackMode() != STOP)) continue;
        if(harvester->getDestination() != harvester->getLocation()) continue;
        harvester->doSetAttackMode(GUARD);
        harvester->doMove2Pos(last, false);
    }
}
constexpr HOUSETYPE kHouseBits[] = {HOUSE_HARKONNEN, HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_FREMEN, HOUSE_SARDAUKAR};

Uint32 winBits(const Game& game) { return static_cast<Uint32>(game.winFlags) >> kFlagShift; }
Uint32 loseBits(const Game& game) { return static_cast<Uint32>(game.loseFlags) >> kFlagShift; }

int buildings(const House& house) {
    return house.getNumStructures() - house.getNumItems(Structure_Wall)
        - house.getNumItems(Structure_GunTurret) - house.getNumItems(Structure_RocketTurret);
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
    // Full Version asks for a quota of 0 in places.
    if((win & EnemyBaseQuota) && quota <= 0) { win &= ~EnemyBaseQuota; add(_("destroy every enemy building"), EnemyBaseQuota); }
    if((win & EnemyUnitsQuota) && quota <= 0) { win &= ~EnemyUnitsQuota; add(_("destroy every enemy unit"), EnemyUnitsQuota); }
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
    if(!active(game) || game.isGameFinished()) return;
    growSpice(game);
    if(game.getGameCycleCount() % kEvaluateEveryCycles != 0) return;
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

namespace {

/// Razor's rows of its damage table (ObjectData::kRazorWeaponKeys), by projectile and shooter; -1 for full damage.
int razorWeaponClass(Uint32 bulletID, Uint32 sourceItemID) {
    if(sourceItemID == Unit_SonicTrike || sourceItemID == Unit_EliteOrnithopter
       || (bulletID == Bullet_TurretRocket && currentGame && currentGame->usesRazorUnitRules())) return 4;   // the turret's rocket, too
    switch(bulletID) {
        case Bullet_ShellSmall:     return 0;
        case Bullet_SmallRocket:
        case Bullet_TurretRocket:   return 1;
        case Bullet_Rocket:         return 2;
        case Bullet_ShellMedium:
        case Bullet_ShellLarge:
        case Bullet_ShellTurret:    return 3;
        case Bullet_Sonic:
        case Bullet_SonicTrike:     return 5;
        default:                    return -1;
    }
}

/// Full Version's. The projectile alone decides, and for the two big rockets whether they burst on open sand (ROM 0x1C6AA).
int fullVersionWeaponClass(Uint32 bulletID, bool openSand) {
    switch(bulletID) {
        case Bullet_ShellSmall:     return 0;
        case Bullet_SmallRocket:    return 1;
        case Bullet_Rocket:         return openSand ? 6 : 2;
        case Bullet_TurretRocket:   return openSand ? 3 : 7;
        case Bullet_ShellMedium:
        case Bullet_ShellLarge:
        case Bullet_ShellTurret:    return 3;
        case Bullet_Sonic:          return 5;
        case Bullet_LargeRocket:    return 8;
        case Unit_Devastator:       return 9;       // what is left of a wreck going up (blowUpWreck)
        default:                    return -1;
    }
}

/// The six Mega Drive movement classes (UNIT_INFO + 0x3E): 0 foot, 1 tracked, 2 harvester, 3 wheeled, 4 air, 5 sandworm.
int targetClassOf(const UnitBase& target, MegaDriveHack hack) {
    const Uint32 itemID = target.getItemID();
    if(target.isAFlyingUnit()) return 4;
    if(target.isInfantry()) return 0;
    if(itemID == Unit_Harvester) return 2;
    if(itemID == Unit_Sandworm || itemID == Unit_TameSandworm) return 5;
    if(hack == MegaDriveHack::FullVersion) return itemID == Unit_ChemicalSiegeTank ? 2 : itemID == Unit_SonicTrike ? 3 : 1;
    return itemID == Unit_Trike || itemID == Unit_RaiderTrike || itemID == Unit_Quad
        || itemID == Unit_MCV || itemID == Unit_RocketTrike ? 3 : 1;
}

} // namespace

int scaleUnitDamage(int damage, Uint32 bulletID, Uint32 sourceItemID, const UnitBase& target, bool openSand) {
    const MegaDriveHack hack = ModManager::instance().getMegaDriveHack();
    if(damage <= 0 || hack == MegaDriveHack::None) return damage;
    const bool loaded = currentGame && currentGame->objectData.hasRazorDamageMultipliers;
    if(!loaded && hack != MegaDriveHack::Razor) return damage;      // this hack has no such table

    const int weaponClass = hack == MegaDriveHack::Razor ? razorWeaponClass(bulletID, sourceItemID)
                                                         : fullVersionWeaponClass(bulletID, openSand);
    if(weaponClass < 0) return damage;
    const int targetClass = targetClassOf(target, hack);

    // Razor's V25 multipliers (ROM 0x25C3A), for an older Razor save that was loaded without its INI.
    static constexpr int kDefaultV25[6][ObjectData::kRazorTargetClasses] = {
        { 1536,  64, 256, 256,   16, 256 }, // SmallArms    (row  0)
        {   64, 512, 256, 256, 1280, 256 }, // LightRocket  (row  2)
        {  192, 192, 256, 192,   16, 256 }, // HeavyRocket  (row  3)
        {   96, 256, 256, 384,   16, 256 }, // CannonShell  (row 16)
        {  256, 256, 256, 256,  128, 256 }, // StingrayOrka (row 17)
        {   64, 144, 144, 101,  144, 256 }, // SonicWave    (row 20)
    };
    const int mult = loaded ? currentGame->objectData.razorDamageMultipliers[weaponClass][targetClass]
                            : kDefaultV25[weaponClass][targetClass];
    if(mult == 256) return damage;
    return static_cast<int>((static_cast<long long>(damage) * mult) >> 8);
}

bool wreckBlows(int itemID) {
    if(!currentGame->usesRazorUnitRules() || currentGame->megaDriveRules().wreckBlast.count == 0) return false;
    // M3tro's unit table names all three.
    return itemID == Unit_Devastator || (ModManager::instance().getMegaDriveHack() == MegaDriveHack::FullVersion
                                         && (itemID == Unit_EliteLauncher || itemID == Unit_ChemicalSiegeTank));
}

void blowUpWreck(const UnitBase& wreck, const DeviationReward::Provenance& provenance) {
    const auto& blast = currentGame->megaDriveRules().wreckBlast;
    House* owner = currentGame->getHouse(wreck.getOwner()->getHouseID());
    const Coord middle = wreck.getCenterPoint();
    auto& random = currentGame->randomGen;
    const auto offset = [&] {
        const int far = random.rand(blast.offsetMin, blast.offsetMax)*TILESIZE/256;
        return random.rand(0, 1) != 0 ? far : -far;
    };
    for(int i = 0; i <= blast.count; ++i) {
        Coord at = middle;
        if(i > 0) {
            at.x += offset();
            at.y += offset();
        }
        const int damage = i == 0 ? random.rand(blast.centreMin, blast.centreMax) : random.rand(blast.min, blast.max);
        const auto picture = random.getRandOf({Explosion_Large1, Explosion_Large2});
        if(at.x < 0 || at.y < 0 || at.x >= currentGameMap->getSizeX()*TILESIZE || at.y >= currentGameMap->getSizeY()*TILESIZE) continue;
        // The middle one is the Death Hand's kind and reaches two tiles, the others reach one.
        currentGameMap->damage(wreck.getObjectID(), owner, at, i == 0 ? Uint32{Bullet_LargeRocket} : Uint32{Unit_Devastator}, damage,
                               i == 0 ? 2*TILESIZE : TILESIZE, false, true, NONE_ID, provenance);
        currentGame->getExplosionList().push_back(new Explosion(picture, at, owner->getHouseID()));
    }
    if(wreck.isVisible(owner->getTeamID())) {
        screenborder->shakeScreen(18);
        soundPlayer->playSoundAt(Sound_ExplosionLarge, wreck.getLocation());
    }
}

void blastUnits(const UnitBase& source, const ObjectBase* sabotaged, const Coord& at) {
    constexpr int razorCharge = 5000;      // 0x25DB2; the rules' 0 only says that no building stands it
    const int charge = currentGame->megaDriveRules().commandoBlast > 0 ? currentGame->megaDriveRules().commandoBlast : razorCharge;
    const bool wide = currentGame->ordinaryDamageMode() == OrdinaryDamagePolicy::Mode::Razor;
    const auto provenance = DeviationReward::liveProvenance(&source, source.getOwner());
    House* owner = currentGame->getHouse(source.getOwner()->getHouseID());
    std::set<Uint32> near;
    const Coord middle = at/TILESIZE;
    for(int y = middle.y - 2; y <= middle.y + 2; ++y) {
        for(int x = middle.x - 2; x <= middle.x + 2; ++x) {
            if(!currentGameMap->tileExists(x, y)) continue;
            const Tile* tile = currentGameMap->getTile(x, y);
            near.insert(tile->getAirUnitList().begin(), tile->getAirUnitList().end());
            near.insert(tile->getInfantryList().begin(), tile->getInfantryList().end());
            near.insert(tile->getNonInfantryGroundObjectList().begin(), tile->getNonInfantryGroundObjectList().end());
        }
    }
    for(const Uint32 id : near) {
        auto* unit = dynamic_cast<UnitBase*>(currentGame->getObjectManager().getObject(id));
        if(unit == nullptr || unit == &source || unit == sabotaged || unit->getHealth() <= 0
           || isSandwormUnit(unit->getItemID()) || unit->getItemID() == Unit_Frigate) continue;
        const int distance = OrdinaryDamagePolicy::distance(unit->getCenterPoint(), at);
        if(!OrdinaryDamagePolicy::withinBlast(distance)) continue;
        const int damage = charge >> (wide ? OrdinaryDamagePolicy::razorBand(distance) : OrdinaryDamagePolicy::band(distance));
        unit->handleDamage(damage, source.getObjectID(), owner, provenance);
    }
}

static bool humanHouse(const House& house) {
    const auto& players = house.getPlayerList();
    return std::any_of(players.begin(), players.end(), [](const auto& player) { return player && player->getPlayerclass() == HUMANPLAYERCLASS; });
}

bool gasCanConvert(const UnitBase& target) {
    const Uint32 itemID = target.getItemID();
    if(!GasDeviationPolicy::eligibleTarget(itemID)) return false;
    if(!currentGame->usesRazorUnitRules()) return true;
    if(isSandwormUnit(itemID)) return false;
    const MegaDriveHack hack = ModManager::instance().getMegaDriveHack();
    if(target.wasDeviated() || hackUnitResistsGas(hack, itemID)) return false;
    const bool troopers = itemID == Unit_Trooper || itemID == Unit_Troopers;
    // The squads an Atreides Palace calls are Fremen in the hack: the only Rocket Troopers that take no orders.
    if(troopers && !target.isRespondable()) return false;
    return target.getOwner()->getHouseID() != HOUSE_FREMEN || (!troopers && itemID != Unit_EliteSiegeTank);
}

FixPoint gasChance(const UnitBase& target) {
    if(!currentGame->usesRazorUnitRules()) return GasDeviationPolicy::conversionChance();
    const MegaDriveRules& rules = currentGame->megaDriveRules();
    const auto& chance = humanHouse(*target.getOwner()) ? rules.gasOnHuman : rules.gasOnComputer;
    return FixPoint(chance[std::clamp<int>(target.getOwner()->getHouseID(), 0, static_cast<int>(chance.size()) - 1)])/256;
}

} // namespace RazorMissionRules
