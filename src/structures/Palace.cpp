#include <DynastyProjectile.h>
#include <players/AIDecisionLog.h>
/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <structures/Palace.h>
#include <Achievements/AchievementEvents.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <House.h>
#include <Game.h>
#include <Map.h>
#include <Bullet.h>
#include <SoundPlayer.h>

#include <players/HumanPlayer.h>
#include <players/QuantBot.h>
#include <mod/ModManager.h>

#include <units/InfantryBase.h>
#include <units/UnitBase.h>
#include <units/Trooper.h>
#include <units/Saboteur.h>
#include <units/SandWorm.h>
#include <units/PalaceWormRules.h>

#include <GUI/ObjectInterfaces/PalaceInterface.h>

#define PALACE_DEATHHAND_WEAPONDAMAGE       DynastyProjectile::deathHandDamage

namespace {
const QuantBot* palaceHonestIssuer(const House* house) {
    const int issuer = currentGame->getQuantBotMissionAuthority().scopedIssuer();
    const auto* player = issuer >= 0 && issuer < Player::OBSERVER_PLAYER_ID
        ? currentGame->getPlayerByID(Uint8(issuer)) : nullptr;
    const auto* bot = dynamic_cast<const QuantBot*>(player);
    return bot && bot->honestEnemyKnowledgeActive() && currentGame->canPlayerControlHouse(bot->getHouse(), house)
        ? bot : nullptr;
}
bool palaceTimingHeld(const House* house) {
    if (const auto* bot = palaceHonestIssuer(house)) return !bot->palaceWeaponDue();
    for (const auto& player : house->getPlayerList())
        if (const auto* bot = dynamic_cast<const QuantBot*>(player.get()); bot && !bot->palaceWeaponDue(false))
            return true;
    return false;
}
QuantBot::PalaceGoal palaceControllerTarget(const House* house) {
    if (const auto* bot = palaceHonestIssuer(house))
        return bot->palaceValueTarget();
    // No accepted QuantBot command: preserve the configured legacy summon policy, without claiming authority.
    for (const auto& controller : house->getPlayerList())
        if (const auto* bot = dynamic_cast<const QuantBot*>(controller.get()))
            if (const auto goal = bot->palaceValueTarget(false); goal.id != NONE_ID) return goal;
    return {};
}
void directPalaceSummon(UnitBase* unit, const QuantBot::PalaceGoal& target) {
    if (target.id == NONE_ID) return;
    const Coord goal = target.closestPoint(unit->getLocation());
    unit->doHuntToward(goal.x, goal.y);
}
Uint32 palaceSpawnTarget(const UnitBase* unit, const QuantBot::PalaceGoal& goal) {
    if (goal.id != NONE_ID) return goal.id;
    const auto* target = unit->getTarget();
    return target ? target->getObjectID() : NONE_ID;
}
void recordPalaceSpawn(const Palace* palace, UnitBase* unit, Uint32 target) {
    if (!AITelemetry::log().enabled()) return;
    AITelemetry::log().write(currentGame->getGameCycleCount(), palace->getOwner()->getHouseID(), -1,
        "palace_unit_spawned", AITelemetry::Record().set("palace", palace->getObjectID())
            .set("unit", unit->getObjectID()).set("item", unit->getItemID())
            .set("x", unit->getX()).set("y", unit->getY())
            .set("destination_x", unit->getDestination().x).set("destination_y", unit->getDestination().y)
            .set("target", target));
}
bool usesTamePalaceWorm() {
    return ModManager::instance().isMegaDriveContentActive()
        && ModManager::instance().supportsItem(Unit_TameSandworm);
}
}

Palace::Palace(House* newOwner) : StructureBase(newOwner) {
    Palace::init();

    setHealth(getMaxHealth());
    specialWeaponTimer = getMaxSpecialWeaponTimer();
    if(ModManager::instance().isMegaDriveContentActive()) {
        const auto& waits = currentGame->megaDriveRules().palaceFirstWait;
        if(const int seconds = waits[std::clamp(owner->getHouseID(), 0, static_cast<int>(waits.size()) - 1)])
            specialWeaponTimer = MILLI2CYCLES(seconds*1000);
    }

    // TODO: Special weapon is available immediately but AI uses it only after first visual contact
    //specialTimer = 1; // we want the special weapon to be immediately ready
}

Palace::Palace(InputStream& stream) : StructureBase(stream) {
    Palace::init();

    specialWeaponTimer = stream.readSint32();


}

void Palace::init() {
    itemID = Structure_Palace;
    owner->incrementStructures(itemID);

    structureSize.x = 3;
    structureSize.y = 3;

    graphicID = ObjPic_Palace;
    graphic = pGFXManager->getObjPic(graphicID,getOwner()->getHouseID());
    numImagesX = 4;
    numImagesY = 1;
    firstAnimFrame = 2;
    lastAnimFrame = 3;

    canAttackStuff = true;
}

Palace::~Palace() = default;

void Palace::setOriginalHouseID(int houseID) {
    if(houseID != originalHouseID) {
        StructureBase::setOriginalHouseID(houseID);
        if(ModManager::instance().isTornieFamilyContentActive()) specialWeaponTimer = getMaxSpecialWeaponTimer();
    }
}

void Palace::save(OutputStream& stream) const {
    StructureBase::save(stream);
    stream.writeSint32(specialWeaponTimer);
}

ObjectInterface* Palace::getInterfaceContainer() {
    if(mayShowOwnerInterface()) {
        return PalaceInterface::create(objectID);
    } else {
        return DefaultObjectInterface::create(objectID);
    }
}

void Palace::handleSpecialClick() {
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_PALACE_SPECIALWEAPON,objectID));
}

void Palace::handleDeathhandClick(int xPos, int yPos) {
    if (currentGameMap->tileExists(xPos, yPos)) {
        currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_PALACE_DEATHHAND,objectID, (Uint32) xPos, (Uint32) yPos));
    }
}

int Palace::getSpecialWeaponCooldownForHouse(int houseID) {
    const auto house = static_cast<HOUSETYPE>(houseID);
    const bool tornie = ModManager::instance().isTornieFamilyContentActive();
    if(ModManager::instance().isMegaDriveContentActive()) {
        const auto& waits = currentGame->megaDriveRules().palaceWait;
        if(const int seconds = waits[std::clamp(houseID, 0, static_cast<int>(waits.size()) - 1)]) return MILLI2CYCLES(seconds*1000);
    }
    if (tornie && !ModManager::instance().isTornieFamilyLiteContentActive()
        && getHouseFactionIdentity(house) == HOUSE_REBELS)
        return MILLI2CYCLES(7*60*1000 + 30*1000);
    if (houseID == HOUSE_HARKONNEN || houseID == HOUSE_SARDAUKAR
        || (tornie && (isHouseFaction(house, HOUSE_WILDSPADE)
            || (ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled()
                && isHouseFaction(house, HOUSE_KLESHMERSH)))))
        return MILLI2CYCLES(10*60*1000);
    return MILLI2CYCLES(5*60*1000);
}

bool Palace::usesTornieMainRebelsCooldown() const {
    return ModManager::instance().isTornieFamilyContentActive()
        && !ModManager::instance().isTornieFamilyLiteContentActive()
        && getHouseFactionIdentity(static_cast<HOUSETYPE>(getTechnologyHouseID())) == HOUSE_REBELS;
}

bool Palace::usesTornieMainRebelsRandomSpecial() const {
    return usesTornieMainRebelsCooldown();
}

Palace::TornieRebelsSpecialWeapon Palace::getTornieMainRebelsSpecialWeapon() const {
    if(!usesTornieMainRebelsRandomSpecial() || specialWeaponTimer >= 0) {
        return TornieRebelsSpecialWeapon::None;
    }

    const Sint32 encodedWeapon = -specialWeaponTimer;
    if(encodedWeapon < static_cast<Sint32>(TornieRebelsSpecialWeapon::Missile)
       || encodedWeapon > static_cast<Sint32>(TornieRebelsSpecialWeapon::Napalm)) {
        return TornieRebelsSpecialWeapon::None;
    }

    return static_cast<TornieRebelsSpecialWeapon>(encodedWeapon);
}

/// Tournament Edition's Fremen go where the player points (ROM 0x13E76).
bool Palace::sendsFremen() const {
    return ModManager::instance().getMegaDriveHack() == MegaDriveHack::TournamentEdition
        && getHouseFallbackHouse(static_cast<HOUSETYPE>(getTechnologyHouseID())) == HOUSE_ATREIDES;
}

bool Palace::usesTargetedSpecialWeapon() const {
    if(usesKleshmershNapalm()) return true;
    if(usesTornieMainRebelsRandomSpecial()) {
        return getTornieMainRebelsSpecialWeapon() == TornieRebelsSpecialWeapon::Missile;
    }

    const HOUSETYPE palaceHouse = getHouseFallbackHouse(static_cast<HOUSETYPE>(getTechnologyHouseID()));
    return palaceHouse == HOUSE_HARKONNEN || palaceHouse == HOUSE_SARDAUKAR || sendsFremen();
}

void Palace::selectTornieMainRebelsSpecialWeapon() {
    const Sint32 selectedWeapon = currentGame->randomGen.rand(
        static_cast<Sint32>(TornieRebelsSpecialWeapon::Missile),
        static_cast<Sint32>(ModManager::instance().isTornieFamilyContentActive()
            && ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled()
            ? TornieRebelsSpecialWeapon::Napalm : TornieRebelsSpecialWeapon::Ornithopters));
    specialWeaponTimer = -selectedWeapon;
}

bool Palace::usesGuestWildspadeOrnithopterStrike() const {
    return ModManager::instance().isTornieFamilyContentActive()
        && isHouseFaction(static_cast<HOUSETYPE>(getTechnologyHouseID()), HOUSE_WILDSPADE);
}

bool Palace::usesKleshmershNapalm() const {
    return ModManager::instance().isTornieFamilyContentActive()
        && ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled()
        && (isHouseFaction(static_cast<HOUSETYPE>(getTechnologyHouseID()), HOUSE_KLESHMERSH)
            || getTornieMainRebelsSpecialWeapon() == TornieRebelsSpecialWeapon::Napalm);
}

bool Palace::usesPalaceWorm() const {
    if(currentGame == nullptr) return false;
    // Mega Drive hacks with Unit_TameSandworm (Razor, Full Version): the Fremen palace calls tame worms.
    // Tournament Edition has no Unit_TameSandworm and falls through to the standard Fremen Palace worm.
    if(usesTamePalaceWorm()) return getTechnologyHouseID() == HOUSE_FREMEN;
    if(!currentGame->getGameInitSettings().getGameOptions().fremenPalaceWorm) return false;
    // The Tornie family keeps its own Palace rules (and has its own tame worm).
    if(ModManager::instance().isTornieFamilyContentActive()) return false;
    return getHouseFallbackHouse(static_cast<HOUSETYPE>(getTechnologyHouseID())) == HOUSE_FREMEN;
}

Sandworm* Palace::findPalaceWorm(const House* house) {
    for(auto* unit : unitList) {
        if(unit->getItemID() != Unit_Sandworm || unit->getOwner() != house) continue;
        auto* worm = static_cast<Sandworm*>(unit);
        if(worm->isPalaceWorm() && worm->isActive()) return worm;
    }
    return nullptr;
}

int Palace::countPalaceWorms(const House* house) {
    if(usesTamePalaceWorm()) return house->getNumItems(Unit_TameSandworm);
    int out = 0;
    for(const auto* unit : unitList) {
        if(unit->getItemID() != Unit_Sandworm || unit->getOwner() != house) continue;
        const auto* worm = static_cast<const Sandworm*>(unit);
        if(worm->isPalaceWorm() && worm->isActive()) ++out;
    }
    return out;
}

int Palace::wormsPerPalace(const House* house) {
    if(!usesTamePalaceWorm()) return PalaceWorm::kWormsPerPalace;
    if(!currentGame->usesRazorUnitRules()) return 3;
    // Fewer the more worms the house has already.
    const auto& worms = currentGame->megaDriveRules().palaceWorms;
    return worms[std::min<size_t>(house->getNumItems(Unit_TameSandworm), worms.size() - 1)];
}

bool Palace::palaceWormsAllOut(const House* house) {
    if(house == nullptr) return true;
    if(usesTamePalaceWorm() && currentGame->usesRazorUnitRules()) return house->isUnitLimitReached(Unit_TameSandworm);
    return countPalaceWorms(house) >= house->getNumItems(Structure_Palace) * wormsPerPalace(house);
}

bool Palace::usesLightVehicleCall() const {
    const HOUSETYPE originalHouse = static_cast<HOUSETYPE>(getTechnologyHouseID());

    if(ModManager::instance().isTornieFamilyContentActive()
       && isHouseFaction(originalHouse, HOUSE_THARPIQUE)) {
        return true;
    }
    if(usesKleshmershNapalm()) {
        return false;
    }
    if(usesGuestWildspadeOrnithopterStrike()) {
        return false;
    }

    const HOUSETYPE fallbackHouse = getHouseFallbackHouse(originalHouse);
    return fallbackHouse == HOUSE_NEUTRAL || fallbackHouse == HOUSE_REBELS;
}

void Palace::doSpecialWeapon() {
    if(!isSpecialWeaponReady()) {
        return;
    }

    const HOUSETYPE originalHouse = static_cast<HOUSETYPE>(getTechnologyHouseID());
    if(usesKleshmershNapalm()) return; // The target is selected through doLaunchDeathhand.
    if(usesTornieMainRebelsRandomSpecial()) {
        bool activated = false;
        switch(getTornieMainRebelsSpecialWeapon()) {
            case TornieRebelsSpecialWeapon::Missile:
            case TornieRebelsSpecialWeapon::Napalm:
                // The missile is launched through doLaunchDeathhand after selecting a target.
                return;

            case TornieRebelsSpecialWeapon::Fremen:
                activated = callFremen();
                break;

            case TornieRebelsSpecialWeapon::Saboteur:
                activated = spawnSaboteur();
                break;

            case TornieRebelsSpecialWeapon::LightVehicles:
                activated = callLightVehicles();
                break;

            case TornieRebelsSpecialWeapon::Ornithopters:
                activated = callOrnithopterStrike();
                break;

            case TornieRebelsSpecialWeapon::None:
            default:
                return;
        }

        if(activated) {
            specialWeaponTimer = getMaxSpecialWeaponTimer();
            AchievementEvents::palace(getOwner());
        }
        return;
    }

    if(usesGuestWildspadeOrnithopterStrike()) {
        if(callOrnithopterStrike()) {
            specialWeaponTimer = getMaxSpecialWeaponTimer();
            AchievementEvents::palace(getOwner());
        }
        return;
    }


    if(usesLightVehicleCall()) {
        if(callLightVehicles()) {
            specialWeaponTimer = getMaxSpecialWeaponTimer();
            AchievementEvents::palace(getOwner());
        }
        return;
    }

    switch (getHouseFallbackHouse(originalHouse)) {
        case HOUSE_HARKONNEN:
        case HOUSE_SARDAUKAR: {
            // wrong house (see DoLaunchDeathhand)
            return;
        } break;

        case HOUSE_ATREIDES:
        case HOUSE_FREMEN: {
            if(usesPalaceWorm() ? summonPalaceWorm() : callFremen()) {
                specialWeaponTimer = getMaxSpecialWeaponTimer();
                AchievementEvents::palace(getOwner());
            }
        } break;

        case HOUSE_ORDOS:
        case HOUSE_MERCENARY: {
            if(spawnSaboteur()) {
                specialWeaponTimer = getMaxSpecialWeaponTimer();
                AchievementEvents::palace(getOwner());
            }
        } break;

        case HOUSE_NEUTRAL:
        case HOUSE_REBELS: {
            if(callLightVehicles()) {
                specialWeaponTimer = getMaxSpecialWeaponTimer();
                AchievementEvents::palace(getOwner());
            }
        } break;

        default: {
            SDL_Log("PALACE: Ignoring special weapon for unsupported house %d", getTechnologyHouseID());
            return;
        } break;
    }
}

void Palace::doLaunchDeathhand(int x, int y) {
    if(!isSpecialWeaponReady()) {
        return;
    }

    if(!usesTargetedSpecialWeapon()) {
        // This command is valid for Harkonnen/Sardaukar or Tornie's revealed missile.
        return;
    }

    if(sendsFremen()) {
        if(callRazorSquads(Coord(x, y))) {
            specialWeaponTimer = getMaxSpecialWeaponTimer();
            AchievementEvents::palace(getOwner());
        }
        return;
    }

    Coord centerPoint = getCenterPoint();
    Coord dest(x*TILESIZE+TILESIZE/2, y*TILESIZE+TILESIZE/2);
    if(!ModManager::instance().isMegaDriveContentActive() || currentGame->megaDriveRules().deathHandScatters) {
        // Dynasty scatters by up to ten tiles, rejects out-of-map scatter, then
        // encodes the chosen tile (so the final destination is its centre).
        int radius = currentGame->randomGen.rand(0, 255);
        while(radius > 160) radius /= 2;
        const int direction = currentGame->randomGen.rand(0, 255);
        const Coord scattered = dest + Coord(
            (DynastyProjectile::k_stepX[direction]*radius/128)*4,
            -(DynastyProjectile::k_stepY[direction]*radius/128)*4);
        if(scattered.x >= 0 && scattered.y >= 0 && scattered.x < currentGameMap->getSizeX()*TILESIZE
           && scattered.y < currentGameMap->getSizeY()*TILESIZE) {
            dest = Coord(scattered.x/TILESIZE*TILESIZE+TILESIZE/2, scattered.y/TILESIZE*TILESIZE+TILESIZE/2);
        }
    }

    AITelemetry::log().write(currentGame->getGameCycleCount(), owner->getHouseID(), -1, "palace_missile_launched",
        AITelemetry::Record().set("palace", objectID).set("aim_x", x).set("aim_y", y)
            .set("destination_x_pixels", dest.x).set("destination_y_pixels", dest.y));
    const bool napalm = usesKleshmershNapalm();
    int damage = napalm ? PALACE_DEATHHAND_WEAPONDAMAGE/2 : PALACE_DEATHHAND_WEAPONDAMAGE;
    if(ModManager::instance().isMegaDriveContentActive()) damage = currentGame->megaDriveRules().deathHandCentre;
    if(ModManager::instance().isTornieFamilyContentActive()) damage = owner->radarAttackDamage(Structure_Palace, damage);
    bulletList.push_back(new Bullet(objectID, &centerPoint, &dest, napalm ? Bullet_Napalm : Bullet_LargeRocket, damage, false, nullptr));
    AchievementEvents::missile(getOwner());
    if(!soundPlayer->playModAttackSoundAt(itemID, getLocation())) soundPlayer->playSoundAt(Sound_Rocket, getLocation());

    if(getOwner() != pLocalHouse) {
        currentGame->addToNewsTicker(_("@DUNE.ENG|81#Missile is approaching"));
        soundPlayer->playVoice(MissileApproaching, currentGame->getInterfaceHouseID());
    }

    specialWeaponTimer = getMaxSpecialWeaponTimer();
    AchievementEvents::palace(getOwner());

}

void Palace::updateStructureSpecificStuff() {
    bool becameReady = false;

    if(specialWeaponTimer > 0) {
        --specialWeaponTimer;
        becameReady = specialWeaponTimer <= 0;
    } else if(specialWeaponTimer == 0 && usesTornieMainRebelsRandomSpecial()) {
        // Upgrade an already-ready Palace from an older save to the random Tornie ability.
        becameReady = true;
    }

    if(!becameReady) {
        return;
    }

    if(usesTornieMainRebelsRandomSpecial()) {
        selectTornieMainRebelsSpecialWeapon();
    } else {
        specialWeaponTimer = 0;
    }
    if (AITelemetry::log().enabled())
        AITelemetry::log().write(currentGame->getGameCycleCount(), owner->getHouseID(), -1, "palace_ready",
            AITelemetry::Record().set("palace", objectID).set("targeted", usesTargetedSpecialWeapon() ? 1 : 0));

    if(getOwner() == pLocalHouse) {
        currentGame->addToNewsTicker(_("Palace is ready"));
    } else if(getOwner()->isAI() && !usesTargetedSpecialWeapon() && !palaceTimingHeld(getOwner())) {
        doSpecialWeapon();
    }
}

/// A free sand tile at random over the whole map, or an invalid one: count them row by row, draw one ordinal
/// from the match's random generator, then rescan to that tile. Two map passes once a charge, no heap.
static Coord randomFreeSand() {
    const auto freeSand = [](const Tile* tile) {
        return !tile->isRock() && !tile->hasAnUndergroundUnit() && !tile->hasAGroundObject();
    };
    int candidates = 0;
    for(int y = 0; y < currentGameMap->getSizeY(); ++y)
        for(int x = 0; x < currentGameMap->getSizeX(); ++x)
            if(freeSand(currentGameMap->getTile(x, y))) ++candidates;
    if(candidates == 0) return Coord::Invalid();
    int ordinal = currentGame->randomGen.rand(0, candidates - 1);
    for(int y = 0; y < currentGameMap->getSizeY(); ++y)
        for(int x = 0; x < currentGameMap->getSizeX(); ++x)
            if(freeSand(currentGameMap->getTile(x, y)) && ordinal-- == 0) return Coord(x, y);
    return Coord::Invalid();
}

/// Sends a summoned squad out against the enemy; it takes no orders.
static void sendSummoned(const Palace* palace, UnitBase* fighter, const QuantBot::PalaceGoal& valuedTarget) {
    fighter->doSetAttackMode(HUNT);
    fighter->setRespondable(false);

    const StructureBase* closestStructure = fighter->findClosestTargetStructure();
    if(closestStructure) {
        Coord closestPoint = closestStructure->getClosestPoint(fighter->getLocation());
        fighter->setGuardPoint(closestPoint);
        fighter->setDestination(closestPoint);
    } else {
        const UnitBase* closestUnit = fighter->findClosestTargetUnit();
        if(closestUnit) {
            fighter->setGuardPoint(closestUnit->getLocation());
            fighter->setDestination(closestUnit->getLocation());
        }
    }
    directPalaceSummon(fighter, valuedTarget);
    recordPalaceSpawn(palace, fighter, palaceSpawnTarget(fighter, valuedTarget));
}

/// The Mega Drive hacks (ROM 0x12A1C): Rocket Troopers squads round a random sand tile with several times their hit points.
/// Razor sends four; the others fewer the more Fremen there are, and now and then a single man instead of a squad.
/// They belong to the Atreides' Fremen allies and no unit limit holds them back; on a map without those, to the owner.
/// \param aim  the tile the player pointed at, if the hack asks for one: they attack the enemy there, or go there
bool Palace::callRazorSquads(const Coord& aim) {
    const Coord spot = randomFreeSand();
    const auto valuedTarget = palaceControllerTarget(getOwner());
    House* fremen = currentGame->getHouse(HOUSE_FREMEN);
    if(fremen != nullptr && (fremen == getOwner() || fremen->getTeamID() != getOwner()->getTeamID())) fremen = nullptr;
    const MegaDriveRules& rules = currentGame->megaDriveRules();
    const bool tournament = ModManager::instance().getMegaDriveHack() == MegaDriveHack::TournamentEdition;
    const ObjectBase* aimedAt = nullptr;
    if(aim.isValid() && currentGameMap->tileExists(aim) && currentGameMap->getTile(aim)->hasAGroundObject()) {
        aimedAt = currentGameMap->getTile(aim)->getGroundObject();
        if(aimedAt->getOwner()->getTeamID() == getOwner()->getTeamID()) aimedAt = nullptr;
    }
    // Tournament Edition counts the Troopers of the Palace's owner (0x13DC4).
    const House* called = fremen != nullptr && !tournament ? fremen : getOwner();
    const int here = called->getNumItems(Unit_Trooper) + called->getNumItems(Unit_Troopers);
    const int squads = rules.palaceSquads[std::min<size_t>(here, rules.palaceSquads.size() - 1)];
    if(squads == 0) return true;    // enough of them already: the call is spent all the same (1993 ROM 0x22FFC)
    int spawned = 0;
    // ROM 0x12AA0 brackets Palace creation with the unit-limit exemption at $C1AE.
    for(int i = 0; i < squads && spot.isValid(); ++i) {
        // Where a squad is a unit of its own, one call in four brings a single man (0x252F6).
        int item = Unit_Trooper;
        if(currentGame->fieldsSquads()) {
            const int draw = currentGame->randomGen.rand(0, 3);
            // One in four is an Orka in Tournament Edition (0x13DEC).
            item = draw == 1 ? Unit_Trooper : draw == 3 && tournament ? Unit_EliteOrnithopter : Unit_Troopers;
        }
        UnitBase* squad = fremen != nullptr ? fremen->createUnit(item)
                                            : getOwner()->createUnit(item, false, getTechnologyHouseID());
        const Coord around(spot.x + currentGame->randomGen.rand(-1, 1), spot.y + currentGame->randomGen.rand(-1, 1));
        const Coord place = currentGameMap->findDeploySpot(squad, around, currentGame->randomGen);
        if(place.isInvalid() || !currentGameMap->tileExists(place)) {
            squad->cancelDeployment();
            break;
        }
        squad->deploy(place);
        squad->multiplyHealth(rules.palaceSquadHealth);
        sendSummoned(this, squad, valuedTarget);
        if(aimedAt != nullptr && squad->canAttack(aimedAt)) squad->doAttackObject(aimedAt, true);
        else if(aim.isValid() && squad->isAGroundUnit()) squad->doHuntToward(aim.x, aim.y);
        ++spawned;
    }
    if(spawned == 0 && getOwner() == pLocalHouse) currentGame->addToNewsTicker(_("Unable to spawn Fremen"));
    return spawned > 0;
}

bool Palace::callFremen() {
    if(currentGame->usesRazorUnitRules()) return callRazorSquads();

    if(getOwner()->isUnitLimitReached(Unit_Trooper)) {
        if(getOwner() == pLocalHouse) {
            currentGame->addToNewsTicker(_("Unit limit reached"));
        }
        return false;
    }

    int count = 0;
    int x;
    int y;
    do {
        x = currentGame->randomGen.rand(1, currentGameMap->getSizeX()-2);
        y = currentGame->randomGen.rand(1, currentGameMap->getSizeY()-2);
    } while((currentGameMap->getTile(x-1, y-1)->hasAGroundObject()
            || currentGameMap->getTile(x, y-1)->hasAGroundObject()
            || currentGameMap->getTile(x+1, y-1)->hasAGroundObject()
            || currentGameMap->getTile(x-1, y)->hasAGroundObject()
            || currentGameMap->getTile(x, y)->hasAGroundObject()
            || currentGameMap->getTile(x+1, y)->hasAGroundObject()
            || currentGameMap->getTile(x-1, y+1)->hasAGroundObject()
            || currentGameMap->getTile(x, y+1)->hasAGroundObject()
            || currentGameMap->getTile(x+1, y+1)->hasAGroundObject())
            && (count++ <= 1000));

    if(count < 1000) {

        int spawned = 0;
        const auto valuedTarget = palaceControllerTarget(getOwner());
        for(int numFremen = 0; numFremen < 15; numFremen++) {
            if(currentGame->randomGen.rand(0, 5) == 0) {
                continue;
            }

            if(getOwner()->isUnitLimitReached(Unit_Trooper)) {
                break;
            }

            Trooper *pFremen = static_cast<Trooper*>(getOwner()->createUnit(Unit_Trooper, false, getTechnologyHouseID()));
            if(pFremen == nullptr) {
                break;
            }

            int i;
            int j;
            do {
                i = currentGame->randomGen.rand(-1, 1);
                j = currentGame->randomGen.rand(-1, 1);
            } while (!currentGameMap->getTile(x + i, y + j)->infantryNotFull());

            Coord deployPos(x + i, y + j);
            if(currentGameMap->getTile(deployPos)->isSpiceBloom()) {
                deployPos = currentGameMap->findDeploySpot(pFremen, deployPos, currentGame->randomGen);
            }
            pFremen->deploy(deployPos);

            sendSummoned(this, pFremen, valuedTarget);
            ++spawned;
        }

        return spawned > 0;
    } else {
        if(getOwner() == pLocalHouse) {
            currentGame->addToNewsTicker(_("Unable to spawn Fremen"));
        }

        return false;
    }
}

/**
    The Fremen Palace worm (include/units/PalaceWormRules.h): it surfaces on a free sand tile chosen
    at random over the whole map (no rock, no worm underneath, no ground object; the match's random
    generator, so every player picks the same tile) and waits in Guard for a human owner's orders. An
    AI owner's worm hunts, and a QuantBot owner takes it over in QuantBot::managePalaceWorm. With a
    worm out for every Palace the house owns, or no free sand on the map, nothing happens and the
    Palace keeps its charge.
*/
bool Palace::summonPalaceWorm() {
    if(palaceWormsAllOut(getOwner())) {
        if(getOwner() == pLocalHouse) currentGame->addToNewsTicker(_("The worm is still out"));
        return false;
    }
    const bool tame = usesTamePalaceWorm();
    const auto summonOne = [&]() -> Sandworm* {
        const Coord spot = randomFreeSand();
        if(spot.isInvalid()) return nullptr;
        Sandworm* worm = tame ? static_cast<Sandworm*>(getOwner()->createUnit(Unit_TameSandworm))
                              : Sandworm::createPalaceWorm(getOwner());
        worm->deploy(spot);
        // An AI house's worm hunts from the start: an AI Player has no orders for it, and QuantBot
        // sets its own on its next pass (QuantBot::managePalaceWorm).
        if(getOwner()->isAI()) worm->doSetAttackMode(HUNT);
        SDL_Log("PALACE_WORM: event=summoned house=%d object=%u x=%d y=%d palace=%u cycle=%u", getOwner()->getHouseID(),
                worm->getObjectID(), spot.x, spot.y, objectID, currentGame->getGameCycleCount());
        recordPalaceSpawn(this, worm, NONE_ID);
        return worm;
    };
    int summoned = 0;
    const int worms = wormsPerPalace(getOwner());
    for(int i = 0; i < worms && !palaceWormsAllOut(getOwner()) && summonOne() != nullptr; ++i) ++summoned;
    if(summoned == 0) {
        if(getOwner() == pLocalHouse) currentGame->addToNewsTicker(_("No sand for the worm"));
        return false;
    }
    if(getOwner() == pLocalHouse) {
        currentGame->addToNewsTicker(_("The worm has come"));
    } else {
        // Every other player hears the worm sign, as a wild worm's prey does.
        soundPlayer->playVoice(WarningWormSign, currentGame->getInterfaceHouseID());
    }
    return true;
}

bool Palace::spawnSaboteur() {
    if(!currentGame->usesRazorUnitRules() && getOwner()->isUnitLimitReached(Unit_Saboteur)) {
        if(getOwner() == pLocalHouse) {
            currentGame->addToNewsTicker(_("Unit limit reached"));
        }
        return false;
    }

    Saboteur* saboteur = static_cast<Saboteur*>(getOwner()->createUnit(Unit_Saboteur, false, getTechnologyHouseID()));
    if(saboteur == nullptr) {
        return false;
    }

    Coord spot = currentGameMap->findDeploySpot(saboteur, getLocation(), currentGame->randomGen, getDestination(), getStructureSize());
    if(spot.isInvalid() || !currentGameMap->tileExists(spot)) {
        saboteur->cancelDeployment();
        if(getOwner() == pLocalHouse) {
            currentGame->addToNewsTicker(_("Unable to spawn Saboteur"));
        }
        return false;
    }

    saboteur->deploy(spot);

    // A released Saboteur goes for the nearest enemy building or vehicle on its own, whoever
    // owns the Palace (Saboteur::findTarget()). A human owner can still order it somewhere else. With
    // the match rule off (the rule up to 1.0.876) only an AI house's Saboteur hunts.
    // In the Mega Drive hacks a player's goes for the target the Palace was given, or waits for orders.
    const bool waits = !getOwner()->isAI() && currentGame->usesRazorUnitRules();
    const bool hunts = getOwner()->isAI()
        || (!waits && currentGame->getGameInitSettings().getGameOptions().saboteurHunt);
    if(hunts) saboteur->doSetAttackMode(HUNT);
    if(waits) {
        saboteur->doSetAttackMode(GUARD);
        if(const Coord aim = getDestination(); currentGameMap->tileExists(aim)) {
            const Tile* tile = currentGameMap->getTile(aim);
            const ObjectBase* aimedAt = tile->hasAGroundObject() ? tile->getGroundObject() : nullptr;
            if(aimedAt != nullptr && saboteur->canAttack(aimedAt)) saboteur->doAttackObject(aimedAt, true);
            else saboteur->doMove2Pos(aim, true);
        }
    }
    saboteur->markReleased();
    SDL_Log("SABOTEUR_RELEASED: house=%d object=%u ai=%d cycle=%u", getOwner()->getHouseID(),
            saboteur->getObjectID(), getOwner()->isAI() ? 1 : 0, currentGame->getGameCycleCount());
    if(getOwner()->isAI()) {
        currentGame->addToNewsTicker(_("@DUNE.ENG|79#Saboteur is approaching"));
        soundPlayer->playVoice(SaboteurApproaching, currentGame->getInterfaceHouseID());
    }
    const auto valuedTarget = palaceControllerTarget(getOwner());
    directPalaceSummon(saboteur, valuedTarget);
    recordPalaceSpawn(this, saboteur, palaceSpawnTarget(saboteur, valuedTarget));

    return true;
}

bool Palace::callLightVehicles() {
    int count = 0;
    int x;
    int y;
    do {
        x = currentGame->randomGen.rand(1, currentGameMap->getSizeX()-2);
        y = currentGame->randomGen.rand(1, currentGameMap->getSizeY()-2);
    } while((currentGameMap->getTile(x-1, y-1)->hasAGroundObject()
            || currentGameMap->getTile(x, y-1)->hasAGroundObject()
            || currentGameMap->getTile(x+1, y-1)->hasAGroundObject()
            || currentGameMap->getTile(x-1, y)->hasAGroundObject()
            || currentGameMap->getTile(x, y)->hasAGroundObject()
            || currentGameMap->getTile(x+1, y)->hasAGroundObject()
            || currentGameMap->getTile(x-1, y+1)->hasAGroundObject()
            || currentGameMap->getTile(x, y+1)->hasAGroundObject()
            || currentGameMap->getTile(x+1, y+1)->hasAGroundObject())
            && (count++ <= 1000));

    if(count >= 1000) {
        if(getOwner() == pLocalHouse) {
            currentGame->addToNewsTicker(_("Unable to spawn vehicles"));
        }
        return false;
    }

    const int trikeCount = currentGame->randomGen.rand(1, 3);
    const int quadCount = currentGame->randomGen.rand(0, 2);
    int spawned = 0;
    bool unitLimitReached = false;
    const auto valuedTarget = palaceControllerTarget(getOwner());

    const auto spawnVehicle = [&](int itemID) {
        if(getOwner()->isUnitLimitReached(itemID)) {
            unitLimitReached = true;
            return;
        }

        UnitBase* newUnit = getOwner()->createUnit(itemID, false, getTechnologyHouseID());
        if(newUnit == nullptr) {
            return;
        }

        for(int tries = 0; tries < 30; ++tries) {
            const int i = currentGame->randomGen.rand(-1, 1);
            const int j = currentGame->randomGen.rand(-1, 1);
            Coord deployPos(x + i, y + j);

            if(currentGameMap->getTile(deployPos)->hasAGroundObject()) {
                continue;
            }
            if(!newUnit->canPass(deployPos.x, deployPos.y)) {
                continue;
            }
            if(currentGameMap->getTile(deployPos)->isSpiceBloom()) {
                deployPos = currentGameMap->findDeploySpot(newUnit, deployPos, currentGame->randomGen);
            }

            newUnit->deploy(deployPos);
            newUnit->setGuardPoint(deployPos);
            newUnit->doSetAttackMode(HUNT);
            directPalaceSummon(newUnit, valuedTarget);
            recordPalaceSpawn(this, newUnit, palaceSpawnTarget(newUnit, valuedTarget));
            spawned++;
            return;
        }

        newUnit->cancelDeployment();
    };

    for(int i = 0; i < trikeCount; ++i) {
        spawnVehicle(Unit_Trike);
    }
    for(int i = 0; i < quadCount; ++i) {
        spawnVehicle(Unit_Quad);
    }

    if(spawned <= 0 && getOwner() == pLocalHouse) {
        currentGame->addToNewsTicker(unitLimitReached ? _("Unit limit reached") : _("Unable to spawn vehicles"));
    }

    return spawned > 0;
}
bool Palace::callOrnithopterStrike() {
    int spawned = 0;
    bool unitLimitReached = false;
    const auto valuedTarget = palaceControllerTarget(getOwner());

    for(int i = 0; i < 3; ++i) {
        if(getOwner()->isUnitLimitReached(Unit_Ornithopter)) {
            unitLimitReached = true;
            break;
        }

        UnitBase* ornithopter = getOwner()->createUnit(Unit_Ornithopter, false, getTechnologyHouseID());
        if(ornithopter == nullptr) {
            continue;
        }

        const Coord deployPos = currentGameMap->findDeploySpot(
            ornithopter, getLocation(), currentGame->randomGen, getDestination(), getStructureSize());
        if(!deployPos.isValid()) {
            ornithopter->cancelDeployment();
            continue;
        }

        ornithopter->deploy(deployPos);
        ornithopter->setGuardPoint(deployPos);
        ornithopter->doSetAttackMode(HUNT);
        directPalaceSummon(ornithopter, valuedTarget);
        recordPalaceSpawn(this, ornithopter, palaceSpawnTarget(ornithopter, valuedTarget));
        ++spawned;
    }

    if(getOwner() == pLocalHouse) {
        if(spawned == 3) {
            currentGame->addToNewsTicker(_("Three Ornithopters deployed in hunt mode"));
        } else if(spawned == 0 && unitLimitReached) {
            currentGame->addToNewsTicker(_("Unit limit reached"));
        } else {
            currentGame->addToNewsTicker(_("Unable to deploy all three Ornithopters"));
        }
    }

    return spawned > 0;
}
