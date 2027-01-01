// SPDX-License-Identifier: GPL-2.0-or-later
#include <players/RazorAIPlayer.h>
#include <players/MegaDriveAITables.h>

#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <misc/Random.h>
#include <misc/RazorMissionsCampaign.h>
#include <misc/RazorMissionRules.h>
#include <mod/ModManager.h>
#include <sand.h>
#include <structures/BuilderBase.h>
#include <structures/ConstructionYard.h>
#include <structures/Palace.h>
#include <structures/StructureBase.h>
#include <units/Harvester.h>
#include <units/MCV.h>
#include <units/UnitBase.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace {

constexpr Uint32 kUpdateInterval = 30;      // ROM Structure_Loop 0x1e (30-tick) cadence
constexpr Uint32 kPlaceFallbackWait = 180;  // ~3 s before looking for an alternate site, or building over our own units
constexpr Uint32 kPlaceCancelWait = 600;    // ~10 s before cancelling an unplaceable item

int octileDistance(const Coord& a, const Coord& b) {
    const int dx = std::abs(a.x - b.x);
    const int dy = std::abs(a.y - b.y);
    return (dx >= dy) ? (dx + dy / 2) : (dy + dx / 2);
}

bool isEnemyHouse(const House* self, const House* other) {
    return self != nullptr && other != nullptr && other != self
        && !other->isNatives() && other->getTeamID() != self->getTeamID();
}

} // namespace

RazorAIPlayer::RebuildQueueEntry::RebuildQueueEntry(InputStream& stream) {
    itemID = stream.readSint32();
    location.x = stream.readSint32();
    location.y = stream.readSint32();
}

void RazorAIPlayer::RebuildQueueEntry::save(OutputStream& stream) const {
    stream.writeSint32(itemID);
    stream.writeSint32(location.x);
    stream.writeSint32(location.y);
}

RazorAIPlayer::RazorAIPlayer(House* associatedHouse, const std::string& playername, Difficulty difficulty)
 : Player(associatedHouse, playername), difficulty(difficulty) {
}

RazorAIPlayer::RazorAIPlayer(InputStream& stream, House* associatedHouse)
 : Player(stream, associatedHouse) {
    const Uint8 rawDiff = stream.readUint8();
    difficulty = rawDiff <= static_cast<Uint8>(Difficulty::Brutal)
        ? static_cast<Difficulty>(rawDiff)
        : Difficulty::Normal;
    attackWaveCounter = stream.readUint32();
    pendingPlaceItem = stream.readSint32();
    pendingPlaceTarget.x = stream.readSint32();
    pendingPlaceTarget.y = stream.readSint32();
    pendingRebuildIndex = stream.readSint32();
    placeWaitCycles = stream.readUint32();

    const Uint32 count = stream.readUint32();
    rebuildQueue.reserve(std::min<Uint32>(count, RazorAIRomData::kRebuildQueueSize));
    for(Uint32 i = 0; i < count; ++i) {
        RebuildQueueEntry entry(stream);
        if(rebuildQueue.size() < RazorAIRomData::kRebuildQueueSize) {
            rebuildQueue.push_back(entry);
        }
    }
}

RazorAIPlayer::~RazorAIPlayer() = default;

void RazorAIPlayer::save(OutputStream& stream) const {
    Player::save(stream);

    stream.writeUint8(static_cast<Uint8>(difficulty));
    stream.writeUint32(attackWaveCounter);
    stream.writeSint32(pendingPlaceItem);
    stream.writeSint32(pendingPlaceTarget.x);
    stream.writeSint32(pendingPlaceTarget.y);
    stream.writeSint32(pendingRebuildIndex);
    stream.writeUint32(placeWaitCycles);

    stream.writeUint32(static_cast<Uint32>(rebuildQueue.size()));
    for(const auto& entry : rebuildQueue) {
        entry.save(stream);
    }
}

int RazorAIPlayer::romHouseIndex(HOUSETYPE houseID) {
    switch(houseID) {
        case HOUSE_HARKONNEN: return 0;
        case HOUSE_ATREIDES:  return 1;
        case HOUSE_ORDOS:     return 2;
        case HOUSE_FREMEN:    return 3;
        case HOUSE_SARDAUKAR: return 4;
        default:              return 0;
    }
}

namespace {
MegaDriveHack hackNow() { return ModManager::instance().getMegaDriveHack(); }

/// The ROM units of Full Version and Tournament Edition that are other units than Razor's.
struct RomSlot { int romId; Uint32 item; };
constexpr RomSlot kFullVersionSlots[] = {{4, Unit_Soldier}, {5, Unit_Trooper}, {14, Unit_RaiderTrike},
    {28, Unit_GasInfantry}, {29, Unit_SonicTrike}, {30, Unit_ChemicalSiegeTank}};
constexpr RomSlot kTournamentSlots[] = {{4, Unit_Soldier}, {5, Unit_Trooper}, {14, Unit_RaiderTrike},
    {25, Unit_Sandworm}, {27, ItemID_Invalid}, {29, ItemID_Invalid}, {30, ItemID_Invalid}};
constexpr RomSlot kOriginalSlots[] = {{4, Unit_Soldier}, {5, Unit_Trooper}, {14, Unit_RaiderTrike},
    {25, Unit_Sandworm}, {27, ItemID_Invalid}, {28, ItemID_Invalid}, {29, ItemID_Invalid}, {30, ItemID_Invalid}, {31, ItemID_Invalid}};

std::pair<const RomSlot*, const RomSlot*> ownSlots() {
    switch(hackNow()) {
        case MegaDriveHack::FullVersion:       return {std::begin(kFullVersionSlots), std::end(kFullVersionSlots)};
        case MegaDriveHack::TournamentEdition: return {std::begin(kTournamentSlots), std::end(kTournamentSlots)};
        case MegaDriveHack::Original:          return {std::begin(kOriginalSlots), std::end(kOriginalSlots)};
        default:                               return {nullptr, nullptr};
    }
}
}

int RazorAIPlayer::romUnitIdForItem(Uint32 itemID) {
    for(auto [slot, end] = ownSlots(); slot != end; ++slot)
        if(slot->item == itemID) return slot->romId;
    switch(itemID) {
        case Unit_Carryall:          return 0;
        case Unit_Ornithopter:       return 1;
        case Unit_Infantry:
        case Unit_Soldier:           return 2;
        case Unit_Troopers:
        case Unit_Trooper:           return 3;
        case Unit_GasInfantry:       return 4;
        case Unit_EliteSiegeTank:    return 5;
        case Unit_Saboteur:          return 6;
        case Unit_Launcher:          return 7;
        case Unit_Deviator:          return 8;
        case Unit_Tank:              return 9;
        case Unit_SiegeTank:         return 10;
        case Unit_Devastator:        return 11;
        case Unit_SonicTank:         return 12;
        case Unit_Trike:
        case Unit_RaiderTrike:       return 13;
        case Unit_FlameTank:         return 14;
        case Unit_Quad:              return 15;
        case Unit_Harvester:         return 16;
        case Unit_MCV:               return 17;
        case Unit_TameSandworm:
        case Unit_Sandworm:          return 25;
        case Unit_Frigate:           return 26;
        case Unit_EliteLauncher:     return 27;
        case Unit_RocketTrike:       return 28;
        case Unit_ChemicalSiegeTank: return 29;
        case Unit_SonicTrike:        return 30;
        case Unit_EliteOrnithopter:  return 31;
        default:                     return -1;
    }
}

Uint32 RazorAIPlayer::itemForRomUnitId(int romId) {
    for(auto [slot, end] = ownSlots(); slot != end; ++slot)
        if(slot->romId == romId) return slot->item;
    switch(romId) {
        case 0:  return Unit_Carryall;
        case 1:  return Unit_Ornithopter;
        case 2:  return Unit_Infantry;
        case 3:  return Unit_Troopers;
        case 4:  return Unit_GasInfantry;
        case 5:  return Unit_EliteSiegeTank;
        case 6:  return Unit_Saboteur;
        case 7:  return Unit_Launcher;
        case 8:  return Unit_Deviator;
        case 9:  return Unit_Tank;
        case 10: return Unit_SiegeTank;
        case 11: return Unit_Devastator;
        case 12: return Unit_SonicTank;
        case 13: return Unit_Trike;
        case 14: return Unit_FlameTank;
        case 15: return Unit_Quad;
        case 16: return Unit_Harvester;
        case 17: return Unit_MCV;
        case 25: return Unit_TameSandworm;
        case 26: return Unit_Frigate;
        case 27: return Unit_EliteLauncher;
        case 28: return Unit_RocketTrike;
        case 29: return Unit_ChemicalSiegeTank;
        case 30: return Unit_SonicTrike;
        case 31: return Unit_EliteOrnithopter;
        default: return ItemID_Invalid;
    }
}

int RazorAIPlayer::romStructureIdForItem(Uint32 itemID) {
    switch(itemID) {
        case Structure_Slab1:            return 0;
        case Structure_Slab4:            return 1;
        case Structure_Palace:           return 2;
        case Structure_LightFactory:     return 3;
        case Structure_HeavyFactory:     return 4;
        case Structure_HighTechFactory:  return 5;
        case Structure_IX:               return 6;
        case Structure_WOR:              return 7;
        case Structure_ConstructionYard: return 8;
        case Structure_WindTrap:         return 9;
        case Structure_Barracks:         return 10;
        case Structure_StarPort:         return 11;
        case Structure_Refinery:         return 12;
        case Structure_RepairYard:       return 13;
        case Structure_Wall:             return 14;
        case Structure_GunTurret:        return 15;
        case Structure_RocketTurret:     return 16;
        case Structure_Silo:             return 17;
        case Structure_Radar:            return 18;
        default:                         return -1;
    }
}

int RazorAIPlayer::effectiveMissionIndex() const {
    const auto& init = getGameInitSettings();
    if(init.isRazorMissionsCampaign() && init.getMission() > 0) {
        return std::clamp(init.getMission() - 1, 0, RazorAIRomData::kNumMissions - 1);
    }
    return std::clamp(getTechLevel() - 1, 0, RazorAIRomData::kNumMissions - 1);
}

int RazorAIPlayer::campaignSet() const {
    return RazorMissionsCampaign::setOf(getGameInitSettings().getFilename());
}

int RazorAIPlayer::getHarvestRateTenths() const {
    const int m = effectiveMissionIndex();
    const int d = std::clamp(static_cast<int>(difficulty), 0, RazorAIRomData::kNumDifficulties - 1);
    return MegaDriveAITables::computerHarvestRate(hackNow(), campaignSet(), m, d);
}

int RazorAIPlayer::harvestRateTenths(const House& house) {
    const auto playerOf = [](const House& of) -> const RazorAIPlayer* {
        for(const auto& player : of.getPlayerList())
            if(const auto* razorAI = dynamic_cast<const RazorAIPlayer*>(player.get())) return razorAI;
        return nullptr;
    };
    if(const auto* own = playerOf(house)) return own->getHarvestRateTenths();
    const MegaDriveHack hack = hackNow();
    if(hack != MegaDriveHack::FullVersion) return MegaDriveAITables::humanHarvestRate(hack, 0, 0);
    // Full Version pays a human by the mission and by its one difficulty, which here is that of its computer players.
    Difficulty level = Difficulty::Normal;
    const auto& init = currentGame->getGameInitSettings();
    if(init.isRazorMissionsCampaign()) {
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const House* other = currentGame->getHouse(h);
            if(const auto* razorAI = other != nullptr ? playerOf(*other) : nullptr) {
                level = razorAI->getDifficulty();
                break;
            }
        }
    }
    const int mission = init.isRazorMissionsCampaign() && init.getMission() > 0 ? init.getMission() : currentGame->techLevel;
    return MegaDriveAITables::humanHarvestRate(hack, std::clamp(mission - 1, 0, RazorAIRomData::kNumMissions - 1), static_cast<int>(level));
}

int RazorAIPlayer::waveThreshold() const {
    const int d = std::clamp(static_cast<int>(difficulty), 0, RazorAIRomData::kNumDifficulties - 1);
    const int pHouse = romHouseIndex(getGameInitSettings().getHouseID());
    const int aiHouse = romHouseIndex(static_cast<HOUSETYPE>(getHouse()->getHouseID()));
    const int m = effectiveMissionIndex();
    const int threshold = MegaDriveAITables::attackWave(hackNow(), campaignSet(), d, pHouse, aiHouse, m);
    // Tournament Edition's mission-9 column is 1 (PvP hack with no campaign AI); group waves instead of trickling.
    if(hackNow() == MegaDriveHack::TournamentEdition && threshold < 4) return 4 + d;
    return std::max(1, threshold);
}

int RazorAIPlayer::harvesterTarget() const {
    const int refineries = getHouse()->getNumItems(Structure_Refinery);
    if(refineries <= 0) return 0;
    const int pHouse = romHouseIndex(getGameInitSettings().getHouseID());
    const int aiHouse = romHouseIndex(static_cast<HOUSETYPE>(getHouse()->getHouseID()));
    const int m = effectiveMissionIndex();
    int bonus = 0;
    if(getGameInitSettings().isRazorMissionsCampaign()) {
        bonus = MegaDriveAITables::harvesterBonus(hackNow(), campaignSet(), pHouse, aiHouse, m);
    }
    return std::max(1, 2 * refineries + bonus);
}

bool RazorAIPlayer::isCombatUnit(const UnitBase* pUnit) const {
    if(pUnit == nullptr || !pUnit->isRespondable()) return false;
    const Uint32 id = pUnit->getItemID();
    if(id == Unit_Harvester || id == Unit_MCV || id == Unit_Carryall || id == Unit_Frigate || id == Unit_Saboteur) {
        return false;
    }
    return true;
}

bool RazorAIPlayer::buildsOnlyMissionSites() const {
    return isCampaignGameType(getGameInitSettings().getGameType())
        || RazorMissionsCampaign::isCampaignFilename(getGameInitSettings().getFilename());
}

bool RazorAIPlayer::needsCoreBaseFunds() const {
    const House* house = getHouse();
    if(house->getNumItems(Structure_ConstructionYard) <= 0) return false;
    // Authored campaign bases must not reserve income for buildings they cannot add.
    if(buildsOnlyMissionSites()) return false;
    // Save for Refinery #1, Windtrap #1, Light Factory, Refinery #2, or Heavy Factory when missing.
    if(house->getNumItems(Structure_Refinery) < 1) return true;
    const auto due = [&](int structure, int razorLevel) {
        const int level = hackNow() == MegaDriveHack::Razor ? razorLevel
            : currentGame->objectData.data[structure][house->getHouseID()].techLevel;
        return getTechLevel() >= level && house->getNumItems(structure) < 1;
    };
    if(due(Structure_WindTrap, 2) || due(Structure_HeavyFactory, 3)) return true;
    return false;
}

void RazorAIPlayer::update() {
    if((getGameCycleCount() + getHouse()->getHouseID()) % kUpdateInterval != 0) {
        return;
    }

    // Skirmish/custom games and MCV-start missions activate immediately; pre-built campaign bases
    // follow the game's activation flag for production while still maintaining/rebuilding their base.
    const auto& init = getGameInitSettings();
    const bool isCampaign = init.isRazorMissionsCampaign() || isScenarioGameType(init.getGameType());
    if(!isCampaign || getHouse()->getNumStructures() == 0) {
        if(!getHouse()->isAIActivated()) {
            const_cast<House*>(getHouse())->activateAI();
        }
    }

    updateStructures();
    updateUnits();
}

void RazorAIPlayer::onObjectWasBuilt(const ObjectBase* pObject) {
    if(pObject == nullptr || !pObject->isAUnit()) return;
    const auto* pUnit = static_cast<const UnitBase*>(pObject);
    if(pUnit->getItemID() == Unit_Saboteur && hackNow() == MegaDriveHack::FullVersion) {
        doSetAttackMode(pUnit, HUNT);       // a Commando goes on its own
        return;
    }
    // ROM UNIT_INFO[2]+0x4A always gives Raiders action 9 (Sabotage), at 0x1CB34.
    // The author's mixed-order request splits produced Raiders evenly with the combat teams.
    if((pUnit->getItemID() == Unit_Infantry || pUnit->getItemID() == Unit_Soldier)
       && hackNow() != MegaDriveHack::FullVersion && getRandomGen().rand(0, 1) != 0) {
        doSetAttackMode(pUnit, SABOTAGE);
        return;
    }
    if(!isCombatUnit(pUnit)) return;

    // ROM 0x07AE0 + Sega AI Teams: newly produced AI combat units join an open forming team
    // (3-5 units) in Area Guard to escort harvesters until the team fills and launches.
    ++attackWaveCounter;
    doSetAttackMode(pUnit, AREAGUARD);
    assignUnitToFormingTeam(pUnit->getObjectID());
}

void RazorAIPlayer::addPlannedStructure(int itemID, const Coord& location) {
    if(location.isValid()) queueRebuild(itemID, location);
}

void RazorAIPlayer::queueRebuild(int itemID, const Coord& location) {
    if(itemID == Structure_Slab1 || itemID == Structure_Slab4 || itemID == Structure_Wall) {
        return;
    }
    // A building captured from us is queued while it still stands, and again once it is ours and lost anew.
    for(const auto& entry : rebuildQueue) {
        if(entry.itemID == itemID && entry.location == location) return;
    }
    if(rebuildQueue.size() < RazorAIRomData::kRebuildQueueSize) {
        rebuildQueue.emplace_back(itemID, location);
    }
}

void RazorAIPlayer::onDecrementStructures(int itemID, const Coord& location) {
    refundLostStructure(itemID);
    queueRebuild(itemID, location);
}

void RazorAIPlayer::onCapturedStructureLost(int itemID, const Coord& location) {
    refundLostStructure(itemID);
    // Somebody else's building: not part of the base the mission gave us.
    if(!buildsOnlyMissionSites()) queueRebuild(itemID, location);
}

void RazorAIPlayer::refundLostStructure(int itemID) {
    if(itemID == Structure_Slab1 || itemID == Structure_Slab4 || itemID == Structure_Wall) {
        return;
    }
    // ROM 0x009d4c / 0x24e3c: destroyed buildings refund part of their cost to the computer house.
    if(hackNow() == MegaDriveHack::Razor || hackNow() == MegaDriveHack::FullVersion) {
        static constexpr int kFullVersionRefund[RazorAIRomData::kNumMissions] = {
            256, 180, 141, 51, 97, 154, 205, 205, 192
        };
        const int scale = hackNow() == MegaDriveHack::Razor ? 64 : kFullVersionRefund[effectiveMissionIndex()];
        const int price = currentGame->objectData.data[itemID][getHouse()->getHouseID()].price;
        const int refund = (price * scale) / 256;
        if(refund > 0) {
            const_cast<House*>(getHouse())->addUnstoredCredits(refund);
        }
    }
}

void RazorAIPlayer::onDamage(const ObjectBase* pObject, int damage, Uint32 damagerID) {
    if(pObject == nullptr || damage <= 0) return;
    const ObjectBase* pDamager = getObject(damagerID);
    if(pDamager == nullptr || !isEnemyHouse(getHouse(), pDamager->getOwner())) {
        return;
    }

    if(!getHouse()->isAIActivated()) {
        const_cast<House*>(getHouse())->activateAI();
    }

    if(pObject->isAStructure() || pObject->getItemID() == Unit_Harvester) {
        // ROM 0x13220: base or harvester under attack -> scramble idle defenders.
        scrambleUnitsAndDefend(pDamager);
    } else if(pObject->isAUnit() && pObject->canAttack(pDamager)) {
        const auto* pUnit = static_cast<const UnitBase*>(pObject);
        if(pUnit->isRespondable() && isCombatUnit(pUnit)) {
            if(pUnit->getAttackMode() == GUARD || pUnit->getAttackMode() == AMBUSH) {
                doSetAttackMode(pUnit, HUNT);
                doAttackObject(pUnit, pDamager, false);
            } else if(pUnit->getAttackMode() == AREAGUARD && !pUnit->hasATarget()) {
                doAttackObject(pUnit, pDamager, false);
            }
        }
    }
}

void RazorAIPlayer::scrambleUnitsAndDefend(const ObjectBase* pIntruder) {
    if(pIntruder == nullptr) return;
    for(const UnitBase* pUnit : getUnitList()) {
        if(pUnit->getOwner() != getHouse() || !isCombatUnit(pUnit)) continue;
        const ATTACKMODE mode = pUnit->getAttackMode();
        if((mode == GUARD || mode == AREAGUARD || mode == AMBUSH) && !pUnit->hasATarget()) {
            if(pIntruder->getItemID() != Unit_Carryall) doAttackObject(pUnit, pIntruder, false);
        }
    }
}

void RazorAIPlayer::updateStructures() {
    const House* house = getHouse();
    const int credits = house->getCredits();
    const bool hasRefinery = house->getNumItems(Structure_Refinery) > 0;
    const bool lowPower = house->getPowerRequirement() > house->getProducedPower();

    for(const StructureBase* pStructure : getStructureList()) {
        if(pStructure->getOwner() != house) continue;

        // ROM 0x12830: Palace superweapon auto-fire.
        if(pStructure->getItemID() == Structure_Palace) {
            const auto* pPalace = static_cast<const Palace*>(pStructure);
            if(pPalace->isSpecialWeaponReady()) {
                if(!pPalace->usesTargetedSpecialWeapon()) {
                    doSpecialWeapon(pPalace);
                } else {
                    std::vector<const StructureBase*> nonTurrets;
                    std::vector<const StructureBase*> allTargets;
                    for(const StructureBase* target : getStructureList()) {
                        if(!isEnemyHouse(house, target->getOwner())) continue;
                        const Uint32 tid = target->getItemID();
                        if(tid == Structure_Wall || tid == Structure_Slab1 || tid == Structure_Slab4) continue;
                        allTargets.push_back(target);
                        if(tid != Structure_GunTurret && tid != Structure_RocketTurret) {
                            nonTurrets.push_back(target);
                        }
                    }
                    const auto& pool = !nonTurrets.empty() ? nonTurrets : allTargets;
                    if(!pool.empty()) {
                        const StructureBase* chosen = pool[getRandomGen().rand(0, static_cast<int>(pool.size()) - 1)];
                        doLaunchDeathhand(pPalace, chosen->getLocation().x, chosen->getLocation().y);
                    } else {
                        // A mobile enemy without a base must not disable targeted Palaces.
                        const UnitBase* closest = nullptr;
                        int distance = std::numeric_limits<int>::max();
                        for(const UnitBase* unit : getUnitList()) {
                            if(!unit->isActive() || !isEnemyHouse(house, unit->getOwner())
                               || isCarryallUnit(unit->getItemID())) continue;
                            const int candidateDistance = octileDistance(pPalace->getLocation(), unit->getLocation());
                            if(candidateDistance < distance) {
                                closest = unit;
                                distance = candidateDistance;
                            }
                        }
                        if(closest) doLaunchDeathhand(pPalace, closest->getX(), closest->getY());
                    }
                }
            }
        }

        // ROM 0x075F0 + 0x0776A: auto-repair below 50% HP (low power) or 75% HP (powered)
        // if house has credits and either owns a Refinery or has >= 600 credits.
        if(credits > 0 && (hasRefinery || credits >= RazorAIRomData::kNoRefineryReserveCredits)) {
            const FixPoint maxHP = pStructure->getMaxHealth();
            const FixPoint threshold = lowPower ? (maxHP / 2) : ((maxHP * 3) / 4);
            if(pStructure->getHealth() < threshold && !pStructure->isRepairing()) {
                doRepair(pStructure);
            }
        }

        if(!pStructure->isABuilder()) continue;
        const auto* pBuilder = static_cast<const BuilderBase*>(pStructure);

        if(pBuilder->getItemID() == Structure_ConstructionYard) {
            updateConstructionYard(static_cast<const ConstructionYard*>(pBuilder));
        } else if(pBuilder->getItemID() != Structure_StarPort) {
            updateFactory(pBuilder);
        }
    }
}

bool RazorAIPlayer::findSlabToLay(const ConstructionYard* pConstYard, const Coord& pos, Uint32 itemID,
                                  Uint32& outSlabID, Coord& outSlabPos) const {
    if(!pos.isValid()) return false;
    const House* house = getHouse();
    const Coord size = getStructureSize(itemID);
    const bool ignoreUnits = buildsOnlyMissionSites();      // they do not stop the building either (clearSite)

    Coord firstUnconcreted = Coord::Invalid();
    for(int dy = 0; dy < size.y && !firstUnconcreted.isValid(); ++dy) {
        for(int dx = 0; dx < size.x; ++dx) {
            const Coord t(pos.x + dx, pos.y + dy);
            if(!getMap().tileExists(t)) return false;
            if(!getMap().getTile(t)->isConcrete()) {
                firstUnconcreted = t;
                break;
            }
        }
    }
    if(!firstUnconcreted.isValid()) return false;

    // Prefer Slab4 when it fits inside the building footprint and covers at least 2 unconcreted tiles.
    if(size.x >= 2 && size.y >= 2
       && itemID != Structure_GunTurret && itemID != Structure_RocketTurret
       && pConstYard->isAvailableToBuild(Structure_Slab4)) {
        const int sx = std::min(firstUnconcreted.x, pos.x + size.x - 2);
        const int sy = std::min(firstUnconcreted.y, pos.y + size.y - 2);
        int unconcreted = 0;
        for(int dy = 0; dy < 2; ++dy) {
            for(int dx = 0; dx < 2; ++dx) {
                if(!getMap().getTile(sx + dx, sy + dy)->isConcrete()) ++unconcreted;
            }
        }
        if(unconcreted >= 2 && getMap().okayToPlaceStructure(sx, sy, 2, 2, false, house, ignoreUnits)) {
            outSlabID = Structure_Slab4;
            outSlabPos = Coord(sx, sy);
            return true;
        }
    }

    if(pConstYard->isAvailableToBuild(Structure_Slab1)
       && getMap().okayToPlaceStructure(firstUnconcreted.x, firstUnconcreted.y, 1, 1, false, house, ignoreUnits)) {
        outSlabID = Structure_Slab1;
        outSlabPos = firstUnconcreted;
        return true;
    }

    return false;
}

/// ROM 0x9B00: a computer's site check looks at the ground alone. Units and walls, whoever owns them, do not
/// stop it (clearSite); another building does.
bool RazorAIPlayer::canRebuildNow(const RebuildQueueEntry& entry) const {
    if(entry.itemID == ItemID_Invalid || !entry.location.isValid()) return false;
    const Coord size = getStructureSize(entry.itemID);
    bool inReach = false;
    for(int y = entry.location.y; y < entry.location.y + size.y; ++y) {
        for(int x = entry.location.x; x < entry.location.x + size.x; ++x) {
            if(!getMap().tileExists(x, y) || !getMap().isBuildableRock(x, y)) return false;
            const Tile* tile = getMap().getTile(x, y);
            if(tile->hasCityZone()
               || (tile->hasAStructure() && tile->getGroundObject()->getItemID() != Structure_Wall)) return false;
            inReach = inReach || getMap().isWithinBuildRange(x, y, getHouse());
        }
    }
    return inReach;
}

/// ROM 0x9480: what stands where a computer's building goes up is gone; units leave without a wreck or a crew.
void RazorAIPlayer::clearSite(const RebuildQueueEntry& entry) const {
    const Coord size = getStructureSize(entry.itemID);
    for(int y = entry.location.y; y < entry.location.y + size.y; ++y) {
        for(int x = entry.location.x; x < entry.location.x + size.x; ++x) {
            while(ObjectBase* object = currentGameMap->getTile(x, y)->getGroundObject()) {
                if(object->isAUnit()) object->setVisible(VIS_ALL, false);
                object->destroy();
            }
        }
    }
}

/// ROM 0x12FBE: scan the 50-slot rebuild queue with Refinery > Heavy Factory > FIFO priority.
int RazorAIPlayer::pickRebuildEntry(const ConstructionYard* pConstYard) const {
    const House* house = getHouse();
    const bool missionSites = buildsOnlyMissionSites();

    // Our other yards are already at work on the first entries of what they make.
    std::array<int, Num_ItemID> taken{};
    if(missionSites) {
        for(const StructureBase* s : getStructureList()) {
            if(s == pConstYard || s->getOwner() != house || s->getItemID() != Structure_ConstructionYard) continue;
            const auto* yard = static_cast<const ConstructionYard*>(s);
            if((yard->isWaitingToPlace() || yard->getProductionQueueSize() > 0) && yard->getCurrentProducedItem() < Num_ItemID) {
                ++taken[yard->getCurrentProducedItem()];
            }
        }
    }

    const bool hasRefinery = house->getNumItems(Structure_Refinery) > 0;
    const bool hasHeavyFactory = house->getNumItems(Structure_HeavyFactory) > 0;
    int best = -1;
    for(size_t i = 0; i < rebuildQueue.size(); ++i) {
        const auto& entry = rebuildQueue[i];
        if(entry.itemID == ItemID_Invalid || !entry.location.isValid()) continue;
        if(!pConstYard->isAvailableToBuild(entry.itemID)) continue;
        if(missionSites) {
            if(!canRebuildNow(entry)) continue;
            if(taken[entry.itemID] > 0) {
                --taken[entry.itemID];
                continue;
            }
        }

        if(entry.itemID == Structure_Refinery && !hasRefinery) return static_cast<int>(i);
        if(best < 0) {
            best = static_cast<int>(i);
        } else if(entry.itemID == Structure_HeavyFactory && hasRefinery && !hasHeavyFactory) {
            return static_cast<int>(i);
        }
    }
    return best;
}

/// Places a finished building on a queued site of its kind and nowhere else. The site is looked up
/// here rather than remembered: a base may have several yards, and a site can be taken meanwhile.
void RazorAIPlayer::placeOnMissionSite(const ConstructionYard* pConstYard) {
    const Uint32 itemID = pConstYard->getCurrentProducedItem();
    const auto finish = [&] {
        pendingPlaceItem = ItemID_Invalid;
        pendingPlaceTarget = Coord::Invalid();
        pendingRebuildIndex = -1;
        placeWaitCycles = 0;
    };

    if(itemID == Structure_Slab1 || itemID == Structure_Slab4) {
        const int index = pickRebuildEntry(pConstYard);
        Uint32 slabID = ItemID_Invalid;
        Coord slabPos = Coord::Invalid();
        if(index < 0 || !findSlabToLay(pConstYard, rebuildQueue[index].location, rebuildQueue[index].itemID, slabID, slabPos)
           || slabID != itemID || !doPlaceStructure(pConstYard, slabPos.x, slabPos.y)) {
            doCancelItem(pConstYard, itemID);
        }
        finish();
        return;
    }

    const auto site = std::find_if(rebuildQueue.begin(), rebuildQueue.end(), [&](const RebuildQueueEntry& queued) {
        return queued.itemID == static_cast<Sint32>(itemID) && canRebuildNow(queued);
    });
    if(site == rebuildQueue.end()) {
        doCancelItem(pConstYard, itemID);
        finish();
        return;
    }

    // A copy: clearing the site and placing tell us about other buildings, which changes the queue.
    const RebuildQueueEntry entry = *site;
    const Coord size = getStructureSize(entry.itemID);
    if(placeWaitCycles < kPlaceFallbackWait) {
        for(int y = entry.location.y; y < entry.location.y + size.y; ++y) {
            for(int x = entry.location.x; x < entry.location.x + size.x; ++x) {
                const ObjectBase* object = getMap().getTile(x, y)->getGroundObject();
                if(object == nullptr || !object->isAUnit() || object->getOwner() != getHouse()) continue;
                // Our own units get the chance to drive off first.
                doMoveOwnUnitsOffPlot(pConstYard, itemID, entry.location.x, entry.location.y);
                placeWaitCycles += kUpdateInterval;
                return;
            }
        }
    }

    clearSite(entry);
    if(doPlaceStructure(pConstYard, entry.location.x, entry.location.y)) {
        for(auto placed = rebuildQueue.begin(); placed != rebuildQueue.end(); ++placed) {
            if(placed->itemID == entry.itemID && placed->location == entry.location) {
                rebuildQueue.erase(placed);
                break;
            }
        }
    } else {
        doCancelItem(pConstYard, itemID);
    }
    finish();
}

void RazorAIPlayer::updateConstructionYard(const ConstructionYard* pConstYard) {
    const House* house = getHouse();

    // 1. Place finished structure.
    if(pConstYard->isWaitingToPlace() && buildsOnlyMissionSites()) {
        placeOnMissionSite(pConstYard);
        return;
    }
    if(pConstYard->isWaitingToPlace()) {
        const Uint32 itemID = pConstYard->getCurrentProducedItem();
        const Coord itemSize = getStructureSize(itemID);
        Coord target = (pendingPlaceItem == static_cast<Sint32>(itemID) && pendingPlaceTarget.isValid())
            ? pendingPlaceTarget
            : Coord::Invalid();

        auto tryPlace = [&](const Coord& loc) -> bool {
            if(!loc.isValid()) return false;
            if(!getMap().okayToPlaceStructure(loc.x, loc.y, itemSize.x, itemSize.y, false, house)) {
                doMoveOwnUnitsOffPlot(pConstYard, itemID, loc.x, loc.y);
                return false;
            }
            return doPlaceStructure(pConstYard, loc.x, loc.y);
        };

        bool placed = tryPlace(target);
        if(!placed) {
            placeWaitCycles += kUpdateInterval;
            const bool isSlab = (itemID == Structure_Slab1 || itemID == Structure_Slab4);
            if(!isSlab && (!target.isValid() || placeWaitCycles >= kPlaceFallbackWait)) {
                const Coord alt = findBuildLocation(itemID);
                if(alt.isValid()) {
                    placed = tryPlace(alt);
                }
            }
        }

        if(placed) {
            if(itemID != Structure_Slab1 && itemID != Structure_Slab4
               && pendingRebuildIndex >= 0
               && pendingRebuildIndex < static_cast<Sint32>(rebuildQueue.size())
               && rebuildQueue[pendingRebuildIndex].itemID == static_cast<Sint32>(itemID)) {
                rebuildQueue.erase(rebuildQueue.begin() + pendingRebuildIndex);
            }
            pendingPlaceItem = ItemID_Invalid;
            pendingPlaceTarget = Coord::Invalid();
            pendingRebuildIndex = -1;
            placeWaitCycles = 0;
        } else if(placeWaitCycles >= kPlaceCancelWait) {
            doCancelItem(pConstYard, itemID);
            pendingPlaceItem = ItemID_Invalid;
            pendingPlaceTarget = Coord::Invalid();
            pendingRebuildIndex = -1;
            placeWaitCycles = 0;
        }
        return;
    }

    if(pConstYard->getProductionQueueSize() > 0 || pConstYard->isUpgrading()) {
        return;
    }

    // Upgrade CY when upgrades exist and we can comfortably afford it (matching ROM max upgrade level).
    if(pConstYard->getCurrentUpgradeLevel() < pConstYard->getMaxUpgradeLevel()
       && !pConstYard->isRepairing()
       && house->getCredits() >= pConstYard->getUpgradeCost() + 300
       && !needsCoreBaseFunds()) {
        if(doUpgrade(pConstYard)) return;
    }

    // ROM 0x0766E: CY needs >= 200 credits to start a new structure.
    if(house->getCredits() < RazorAIRomData::kBuildCreditsMin) {
        return;
    }

    // 2. What the mission planned and what was lost.
    const int bestRebuildIdx = pickRebuildEntry(pConstYard);

    Uint32 chosenStruct = ItemID_Invalid;
    Coord chosenLoc = Coord::Invalid();
    int chosenRebuildIdx = -1;

    if(bestRebuildIdx >= 0) {
        chosenStruct = static_cast<Uint32>(rebuildQueue[bestRebuildIdx].itemID);
        chosenLoc = rebuildQueue[bestRebuildIdx].location;
        chosenRebuildIdx = bestRebuildIdx;
    } else if(!buildsOnlyMissionSites()) {
        // 3. Base-building fallback for skirmish/custom games only. Campaign AI builds strictly
        //    from its mission-file [PLANNED_STRUCTURES] and destroyed-building rebuildQueue.
        chosenStruct = pickNextBaseStructure(pConstYard);
        if(chosenStruct != ItemID_Invalid) {
            chosenLoc = findBuildLocation(chosenStruct);
            if(!chosenLoc.isValid()) {
                chosenStruct = ItemID_Invalid;
            }
        }
    }

    if(chosenStruct == ItemID_Invalid) {
        return;
    }

    // ROM 0x13048: lay concrete Slab1 (for turrets/single tiles) or Slab4 (for 2x2 blocks)
    // across the unconcreted tiles of the chosen site before building the structure.
    const bool concreteReq = getGameInitSettings().getGameOptions().concreteRequired;
    const int structPrice = currentGame->objectData.data[chosenStruct][house->getHouseID()].price;
    if(chosenStruct != Structure_Slab1 && chosenStruct != Structure_Slab4
       && (concreteReq || house->getCredits() >= structPrice + 100)) {
        Uint32 slabID = ItemID_Invalid;
        Coord slabPos = Coord::Invalid();
        if(findSlabToLay(pConstYard, chosenLoc, chosenStruct, slabID, slabPos)) {
            pendingPlaceItem = static_cast<Sint32>(slabID);
            pendingPlaceTarget = slabPos;
            pendingRebuildIndex = -1;
            placeWaitCycles = 0;
            doProduceItem(pConstYard, slabID);
            return;
        }
    }

    pendingPlaceItem = static_cast<Sint32>(chosenStruct);
    pendingPlaceTarget = chosenLoc;
    pendingRebuildIndex = chosenRebuildIdx;
    placeWaitCycles = 0;
    doProduceItem(pConstYard, chosenStruct);
}

Uint32 RazorAIPlayer::pickNextBaseStructure(const ConstructionYard* pConstYard) const {
    const House* house = getHouse();
    const int credits = house->getCredits();
    const int tech = getTechLevel();
    const int mapArea = getMap().getSizeX() * getMap().getSizeY();
    const bool largeMap = mapArea >= 96 * 96;

    const int numRef = house->getNumItems(Structure_Refinery);
    const int numWind = house->getNumItems(Structure_WindTrap);
    const int numLF = house->getNumItems(Structure_LightFactory);
    const int numHF = house->getNumItems(Structure_HeavyFactory);
    const int numRadar = house->getNumItems(Structure_Radar);
    const int numHT = house->getNumItems(Structure_HighTechFactory);
    const int numRepair = house->getNumItems(Structure_RepairYard);
    const int numIX = house->getNumItems(Structure_IX);
    const int numSP = house->getNumItems(Structure_StarPort);
    const int numPalace = house->getNumItems(Structure_Palace);
    const int numInf = house->getNumItems(Structure_WOR) + house->getNumItems(Structure_Barracks);
    const int numTurrets = house->getNumItems(Structure_GunTurret) + house->getNumItems(Structure_RocketTurret);
    const int numSilo = house->getNumItems(Structure_Silo);

    auto canBuild = [&](Uint32 id) {
        return pConstYard->isAvailableToBuild(id);
    };

    // 1. In Razor's tech tree, Construction Yard gives 25 power and Windtrap REQUIRES Refinery!
    if(numRef < 1 && canBuild(Structure_Refinery)) return Structure_Refinery;

    // 2. Power: keep ahead of consumption once Refinery #1 exists.
    if((numWind < 1 || house->getProducedPower() < house->getPowerRequirement() + 15)
       && canBuild(Structure_WindTrap)) {
        return Structure_WindTrap;
    }

    // 3. Early-tech infantry (missions 1-2 or tech < 3 where Light/Heavy Factory are unavailable).
    if(tech < 3 && numInf < 1) {
        if(canBuild(Structure_WOR)) return Structure_WOR;
        if(canBuild(Structure_Barracks)) return Structure_Barracks;
    }

    // 4. Light Factory (prerequisite for Heavy Factory in Razor).
    if(numLF < 1 && canBuild(Structure_LightFactory)) return Structure_LightFactory;

    // 5. Second Refinery before Heavy Factory / Silo so economy never stalls (taste.md).
    if(numRef < 2 && canBuild(Structure_Refinery)) return Structure_Refinery;

    // 6. Heavy Factory (core of Razor army).
    if(numHF < 1 && canBuild(Structure_HeavyFactory)) return Structure_HeavyFactory;

    // 7. Radar (unlocks Hi-Tech, Starport, Turrets).
    if(numRadar < 1 && canBuild(Structure_Radar)) return Structure_Radar;

    // 8. Infantry producer.
    if(numInf < 1) {
        if(canBuild(Structure_WOR)) return Structure_WOR;
        if(canBuild(Structure_Barracks)) return Structure_Barracks;
    }

    // 9. Repair Yard.
    if(numRepair < 1 && canBuild(Structure_RepairYard)) return Structure_RepairYard;

    // 10. Third Refinery on medium/large maps.
    if(numRef < (largeMap ? 3 : 2) && canBuild(Structure_Refinery)) return Structure_Refinery;

    const bool te = hackNow() == MegaDriveHack::TournamentEdition;

    // 11. Hi-Tech Factory (Carryalls, Ornithopters, Orkas, and prerequisite for Rocket Turret & IX).
    if(numHT < 1 && canBuild(Structure_HighTechFactory) && credits >= (te ? 600 : 1200)) return Structure_HighTechFactory;

    // 12. Base defense turrets (up to 4 on standard, 6 on large maps).
    const int desiredTurrets = largeMap ? 6 : 4;
    if(numTurrets < desiredTurrets) {
        if(canBuild(Structure_RocketTurret)) return Structure_RocketTurret;
        if(numTurrets < 2 && canBuild(Structure_GunTurret)) return Structure_GunTurret;
    }

    // 13. House IX (high-tier Razor special units).
    if(numIX < 1 && canBuild(Structure_IX) && credits >= 2000) return Structure_IX;

    // 14. Starport (prerequisite for Palace in Razor) and Palace.
    if(numSP < 1 && canBuild(Structure_StarPort) && credits >= (te ? 600 : 2500)) return Structure_StarPort;
    if(numPalace < 1 && canBuild(Structure_Palace) && credits >= (te ? 1050 : 1500)) return Structure_Palace;

    // 15. Silo ONLY once we have >= 2 Refineries and storage is > 80% full.
    if(numRef >= 2 && numSilo < 4 && canBuild(Structure_Silo)) {
        const int cap = house->getCapacity();
        if(cap > 0 && credits > (cap * 4) / 5) return Structure_Silo;
    }

    // 16. Second Heavy Factory on large maps once economy is booming.
    if(largeMap && numRef >= 3 && numHF < 2 && canBuild(Structure_HeavyFactory) && credits >= 2500) {
        return Structure_HeavyFactory;
    }

    return ItemID_Invalid;
}

Coord RazorAIPlayer::findBuildLocation(Uint32 itemID) const {
    const House* house = getHouse();
    const Coord size = getStructureSize(itemID);
    const int mapW = getMap().getSizeX();
    const int mapH = getMap().getSizeY();

    int minX = mapW, maxX = -1, minY = mapH, maxY = -1;
    Coord baseCenter(0, 0);
    int baseCount = 0;
    for(const StructureBase* s : getStructureList()) {
        if(s->getOwner() != house) continue;
        minX = std::min(minX, s->getX());
        maxX = std::max(maxX, s->getX() + s->getStructureSizeX());
        minY = std::min(minY, s->getY());
        maxY = std::max(maxY, s->getY() + s->getStructureSizeY());
        baseCenter.x += s->getX();
        baseCenter.y += s->getY();
        ++baseCount;
    }
    if(baseCount == 0) return Coord::Invalid();
    baseCenter.x /= baseCount;
    baseCenter.y /= baseCount;

    minX = std::max(0, minX - size.x - 4);
    maxX = std::min(mapW - size.x, maxX + 4);
    minY = std::max(0, minY - size.y - 4);
    maxY = std::min(mapH - size.y, maxY + 4);

    // Find nearest enemy base center (for turret orientation).
    Coord enemyCenter = Coord::Invalid();
    int enemyBestDist = 1 << 20;
    for(int h = 0; h < NUM_HOUSES; ++h) {
        const House* other = getHouse(h);
        if(!isEnemyHouse(house, other) || other->getNumStructures() == 0) continue;
        const Coord c = other->getCenterOfMainBase();
        if(!c.isValid()) continue;
        const int d = octileDistance(baseCenter, c);
        if(d < enemyBestDist) {
            enemyBestDist = d;
            enemyCenter = c;
        }
    }

    Coord spicePos = Coord::Invalid();
    if(itemID == Structure_Refinery) {
        getMap().findSpice(spicePos, baseCenter);
    }

    const bool isTurret = (itemID == Structure_GunTurret || itemID == Structure_RocketTurret);
    Coord bestLoc = Coord::Invalid();
    int bestScore = -(1 << 29);

    for(int y = minY; y <= maxY; ++y) {
        for(int x = minX; x <= maxX; ++x) {
            if(!getMap().okayToPlaceStructure(x, y, size.x, size.y, false, house)) {
                continue;
            }
            const Coord pos(x, y);
            int score = 0;

            if(itemID == Structure_Refinery) {
                if(spicePos.isValid()) {
                    score -= octileDistance(pos, spicePos) * 16;
                }
                // Prefer touching sand/spice tiles so harvesters enter cleanly.
                for(int dy = -1; dy <= size.y; ++dy) {
                    for(int dx = -1; dx <= size.x; ++dx) {
                        if(dx >= 0 && dx < size.x && dy >= 0 && dy < size.y) continue;
                        if(getMap().tileExists(x + dx, y + dy)) {
                            const Tile* t = getMap().getTile(x + dx, y + dy);
                            if(t->isSand() || t->hasSpice()) score += 20;
                        }
                    }
                }
            } else if(isTurret) {
                if(enemyCenter.isValid()) {
                    score -= octileDistance(pos, enemyCenter) * 12;
                }
                score += octileDistance(pos, baseCenter) * 4;
            } else {
                score -= octileDistance(pos, baseCenter) * 10;
            }

            // Bonus for existing concrete tiles.
            for(int dy = 0; dy < size.y; ++dy) {
                for(int dx = 0; dx < size.x; ++dx) {
                    if(getMap().getTile(x + dx, y + dy)->isConcrete()) score += 8;
                }
            }

            if(score > bestScore) {
                bestScore = score;
                bestLoc = pos;
            }
        }
    }
    return bestLoc;
}

void RazorAIPlayer::updateFactory(const BuilderBase* pBuilder) {
    const House* house = getHouse();
    if(!house->isAIActivated()) return;
    if(pBuilder->getProductionQueueSize() >= 1 || pBuilder->isUpgrading()) return;

    const int credits = house->getCredits();
    const bool hasRefinery = house->getNumItems(Structure_Refinery) > 0;

    // ROM 0x076A6 + 0x0776A: gates are per factory, not multiplied by the number of factories.
    if(credits < RazorAIRomData::kProduceCreditsMin) return;
    if(!hasRefinery && credits < RazorAIRomData::kNoRefineryReserveCredits) return;
    if(getRandomGen().rand(0, 7) == 0) return; // ROM 0x076B4: 7/8 start roll.

    const Uint32 itemID = pickNextUnitToBuild(pBuilder);
    // Keep the ROM's single 75% Harvester roll, but restore income before optional upgrades.
    if(itemID == Unit_Harvester) {
        doProduceItem(pBuilder, itemID);
        return;
    }
    if(pBuilder->getCurrentUpgradeLevel() < pBuilder->getMaxUpgradeLevel()
       && !pBuilder->isRepairing() && !needsCoreBaseFunds()
       && credits >= pBuilder->getUpgradeCost() + 300) {
        if(doUpgrade(pBuilder)) return;
    }
    if(itemID == ItemID_Invalid) return;

    // Keep enough credits per active factory so multiple factories do not all start simultaneously
    // on a 330-credit trickle and stall each other mid-build. Harvesters already bypassed this above.
    {
        constexpr int kReservePerActiveFactory = 200;
        int activeFactories = 0;
        for(const StructureBase* s : getStructureList()) {
            if(s->getOwner() != house || !s->isABuilder()) continue;
            const Uint32 sid = s->getItemID();
            if(sid == Structure_ConstructionYard || sid == Structure_StarPort) continue;
            if(static_cast<const BuilderBase*>(s)->getProductionQueueSize() > 0) ++activeFactories;
        }
        if(activeFactories > 0
           && credits < RazorAIRomData::kProduceCreditsMin + activeFactories * kReservePerActiveFactory) return;
    }

    // While still missing Refinery #1 / Windtrap #1 / Heavy Factory #1, only allow Harvesters
    // (or infantry at tech < 3) if credits are tight so the CY never stalls on Heavy Factory.
    if(needsCoreBaseFunds() && itemID != Unit_Harvester && credits < 1200) {
        if(!(getTechLevel() < 3 && (itemID == Unit_Infantry || itemID == Unit_Troopers || itemID == Unit_GasInfantry
                                  || itemID == Unit_Soldier || itemID == Unit_Trooper))) {
            return;
        }
    }

    doProduceItem(pBuilder, itemID);
}

Uint32 RazorAIPlayer::pickNextUnitToBuild(const BuilderBase* pBuilder) {
    const House* house = getHouse();

    const int numRefineries = house->getNumItems(Structure_Refinery);
    int numHarvesters = house->getNumItems(Unit_Harvester);
    int numMCVs = house->getNumItems(Unit_MCV);
    int numCarryalls = house->getNumItems(Unit_Carryall);
    int numCombatAir = house->getNumItems(Unit_Ornithopter) + house->getNumItems(Unit_EliteOrnithopter);
    for(const StructureBase* s : getStructureList()) {
        if(s == pBuilder || s->getOwner() != house || !s->isABuilder()) continue;
        const auto* other = static_cast<const BuilderBase*>(s);
        if(other->getProductionQueueSize() == 0) continue;
        switch(other->getCurrentProducedItem()) {
            case Unit_Harvester: ++numHarvesters; break;
            case Unit_MCV: ++numMCVs; break;
            case Unit_Carryall: ++numCarryalls; break;
            case Unit_Ornithopter:
            case Unit_EliteOrnithopter: ++numCombatAir; break;
            default: break;
        }
    }

    // ROM 0x130A0..0x1314E: Harvester priority (75% chance when under target cap and >= 1 Refinery).
    if(numRefineries > 0 && numHarvesters < harvesterTarget()
       && !house->isUnitLimitReached(Unit_Harvester)
       && pBuilder->isAvailableToBuild(Unit_Harvester)) {
        if(getRandomGen().rand(0, 3) != 0) {
            return Unit_Harvester;
        }
    }

    // ROM 0x130EC..0x13162: MCV recovery (50% chance when no MCV and CY is missing or queued for rebuild).
    bool needsCY = house->getNumItems(Structure_ConstructionYard) == 0;
    if(!needsCY) {
        for(const auto& entry : rebuildQueue) {
            if(entry.itemID == Structure_ConstructionYard) {
                needsCY = true;
                break;
            }
        }
    }
    if(needsCY && numMCVs == 0 && !house->isUnitLimitReached(Unit_MCV) && pBuilder->isAvailableToBuild(Unit_MCV)) {
        if(getRandomGen().rand(0, 1) != 0) {
            return Unit_MCV;
        }
    }

    // ROM 0x0A39E + 0x13074: air caps (in Razor Carryalls <= min(4, max(1, numRefineries)), CombatAir <= 2).
    const auto& tables = MegaDriveAITables::of(hackNow());
    const int carryallCap = std::clamp(std::max(1, numRefineries), 1,
        effectiveMissionIndex() < 5 ? tables.carryallsBeforeM6 : tables.carryallsFromM6);
    const bool allowCarryall = (numCarryalls < carryallCap);
    const bool allowCombatAir = (numCombatAir < tables.combatAir);

    // ROM 0x13164..0x1319A: reverse scan from ROM unit ID 31 down to 0.
    // 25% chance to pick immediately; otherwise keep the highest kUnitBuildPriority.
    Uint32 bestItem = ItemID_Invalid;
    int bestPriority = -1;

    for(int romId = RazorAIRomData::kNumRomUnits - 1; romId >= 0; --romId) {
        // Harvester/MCV handled above; DeathHand/Frigate not factory-built, the Commando and the worm only in Full Version
        if(romId == 16 || romId == 17 || romId == 18 || romId == 26) continue;
        if((romId == 6 || romId == 25) && hackNow() != MegaDriveHack::FullVersion) continue;
        if(romId == 0 && !allowCarryall) continue;
        if((romId == 1 || romId == 31) && !allowCombatAir) continue;

        const Uint32 itemID = itemForRomUnitId(romId);
        if(itemID == ItemID_Invalid) continue;
        if(house->isUnitLimitReached(static_cast<int>(itemID))) continue;
        if(!pBuilder->isAvailableToBuild(itemID)) continue;

        if(getRandomGen().rand(0, 3) == 0) {
            return itemID;
        }
        const int prio = (*tables.unitBuildPriority)[romId];
        if(bestItem == ItemID_Invalid || prio > bestPriority) {
            bestItem = itemID;
            bestPriority = prio;
        }
    }

    return bestItem;
}

int RazorAIPlayer::scoreTarget(const UnitBase* pUnit, const ObjectBase* pTarget) const {
    if(pUnit == nullptr || pTarget == nullptr) return 0;
    if(!isEnemyHouse(getHouse(), pTarget->getOwner())) return 0;
    if(!pUnit->canAttack(pTarget)) return 0;

    int prio = 0;
    if(pTarget->getItemID() == Unit_Carryall) return 0;
    if(pUnit->getItemID() == Unit_Saboteur && hackNow() != MegaDriveHack::FullVersion && !pTarget->isAStructure()) return 0;
    if(pTarget->isAUnit()) {
        const int romId = romUnitIdForItem(pTarget->getItemID());
        if(romId >= 0 && romId < RazorAIRomData::kNumRomUnits) {
            prio = (*MegaDriveAITables::of(hackNow()).unitTargetPriority)[romId];
        }
    } else if(pTarget->isAStructure()) {
        const int romId = romStructureIdForItem(pTarget->getItemID());
        if(romId >= 0 && romId < RazorAIRomData::kNumRomStructures) {
            prio = (*MegaDriveAITables::of(hackNow()).structureTargetPriority)[romId];
        }
    }
    if(prio <= 0) return 0;

    // ROM 0x0A8DE: score = targetPriority / max(1, octileDistance).
    const int dist = std::max(1, octileDistance(pUnit->getLocation(), pTarget->getLocation()));
    int effectiveness = 256;
    if(const auto* victim = dynamic_cast<const UnitBase*>(pTarget)) {
        effectiveness = RazorMissionRules::scaleUnitDamage(256, pUnit->getBulletType(), pUnit->getItemID(), *victim, false);
        if(const auto* attacked = victim->getTarget(); attacked && attacked->getOwner()->getTeamID() == getHouse()->getTeamID())
            effectiveness = std::max(256, effectiveness);
    }
    return std::clamp((prio * 16 * std::clamp(effectiveness, 16, 1024)) / (dist * 256), 1, 32000);
}

const ObjectBase* RazorAIPlayer::findBestTarget(const UnitBase* pUnit) const {
    const ObjectBase* best = nullptr;
    int bestScore = 0;

    for(const UnitBase* target : getUnitList()) {
        const int s = scoreTarget(pUnit, target);
        if(s > bestScore) {
            bestScore = s;
            best = target;
        }
    }
    for(const StructureBase* target : getStructureList()) {
        const int s = scoreTarget(pUnit, target);
        if(s > bestScore) {
            bestScore = s;
            best = target;
        }
    }
    return best;
}

void RazorAIPlayer::launchStagedWave() {
    attackWaveCounter = 0;
    for(const UnitBase* pUnit : getUnitList()) {
        if(pUnit->getOwner() != getHouse() || !isCombatUnit(pUnit)) continue;
        // Pre-placed scenario defenders stay on Area Guard defending their base; only produced
        // wave units launch when the ROM wave counter reaches threshold.
        if(pUnit->getAttackMode() == AREAGUARD && !pUnit->isByScenario()) {
            doSetAttackMode(pUnit, HUNT);
            if(const ObjectBase* target = findBestTarget(pUnit)) {
                doAttackObject(pUnit, target, false);
            }
        }
    }
}

Coord RazorAIPlayer::findMcvDeployLocation(const MCV* pMCV) const {
    const Coord start = pMCV->getLocation();
    const int mapW = getMap().getSizeX();
    const int mapH = getMap().getSizeY();
    const House* house = getHouse();

    // Check whether a 2x2 CY footprint is buildable rock and free of structures and other ground units
    // (ignoring the MCV itself on any of the 4 tiles, and optionally ignoring own movable units for queued sites).
    const auto isFootprintFree = [&](int x, int y, bool allowOwnUnits) {
        if(x < 0 || y < 0 || x + 2 > mapW || y + 2 > mapH) return false;
        for(int dy = 0; dy < 2; ++dy) {
            for(int dx = 0; dx < 2; ++dx) {
                const int tx = x + dx;
                const int ty = y + dy;
                if(!getMap().isBuildableRock(tx, ty)) return false;
                const Tile* tile = getMap().getTile(tx, ty);
                if(tile->hasAStructure()) return false;
                if(tile->hasAGroundObject()) {
                    const ObjectBase* obj = tile->getGroundObject();
                    if(obj == pMCV) continue;
                    if(allowOwnUnits && obj != nullptr && obj->isAUnit() && obj->getOwner() == house) continue;
                    return false;
                }
            }
        }
        return true;
    };

    // ROM 0x1A3EE: if a Construction Yard is in the rebuild/planned queue, return to its exact site.
    for(const auto& entry : rebuildQueue) {
        if(entry.itemID == Structure_ConstructionYard && entry.location.isValid()) {
            if(isFootprintFree(entry.location.x, entry.location.y, true)) {
                return entry.location;
            }
        }
    }

    // Otherwise find a spacious rock plateau: search near the MCV first, then the entire map so an
    // MCV built far from open rock never stalls idle.
    auto searchBox = [&](int minX, int maxX, int minY, int maxY) -> Coord {
        Coord best = Coord::Invalid();
        int bestScore = -(1 << 29);
        for(int y = minY; y <= maxY; ++y) {
            for(int x = minX; x <= maxX; ++x) {
                if(!isFootprintFree(x, y, false)) continue;
                int rockCount = 0;
                for(int dy = -3; dy <= 5; ++dy) {
                    for(int dx = -3; dx <= 5; ++dx) {
                        if(getMap().tileExists(x + dx, y + dy)
                           && getMap().isBuildableRock(x + dx, y + dy)) {
                            ++rockCount;
                        }
                    }
                }
                const int dist = octileDistance(start, Coord(x, y));
                const int score = rockCount * 10 - dist * 8;
                if(score > bestScore) {
                    bestScore = score;
                    best = Coord(x, y);
                }
            }
        }
        return best;
    };

    const int radius = 16;
    Coord best = searchBox(std::max(1, start.x - radius), std::min(mapW - 3, start.x + radius),
                           std::max(1, start.y - radius), std::min(mapH - 3, start.y + radius));
    if(!best.isValid()) {
        best = searchBox(1, mapW - 3, 1, mapH - 3);
    }
    return best;
}

void RazorAIPlayer::updateMCV(const MCV* pMCV) {
    if(pMCV == nullptr || !pMCV->isRespondable() || pMCV->getDeploymentTimer() > 0) return;
    if(getHouse()->getNumItems(Structure_ConstructionYard) > 0) return;

    const Coord loc = pMCV->getLocation();
    const Coord target = findMcvDeployLocation(pMCV);
    if(!target.isValid()) {
        if(pMCV->canDeploy()) doDeploy(pMCV);
        return;
    }

    // Check whether target matches a planned/queued Construction Yard site.
    bool queuedSite = false;
    for(const auto& entry : rebuildQueue) {
        if(entry.itemID == Structure_ConstructionYard && entry.location == target) {
            queuedSite = true;
            break;
        }
    }

    // Nudge own units out of the 2x2 deployment plot when the MCV is close.
    if(octileDistance(loc, target) <= 3) {
        for(int dy = 0; dy < 2; ++dy) {
            for(int dx = 0; dx < 2; ++dx) {
                const Coord tilePos(target.x + dx, target.y + dy);
                if(!getMap().tileExists(tilePos)) continue;
                const ObjectBase* blocker = getMap().getTile(tilePos)->getGroundObject();
                if(blocker != nullptr && blocker != pMCV && blocker->isAUnit() && blocker->getOwner() == getHouse()) {
                    const auto* pBlocker = static_cast<const UnitBase*>(blocker);
                    if(pBlocker->isRespondable() && !pBlocker->isMoving()) {
                        const Coord away(std::clamp(target.x - 2, 1, getMap().getSizeX() - 2),
                                         std::clamp(target.y + 3, 1, getMap().getSizeY() - 2));
                        doMove2Pos(pBlocker, away.x, away.y, false);
                    }
                }
            }
        }
    }

    const bool arrived = queuedSite ? (loc == target) : (octileDistance(loc, target) <= 1);
    if(arrived && pMCV->canDeploy()) {
        doDeploy(pMCV);
        for(auto it = rebuildQueue.begin(); it != rebuildQueue.end(); ++it) {
            if(it->itemID == Structure_ConstructionYard) {
                rebuildQueue.erase(it);
                break;
            }
        }
        return;
    }

    if(!pMCV->isMoving() || pMCV->getDestination() != target) {
        doMove2Pos(pMCV, target.x, target.y, true);
    }
}

int RazorAIPlayer::nextTeamTargetSize() {
    const int base = std::clamp(waveThreshold(), 3, 5);
    if(base <= 3) return getRandomGen().rand(3, 4);
    if(base >= 5) return getRandomGen().rand(4, 5);
    return getRandomGen().rand(3, 5);
}

void RazorAIPlayer::assignUnitToFormingTeam(Uint32 unitID) {
    for(auto& team : combatTeams) {
        if(!team.attacking && static_cast<int>(team.memberIDs.size()) < team.targetSize) {
            if(std::find(team.memberIDs.begin(), team.memberIDs.end(), unitID) == team.memberIDs.end()) {
                team.memberIDs.push_back(unitID);
            }
            return;
        }
    }
    CombatTeam fresh;
    fresh.attacking = false;
    fresh.targetSize = nextTeamTargetSize();
    fresh.memberIDs.push_back(unitID);
    combatTeams.push_back(std::move(fresh));
}

void RazorAIPlayer::ensureCombatTeamsPopulated() {
    // Reconstruct or catch any produced combat unit not currently tracked (e.g. after save/load).
    const House* house = getHouse();
    auto isTracked = [&](Uint32 id) {
        for(const auto& team : combatTeams) {
            if(std::find(team.memberIDs.begin(), team.memberIDs.end(), id) != team.memberIDs.end()) {
                return true;
            }
        }
        return false;
    };

    for(const UnitBase* pUnit : getUnitList()) {
        if(pUnit->getOwner() != house || !isCombatUnit(pUnit) || pUnit->isByScenario()) continue;
        if(isTracked(pUnit->getObjectID())) continue;
        if(pUnit->getAttackMode() == HUNT) {
            bool added = false;
            for(auto& team : combatTeams) {
                if(team.attacking && static_cast<int>(team.memberIDs.size()) < 5) {
                    team.memberIDs.push_back(pUnit->getObjectID());
                    added = true;
                    break;
                }
            }
            if(!added) {
                CombatTeam active;
                active.attacking = true;
                active.targetSize = 4;
                active.memberIDs.push_back(pUnit->getObjectID());
                combatTeams.push_back(std::move(active));
            }
        } else if(pUnit->getAttackMode() == AREAGUARD || pUnit->getAttackMode() == GUARD) {
            assignUnitToFormingTeam(pUnit->getObjectID());
        }
    }
}

void RazorAIPlayer::updateCombatTeams(bool hasRepairYard, int credits) {
    const House* house = getHouse();
    ensureCombatTeamsPopulated();

    // Pick a rally/escort anchor: prefer an active friendly Harvester, else main base center.
    std::vector<Coord> escortAnchors;
    for(const UnitBase* pUnit : getUnitList()) {
        if(pUnit->getOwner() == house && pUnit->getItemID() == Unit_Harvester && pUnit->isActive()) {
            escortAnchors.push_back(pUnit->getLocation());
        }
    }
    const Coord baseCenter = house->getCenterOfMainBase();

    // 1. Prune dead, captured, or invalid members from every team.
    for(auto& team : combatTeams) {
        team.memberIDs.erase(
            std::remove_if(team.memberIDs.begin(), team.memberIDs.end(), [&](Uint32 id) {
                const ObjectBase* obj = getObject(id);
                if(obj == nullptr || !obj->isAUnit() || obj->getOwner() != house) return true;
                const auto* u = static_cast<const UnitBase*>(obj);
                return !isCombatUnit(u);
            }),
            team.memberIDs.end());
    }
    combatTeams.erase(
        std::remove_if(combatTeams.begin(), combatTeams.end(),
                       [](const CombatTeam& t) { return t.memberIDs.empty(); }),
        combatTeams.end());

    // 2. Retreat depleted attacking teams (< 3 survivors): send damaged ground vehicles to repair
    //    and regroup all survivors into forming teams.
    std::vector<Uint32> regroupSurvivors;
    for(auto it = combatTeams.begin(); it != combatTeams.end(); ) {
        if(it->attacking && it->memberIDs.size() < 3) {
            for(Uint32 id : it->memberIDs) {
                const auto* pUnit = static_cast<const UnitBase*>(getObject(id));
                if(pUnit == nullptr) continue;
                const bool sentToRepair = hasRepairYard && credits > 200
                    && pUnit->isAGroundUnit()
                    && pUnit->isEligibleForRepair()
                    && pUnit->getHealth() < pUnit->getMaxHealth();
                if(sentToRepair) {
                    const bool alreadyRepairing = pUnit->getTarget() != nullptr
                        && pUnit->getTarget()->getItemID() == Structure_RepairYard;
                    if(!alreadyRepairing) doRepair(pUnit);
                } else {
                    doSetAttackMode(pUnit, AREAGUARD);
                    const Coord retreatTo = !escortAnchors.empty() ? escortAnchors.front() : baseCenter;
                    if(retreatTo.isValid() && octileDistance(pUnit->getLocation(), retreatTo) > 5) {
                        doMove2Pos(pUnit, retreatTo.x, retreatTo.y, false);
                    }
                }
                regroupSurvivors.push_back(id);
            }
            it = combatTeams.erase(it);
        } else {
            ++it;
        }
    }
    for(Uint32 id : regroupSurvivors) {
        assignUnitToFormingTeam(id);
    }

    // 3. Advance forming teams (escort harvesters until full, then launch attack)
    //    and keep attacking teams pressing their attack simultaneously.
    for(size_t ti = 0; ti < combatTeams.size(); ++ti) {
        auto& team = combatTeams[ti];
        if(!team.attacking) {
            std::vector<const UnitBase*> ready;
            ready.reserve(team.memberIDs.size());
            for(Uint32 id : team.memberIDs) {
                const auto* pUnit = static_cast<const UnitBase*>(getObject(id));
                if(pUnit == nullptr) continue;
                const bool headingToRepair = pUnit->getTarget() != nullptr
                    && pUnit->getTarget()->getItemID() == Structure_RepairYard;
                if(!headingToRepair) {
                    ready.push_back(pUnit);
                }
            }

            if(house->isAIActivated() && static_cast<int>(ready.size()) >= team.targetSize) {
                team.attacking = true;
                attackWaveCounter = 0;
                for(const UnitBase* pUnit : ready) {
                    doSetAttackMode(pUnit, HUNT);
                    const ObjectBase* target = findBestTarget(pUnit);
                    if(target != nullptr) {
                        doAttackObject(pUnit, target, false);
                    }
                }
            } else {
                // Escort a friendly harvester (or base center if none) while forming.
                const Coord escortPos = !escortAnchors.empty()
                    ? escortAnchors[ti % escortAnchors.size()]
                    : baseCenter;
                for(const UnitBase* pUnit : ready) {
                    if(pUnit->hasATarget()) continue;
                    if(pUnit->getAttackMode() != AREAGUARD) {
                        doSetAttackMode(pUnit, AREAGUARD);
                    }
                    if(escortPos.isValid() && !pUnit->isMoving()
                       && octileDistance(pUnit->getLocation(), escortPos) > 6) {
                        doMove2Pos(pUnit, escortPos.x, escortPos.y, false);
                    }
                }
            }
        } else {
            for(Uint32 id : team.memberIDs) {
                const auto* pUnit = static_cast<const UnitBase*>(getObject(id));
                if(pUnit == nullptr) continue;
                if(pUnit->getAttackMode() != HUNT) {
                    doSetAttackMode(pUnit, HUNT);
                }
                if(!pUnit->hasATarget()) {
                    if(const ObjectBase* target = findBestTarget(pUnit)) {
                        doAttackObject(pUnit, target, false);
                    }
                }
            }
        }
    }
}

void RazorAIPlayer::updateUnits() {
    const House* house = getHouse();
    const bool hasRepairYard = house->getNumItems(Structure_RepairYard) > 0;
    const bool hasRefinery = house->getNumItems(Structure_Refinery) > 0;
    const int credits = house->getCredits();

    std::vector<const MCV*> mcvs;

    for(const UnitBase* pUnit : getUnitList()) {
        if(pUnit->getOwner() != house || !pUnit->isRespondable()) continue;

        const Uint32 id = pUnit->getItemID();
        if(id == Unit_MCV) {
            mcvs.push_back(static_cast<const MCV*>(pUnit));
            continue;
        }

        if(id == Unit_Harvester) {
            const auto* pHarv = static_cast<const Harvester*>(pUnit);
            const bool headingToRepair = pHarv->getTarget() != nullptr
                && pHarv->getTarget()->getItemID() == Structure_RepairYard;
            if(hasRepairYard && credits > 100 && pHarv->isEligibleForRepair()
               && pHarv->getHealth() < pHarv->getMaxHealth() / 2 && !headingToRepair) {
                doRepair(pHarv);
            } else if(hasRefinery && !pHarv->isHarvesting() && !pHarv->isReturning()
                      && !pHarv->isMoving() && pHarv->getAttackMode() == STOP) {
                doSetAttackMode(pHarv, HARVEST);
            }
            continue;
        }

        if(id == Unit_Saboteur && hackNow() != MegaDriveHack::FullVersion) {
            if(pUnit->getAttackMode() != HUNT) doSetAttackMode(pUnit, HUNT);
            if(!pUnit->hasATarget() || !pUnit->getTarget()->isAStructure()) {
                if(const ObjectBase* target = findBestTarget(pUnit)) doAttackObject(pUnit, target, true);
            }
            continue;
        }
        if(pUnit->getAttackMode() == SABOTAGE) continue;
        if(!isCombatUnit(pUnit)) continue;

        // Send badly damaged non-hunting ground vehicles to Repair Yard if one exists.
        if(hasRepairYard && credits > 200 && pUnit->isAGroundUnit()
           && pUnit->isEligibleForRepair()
           && pUnit->getHealth() < pUnit->getMaxHealth() / 2
           && pUnit->getAttackMode() != HUNT) {
            const bool headingToRepair = pUnit->getTarget() != nullptr
                && pUnit->getTarget()->getItemID() == Structure_RepairYard;
            if(!headingToRepair) {
                doRepair(pUnit);
                continue;
            }
        }

        // Pre-placed scenario hunters still acquire targets normally.
        if(pUnit->isByScenario() && pUnit->getAttackMode() == HUNT && !pUnit->hasATarget()) {
            if(const ObjectBase* target = findBestTarget(pUnit)) {
                doAttackObject(pUnit, target, false);
            }
        }
    }

    for(const MCV* pMCV : mcvs) {
        updateMCV(pMCV);
    }

    updateCombatTeams(hasRepairYard, credits);
}
