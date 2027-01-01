#include <dunecity/PowerRules.h>
#include <dunecity/CityConstants.h>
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

#include <House.h>
#include <Achievements/AchievementEvents.h>

#include <globals.h>
#include <sand.h>

#include <FileClasses/TextManager.h>

#include <players/PlayerFactory.h>
#include <players/AIPlayer.h>
#include <players/CampaignAIPlayer.h>
#include <players/QuantBot.h>
#include <players/RazorAIPlayer.h>
#include <players/HumanPlayer.h>


#include <Game.h>
#include <GameInterface.h>
#include <Map.h>
#include <SoundPlayer.h>
#include <mod/ModManager.h>
#include <dunecity/RefineryPlacement.h>

#include <structures/StructureBase.h>
#include <structures/Airport.h>
#include <structures/BuilderBase.h>
#include <structures/ZoneStructure.h>
#include <structures/Refinery.h>
#include <structures/HarvesterDropoff.h>
#include <structures/ConstructionYard.h>
#include <structures/ResearchLab.h>
#include <units/Carryall.h>

#include <limits>
#include <vector>
#include <units/Harvester.h>

#include <misc/exceptions.h>
#include <misc/format.h>

#include <algorithm>

House::House(int newHouse, int newCredits, int maxUnits, int maxHarvesters, Uint8 teamID, int quota) : choam(this) {
    House::init();

    houseID = ((newHouse >= 0) && (newHouse < NUM_HOUSES)) ? newHouse :  0;
    this->teamID = teamID;

    storedCredits = 0;
    // Starting cash is deliberately not measured against the storage capacity:
    // a house is created before its structures are placed, so at this point the
    // capacity of every house on the map is still zero.
    startingCredits = std::clamp(currentGame
        ? currentGame->getGameInitSettings().campaignStartingCredits(newCredits, houseID)
        : newCredits, 0, MAX_GAME_CREDITS);
    cityCredits = 0;
    cityTaxReceipts = 0;
    oldCredits = lround(storedCredits+startingCredits+cityCredits);

    this->maxUnits = maxUnits;
    this->maxHarvesters = maxHarvesters;
    this->quota = quota;

    bHadContactWithEnemy = false;
    bHadDirectContactWithEnemy = false;
    isAIActive = false;
    doneFullScaleAttack = false;

    unitBuiltValue = 0;
    structureBuiltValue = 0;
    militaryValue = 0;
    killValue = 0;
    lossValue = 0;
    numBuiltUnits = 0;
    numBuiltStructures = 0;
    destroyedValue = 0;
    numDestroyedUnits = 0;
    numDestroyedStructures = 0;
    harvestedSpice = 0;
    producedPower = 0;
    powerUsageTimer = 0;
}




House::House(InputStream& stream) : choam(this) {
    House::init();

    houseID = stream.readUint8();
    teamID = stream.readUint8();
    // A save from before 9873 has the Natives house on team 0, with the anonymous houses.
    if(houseID == HOUSE_NATIVES) teamID = NATIVES_TEAM;
    autoRepairEnabled = currentGame && currentGame->getLoadedSavegameVersion() >= 9824
        ? stream.readBool() : false;
    repairReturnEnabled = currentGame
            && currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_REPAIR_RETURN
        ? stream.readBool() : true;
    concreteFirstEnabled = currentGame
            && currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_CONCRETE_FIRST
        ? stream.readBool() : true;
    autoUpgradeEnabled = currentGame
            && currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_AUTO_UPGRADE
        ? stream.readBool() : false;

    // Storage capacity is reconstructed after the houses, but the absolute
    // credit ceiling applies immediately, even while loading an older save.
    storedCredits = stream.readFixPoint();
    startingCredits = stream.readFixPoint();
    if (currentGame && currentGame->getLoadedSavegameVersion() >= 9817) {
        cityCredits = stream.readFixPoint();
    } else {
        cityCredits = 0;
    }
    enforceCreditCeiling();
    // SAVEGAMEVERSION 9841+ persists the cumulative tax statistic. Older saves
    // never recorded it, so they continue the mission from zero rather than
    // inventing a past total.
    if (currentGame && currentGame->getLoadedSavegameVersion() >= 9841) {
        cityTaxReceipts = std::clamp(stream.readFixPoint(), FixPoint(0), FixPoint(MAX_CITY_TAX_RECEIPTS));
    } else {
        cityTaxReceipts = 0;
    }
    // SAVEGAMEVERSION 9851+ persists the delivery income factor. A save from before it was
    // played at the original rate, so that is what resuming it means. A save that does carry
    // the field but carries a factor this build does not accept is refused rather than
    // defaulted: continuing such a match at 1x would quietly change its economy.
    if (currentGame && currentGame->getLoadedSavegameVersion() >= SpiceIncome::kFirstSavegameVersion) {
        const Uint32 savedMultiplier = stream.readUint32();
        if(!SpiceIncome::isValid(savedMultiplier)) {
            THROW(std::runtime_error, "House::House(): invalid saved spice income factor "
                + std::to_string(savedMultiplier) + ".");
        }
        spiceIncomeMultiplier = savedMultiplier;
    } else {
        spiceIncomeMultiplier = SpiceIncome::kDefault;
    }
    oldCredits = lround(storedCredits+startingCredits+cityCredits);
    maxUnits = stream.readSint32();
    maxHarvesters = stream.readSint32();
    quota = stream.readSint32();

    // Backward compatibility: Old saves (< 9803) only have 2 bools, new saves have 4
    // NOTE: Requires currentGame to be set (it is during load)
    if (currentGame && currentGame->getLoadedSavegameVersion() < 9803) {
        // Old save: only read original 2 flags, default new AI flags to false
        stream.readBools(&bHadContactWithEnemy, &bHadDirectContactWithEnemy);
        isAIActive = false;
        doneFullScaleAttack = false;
    } else {
        // New save: read all 4 flags
        stream.readBools(&bHadContactWithEnemy, &bHadDirectContactWithEnemy, &isAIActive, &doneFullScaleAttack);
    }

    unitBuiltValue = stream.readUint32();
    structureBuiltValue = stream.readUint32();
    militaryValue = stream.readUint32();
    killValue = stream.readUint32();
    lossValue = stream.readUint32();
    numBuiltUnits = stream.readUint32();
    numBuiltStructures = stream.readUint32();
    destroyedValue = stream.readUint32();
    numDestroyedUnits = stream.readUint32();
    numDestroyedStructures = stream.readUint32();
    if (currentGame && currentGame->getLoadedSavegameVersion() >= 9826) {
        const auto count = stream.readUint32();
        for (Uint32 i=0; i<count; ++i) {
            CombatReward::Totals reward; reward.load(stream);
            const auto damage = stream.readSint32();
            const auto losses = stream.readSint32();
            if (i < Num_ItemID) { combatRewards[i]=reward; numItemDamageInflicted[i]=damage; numItemLosses[i]=losses; }
        }
    }
    // Measured Deviator contribution. A save from before the ledger change carries the old
    // flat conversion estimate instead; dropping it keeps the two accountings from mixing.
    if (currentGame && currentGame->getLoadedSavegameVersion() >= 9849) {
        deviationCounters.load(stream);
    } else {
        DeviationReward::migrateLegacyLedger(*this);
    }
    harvestedSpice = stream.readFixPoint();
    producedPower = stream.readSint32();
    powerUsageTimer = stream.readSint32();

    choam.load(stream);

    Uint32 numAITeams = stream.readUint32();
    for(Uint32 i = 0; i < numAITeams; i++) {
        aiteams.emplace_back(stream);
    }

    Uint32 numPlayers = stream.readUint32();
    for(Uint32 i = 0; i < numPlayers; i++) {
        std::string playerclass = stream.readString();
        const PlayerFactory::PlayerData* pPlayerData = PlayerFactory::getByPlayerClass(playerclass);
        if(pPlayerData == nullptr) {
            SDL_Log("Warning: Cannot load player '%s'", playerclass.c_str());
        } else {
            addPlayer(pPlayerData->load(stream,this));
        }
    }
    if(currentGame && currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_TORNIE546) {
        structuresSold = stream.readUint32();
        saleCredits = stream.readUint32();
        loadRadarResearch(stream);
    }
    if(currentGame && currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_RESEARCH_LAB) {
        researchedTechLevel = stream.readSint32();
        techResearchTarget = stream.readSint32();
        techResearchRemaining = stream.readSint32();
        techResearchLabID = stream.readUint32();
        // Paid timers survive policy changes and resaves; today's quote is not
        // an upper bound on an already-running study.
        if(researchedTechLevel < 1 || researchedTechLevel > 9
           || techResearchTarget < 0 || techResearchTarget > 9
           || techResearchRemaining < 0
           || (techResearchTarget == 0 && (techResearchRemaining != 0 || techResearchLabID != NONE_ID))
           || (techResearchTarget != 0
               && (techResearchTarget != researchedTechLevel + 1 || techResearchLabID == NONE_ID
                   || techResearchRemaining == 0))) {
            THROW(std::runtime_error, "Invalid house technology research state");
        }
        if(currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_RESEARCH_INSTALLMENTS) {
            techResearchInstallment = stream.readBool();
            techResearchTotalCost = stream.readSint32();
            techResearchTotalCycles = stream.readSint32();
            techResearchPaid = stream.readFixPoint();
            if(!isTechResearchActive()) {
                if(techResearchInstallment || techResearchTotalCost != 0
                   || techResearchTotalCycles != 0 || techResearchPaid != 0)
                    THROW(std::runtime_error, "Invalid idle technology research payment state");
            } else {
                if(techResearchTotalCost <= 0 || techResearchTotalCycles < techResearchRemaining
                   || techResearchPaid < 0 || techResearchPaid > FixPoint(techResearchTotalCost))
                    THROW(std::runtime_error, "Invalid active technology research payment state");
                if(techResearchInstallment) {
                    const auto funded = FixPoint::FromRawValue(TechResearch::cumulativeDueRaw(
                        FixPoint(techResearchTotalCost).getRawValue(),
                        techResearchTotalCycles - techResearchRemaining, techResearchTotalCycles));
                    if(techResearchPaid < funded || techResearchPaid > nextTechResearchDue())
                        THROW(std::runtime_error, "Invalid technology research installment progress");
                } else if(techResearchPaid != FixPoint(techResearchTotalCost)) {
                    THROW(std::runtime_error, "Invalid prepaid technology research state");
                }
            }
        } else if(isTechResearchActive()) {
            // Old formats only saved a prepaid countdown, not its original terms.
            // Keep every remaining cycle and mark the study fully paid, even if
            // a continuation later opts into installments or a different pace.
            const auto pace = currentGame->getGameInitSettings().getGameOptions().researchPace;
            techResearchTotalCost = TechResearch::cost(techResearchTarget, pace);
            techResearchTotalCycles = std::max(techResearchRemaining, techResearchCycles(techResearchTarget));
            techResearchPaid = techResearchTotalCost;
        }
    }
    // SAVEGAMEVERSION_AIR_RAID_RECORD: the bombs on this house's buildings and the turrets
    // ordered in answer. A house from an older save has not been bombed.
    if(currentGame && currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_AIR_RAID_RECORD) {
        loadAirRaid(stream);
    }
}




void House::init() {
    ai = true;
    researchedTechLevel = std::clamp(currentGame ? currentGame->techLevel : 1, 1, 9);
    techResearchTarget = 0;
    techResearchRemaining = 0;
    techResearchLabID = NONE_ID;
    techResearchInstallment = false;
    techResearchTotalCost = 0;
    techResearchTotalCycles = 0;
    techResearchPaid = 0;

    numUnits = 0;
    numStructures = 0;
    for(int i=0;i<Num_ItemID;i++) {
        numItem[i] = 0;
        numItemBuilt[i] = 0;
        numItemKills[i] = 0;
        numItemLosses[i] = 0;
        numItemDamageInflicted[i] = 0;
    }

    capacity = 0;
    powerRequirement = 0;

    // Every house earns the original rate until a lobby row says otherwise. Campaign and
    // skirmish never set it, and neither does an old save.
    spiceIncomeMultiplier = SpiceIncome::kDefault;

    nextStorageWarningCycle = 0;

    numVisibleEnemyUnits = 0;
    numVisibleFriendlyUnits = 0;
}




House::~House() = default;




void House::save(OutputStream& stream) const {
    stream.writeUint8(houseID);
    stream.writeUint8(teamID);
    stream.writeBool(autoRepairEnabled);
    stream.writeBool(repairReturnEnabled);
    stream.writeBool(concreteFirstEnabled);
    stream.writeBool(autoUpgradeEnabled);

    stream.writeFixPoint(storedCredits);
    stream.writeFixPoint(startingCredits);
    stream.writeFixPoint(cityCredits);
    stream.writeFixPoint(cityTaxReceipts);
    stream.writeUint32(spiceIncomeMultiplier);
    stream.writeSint32(maxUnits);
    stream.writeSint32(maxHarvesters);
    stream.writeSint32(quota);

    stream.writeBools(bHadContactWithEnemy, bHadDirectContactWithEnemy, isAIActive, doneFullScaleAttack);

    stream.writeUint32(unitBuiltValue);
    stream.writeUint32(structureBuiltValue);
    stream.writeUint32(militaryValue);
    stream.writeUint32(killValue);
    stream.writeUint32(lossValue);
    stream.writeUint32(numBuiltUnits);
    stream.writeUint32(numBuiltStructures);
    stream.writeUint32(destroyedValue);
    stream.writeUint32(numDestroyedUnits);
    stream.writeUint32(numDestroyedStructures);
    stream.writeUint32(Num_ItemID);
    for (int i=0; i<Num_ItemID; ++i) {
        combatRewards[i].save(stream);
        stream.writeSint32(numItemDamageInflicted[i]); stream.writeSint32(numItemLosses[i]);
    }
    deviationCounters.save(stream);
    stream.writeFixPoint(harvestedSpice);
    stream.writeSint32(producedPower);
    stream.writeSint32(powerUsageTimer);

    choam.save(stream);

    stream.writeUint32(aiteams.size());
    for(const auto& aiteam : aiteams) {
        aiteam.save(stream);
    }

    stream.writeUint32(players.size());
    for(const auto& pPlayer : players) {
        stream.writeString(pPlayer->getPlayerclass());
        pPlayer->save(stream);
    }
    stream.writeUint32(structuresSold);
    stream.writeUint32(saleCredits);
    saveRadarResearch(stream);
    stream.writeSint32(researchedTechLevel);
    stream.writeSint32(techResearchTarget);
    stream.writeSint32(techResearchRemaining);
    stream.writeUint32(techResearchLabID);
    stream.writeBool(techResearchInstallment);
    stream.writeSint32(techResearchTotalCost);
    stream.writeSint32(techResearchTotalCycles);
    stream.writeFixPoint(techResearchPaid);
    saveAirRaid(stream);
}

// The record of city airplane bombs on this house's buildings (QuantBotAirDefencePolicy::
// RaidRecord): QuantBot's AirRaidTurrets rule reads it, so a loaded game must answer a raid
// exactly as the saved one would have. At most 10 + 8 x 8 bytes.
void House::saveAirRaid(OutputStream& stream) const {
    stream.writeUint32(airRaid.lastHitCycle);
    stream.writeUint32(airRaid.lastTurretCycle);
    stream.writeUint8(airRaid.turretsOrdered);
    stream.writeUint8(airRaid.hitCount);
    for(int i = 0; i < airRaid.hitCount; ++i) {
        stream.writeSint16(airRaid.hits[i].x);
        stream.writeSint16(airRaid.hits[i].y);
        stream.writeUint32(airRaid.hits[i].cycle);
    }
}

void House::loadAirRaid(InputStream& stream) {
    airRaid = QuantBotAirDefencePolicy::RaidRecord();
    airRaid.lastHitCycle = stream.readUint32();
    airRaid.lastTurretCycle = stream.readUint32();
    airRaid.turretsOrdered = stream.readUint8();
    airRaid.hitCount = stream.readUint8();
    if(airRaid.hitCount > QuantBotAirDefencePolicy::kMaxHits) {
        THROW(std::runtime_error, "Invalid house air raid record");
    }
    for(int i = 0; i < airRaid.hitCount; ++i) {
        airRaid.hits[i].x = stream.readSint16();
        airRaid.hits[i].y = stream.readSint16();
        airRaid.hits[i].cycle = stream.readUint32();
    }
}




void House::configureNetworkPlayers(const std::vector<std::pair<std::string, std::string>>& desired) {
    if(desired.empty() || desired.size()>2 || desired.size()<players.size())
        THROW(std::runtime_error,"Invalid resumed controller roster.");
    auto existing=players.begin();
    for(size_t i=0;i<desired.size();++i) {
        const auto& [name, type]=desired[i];
        if(existing==players.end()) {
            if(type!=HUMANPLAYERCLASS) THROW(std::runtime_error,"Only a human may join a running house.");
            const auto* factory=PlayerFactory::getByPlayerClass(type);
            addPlayer(factory->create(this,name));
            break;
        }
        Player* previous=existing->get();
        if(previous->getPlayerclass()!=type || previous->getPlayername()!=name) {
            if(dynamic_cast<HumanPlayer*>(previous) || type!=HUMANPLAYERCLASS)
                THROW(std::runtime_error,"A join request cannot replace an existing human.");
            auto replacement=PlayerFactory::getByPlayerClass(type)->create(this,name);
            replacement->playerID=previous->getPlayerID();
            currentGame->unregisterPlayer(previous);
            *existing=std::move(replacement);
            currentGame->registerPlayer(existing->get());
        }
        ++existing;
    }
    ai=std::none_of(players.begin(),players.end(),[](const auto& p){return dynamic_cast<HumanPlayer*>(p.get())!=nullptr;});
}

void House::configureCoopPlayers(const std::vector<std::pair<std::string, std::string>>& desired) {
    // The lobby lets the host start alone with the partner seat open, exactly as a new co-op
    // campaign does: one human controller now, a partner may join the running game later.
    if(desired.empty() || desired.size() > 2 || desired.front().second != HUMANPLAYERCLASS || players.empty()
       || dynamic_cast<HumanPlayer*>(players.front().get()) == nullptr)
        THROW(std::runtime_error, "Co-op requires a saved house led by a human player.");
    // Keep the first human's tutorial and statistics state and stable player ID.
    currentGame->unregisterPlayer(players.front().get());
    players.front()->setPlayername(desired.front().first);
    currentGame->registerPlayer(players.front().get());
    if(desired.size() == 1) {
        // A partner the save held is not taking part in this session.
        while(players.size() > 1) {
            currentGame->unregisterPlayer(players.back().get());
            players.pop_back();
        }
        ai = false;
        return;
    }
    if(players.size() == 2 && players.back()->getPlayerclass() == desired.back().second) {
        currentGame->unregisterPlayer(players.back().get());
        players.back()->setPlayername(desired.back().first);
        currentGame->registerPlayer(players.back().get());
        ai = false;
        return;
    }
    while(players.size() > 1) {
        currentGame->unregisterPlayer(players.back().get());
        players.pop_back();
    }
    const auto* factory = PlayerFactory::getByPlayerClass(desired.back().second);
    if(!factory) THROW(std::runtime_error, "Unknown co-op controller.");
    addPlayer(factory->create(this, desired.back().first));
    ai = false;
}

void House::configureCampaignCoopPlayers(const std::vector<std::pair<std::string, std::string>>& desired) {
    if(desired.empty() || desired.size() > 2 || !currentGame->isCoopCampaign())
        THROW(std::runtime_error, "Invalid co-op campaign controller roster.");
    while(players.size() > desired.size()) {
        currentGame->unregisterPlayer(players.back().get());
        players.pop_back();
    }
    auto existing = players.begin();
    for(const auto& [name, type] : desired) {
        const auto* factory = PlayerFactory::getByPlayerClass(type);
        if(!factory) THROW(std::runtime_error, "Unknown co-op campaign controller.");
        if(existing == players.end()) {
            addPlayer(factory->create(this, name));
            existing = players.end();
            continue;
        }
        Player* previous = existing->get();
        currentGame->unregisterPlayer(previous);
        if(previous->getPlayerclass() == type) {
            previous->setPlayername(name);
        } else {
            auto replacement = factory->create(this, name);
            replacement->playerID = previous->getPlayerID();
            *existing = std::move(replacement);
        }
        currentGame->registerPlayer(existing->get());
        ++existing;
    }
    ai = std::none_of(players.begin(), players.end(), [](const auto& player) {
        return dynamic_cast<HumanPlayer*>(player.get()) != nullptr;
    });
}

void House::addPlayer(std::unique_ptr<Player> newPlayer) {
    Player* pNewPlayer = newPlayer.get();

    if(dynamic_cast<HumanPlayer*>(pNewPlayer) != nullptr && players.empty()) {
        ai = false;
    } else {
        ai = true;
    }

    players.push_back(std::move(newPlayer));
    if(isCoopGameType(currentGame->gameType) || currentGame->isCoopCampaign()) {
        ai = std::none_of(players.begin(), players.end(), [](const auto& player) {
            return dynamic_cast<HumanPlayer*>(player.get()) != nullptr;
        });
    }

    Uint8 newPlayerID = static_cast<Uint8>((houseID << 4) | players.size());
    pNewPlayer->playerID = newPlayerID;

    currentGame->registerPlayer(pNewPlayer);
}


bool House::isPowerRequired() const {
    if (!currentGame) return true;
    const auto& mod = currentGame->getGameInitSettings().getModName();
    return DuneCity::powerRulesEnabled(currentGame->isCitySimEnabled(), mod, ModManager::instance().isVanillaRules(mod));
}

bool House::hasPower() const {
    return !isPowerRequired() || producedPower >= powerRequirement;
}

void House::setProducedPower(int newPower) {
    producedPower = newPower;
}

int House::getNumHarvesters() const {
    const int ordinary = numItem[Unit_Harvester] + numItem[Unit_RebelHarvester];
    return ordinary + (ModManager::instance().isTornieFamilyContentActive()
        ? numItem[Unit_FastHarvester] + numItem[Unit_CapacityHarvester] : 0);
}

bool House::hasRefinery() const {
    return numItem[Structure_Refinery] + numItem[Structure_Worfinery] > 0
        || (ModManager::instance().isTornieFamilyContentActive() && numItem[Structure_Doublefinery] > 0);
}

bool House::isAlive() const {
    // Walls and parks alone do not keep a house in the game.
    const int defenses = ModManager::instance().isMegaDriveContentActive()
        ? numItem[Structure_GunTurret] + numItem[Structure_RocketTurret] : 0;
    if(teamID == 0 || isNatives()
       || numStructures - numItem[Structure_Wall] - numItem[Structure_Park] - defenses > 0) return true;
    // Tournament Edition: a player whose last building falls has lost, whatever units are left. One that has yet to
    // deploy its MCV plays on.
    if(ModManager::instance().getMegaDriveHack() == MegaDriveHack::TournamentEdition
       && (numBuiltStructures > 0 || std::any_of(numItemLosses + Structure_FirstID, numItemLosses + Structure_LastID + 1,
                                                  [](int lost) { return lost > 0; })))
        return false;
    const int fightingUnits = numUnits - numItem[Unit_Carryall] - numItem[Unit_ChemicalCarryall]
        - getNumHarvesters() - numItem[Unit_Frigate] - numItem[Unit_Sandworm]
        - numItem[Unit_AmbientAirplane] - numItem[Unit_AmbientHelicopter];
    if(fightingUnits <= 0) return false;
    // Infantry sheltering in a zone another team owns (a Deviator's capture that ran out
    // inside) sits in a building the house no longer has: it does not keep the house alive.
    int sheltered = 0;
    for(const UnitBase* unit : unitList) {
        if(unit->getOriginalHouseID() != houseID || unit->isActive() || !unit->isPickedUp()) continue;
        const ZoneStructure* host = unit->getGarrisonHost();
        if(host != nullptr && host->getOwner()->getTeamID() != teamID) ++sheltered;
    }
    return fightingUnits > sheltered;
}

namespace {
/// Called worms take no place in the unit limit, but those Full Version's House IX makes do.
int uncountedWorms(const House& house) {
    return ModManager::instance().isMegaDriveContentActive() && currentGame->megaDriveRules().ownFactoryLists
        ? 0 : house.getNumItems(Unit_TameSandworm);
}

bool usesSharedAlliedAILimit(const House& house) {
    return currentGame != nullptr
        && house.isAI()
        && ModManager::instance().isMegaDriveContentActive()
        && currentGame->getGameInitSettings().isRazorMissionsCampaign()
        && currentGame->getGameInitSettings().getGameOptions().maximumNumberOfUnitsOverride < 0;
}

int houseGroundUnitCount(const House& house, bool ceilSquads) {
    int ground = house.getNumUnits() - house.getNumItems(Unit_Soldier) - house.getNumItems(Unit_Trooper)
        - house.getNumItems(Unit_Carryall) - house.getNumItems(Unit_ChemicalCarryall)
        - house.getNumItems(Unit_Ornithopter) - house.getNumItems(Unit_Sandworm);
    if(ModManager::instance().usesExtendedUnits()) {
        ground -= house.getNumItems(Unit_EliteOrnithopter) + uncountedWorms(house);
    }
    const int squad = currentGame->menPerOrder(Unit_Infantry);
    const int soldiers = house.getNumItems(Unit_Soldier);
    const int troopers = house.getNumItems(Unit_Trooper);
    if(ceilSquads) {
        return ground + (soldiers + squad - 1) / squad + (troopers + squad - 1) / squad;
    }
    return ground + soldiers / squad + troopers / squad;
}

int houseAirUnitCount(const House& house) {
    return house.getNumItems(Unit_Carryall) + house.getNumItems(Unit_ChemicalCarryall)
        + house.getNumItems(Unit_Ornithopter)
        + (ModManager::instance().usesExtendedUnits() ? house.getNumItems(Unit_EliteOrnithopter) : 0);
}
}

bool House::isGroundUnitLimitReached() const {
    const int limit = getMaxUnits();
    if(limit == 0) return false;
    if(usesSharedAlliedAILimit(*this)) {
        int totalLimit = 0;
        int totalGround = 0;
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const House* other = currentGame->getHouse(h);
            if(other != nullptr && other->isAI() && other->getTeamID() == teamID && other->isAlive()) {
                const int otherLimit = other->getMaxUnits();
                if(otherLimit > 0) {
                    totalLimit += otherLimit;
                    totalGround += houseGroundUnitCount(*other, true);
                }
            }
        }
        return totalLimit > 0 && totalGround >= totalLimit;
    }
    return houseGroundUnitCount(*this, true) >= limit;
}

bool House::isInfantryUnitLimitReached() const {
    const int limit = getMaxUnits();
    if(limit == 0) return false;
    if(usesSharedAlliedAILimit(*this)) {
        int totalLimit = 0;
        int totalGround = 0;
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const House* other = currentGame->getHouse(h);
            if(other != nullptr && other->isAI() && other->getTeamID() == teamID && other->isAlive()) {
                const int otherLimit = other->getMaxUnits();
                if(otherLimit > 0) {
                    totalLimit += otherLimit;
                    totalGround += houseGroundUnitCount(*other, false);
                }
            }
        }
        return totalLimit > 0 && totalGround >= totalLimit;
    }
    return houseGroundUnitCount(*this, false) >= limit;
}

bool House::isAirUnitLimitReached() const {
    const int limit = getMaxUnits();
    if(limit == 0) return false;
    if(usesSharedAlliedAILimit(*this)) {
        int totalLimit = 0;
        int totalAir = 0;
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const House* other = currentGame->getHouse(h);
            if(other != nullptr && other->isAI() && other->getTeamID() == teamID && other->isAlive()) {
                const int otherLimit = other->getMaxUnits();
                if(otherLimit > 0) {
                    totalLimit += otherLimit;
                    totalAir += houseAirUnitCount(*other);
                }
            }
        }
        return totalLimit > 0 && totalAir >= 11 * std::max(totalLimit, 25) / 25;
    }
    return houseAirUnitCount(*this) >= 11 * std::max(limit, 25) / 25;
}

void House::addUnstoredCredits(FixPoint amount) {
    if(amount <= 0) return;
    enforceCreditCeiling();
    startingCredits += std::min(amount, FixPoint(MAX_GAME_CREDITS) - startingCredits - getEarnedCredits());
}

void House::recordBuildingSale(int refund) {
    refund = std::max(0, refund);
    addUnstoredCredits(refund);
    if(structuresSold < std::numeric_limits<Uint32>::max()) ++structuresSold;
    saleCredits = static_cast<Uint32>(std::min<std::uint64_t>(std::numeric_limits<Uint32>::max(),
        static_cast<std::uint64_t>(saleCredits) + refund));
}


namespace {
bool ignoresStorageCapacity(const House& house) {
    // Mega Drive ROM 0x00820e: the ROM's computer player is never clamped to spice storage
    // capacity, while human players and skirmish QuantBot follow normal storage rules.
    if(!ModManager::instance().isMegaDriveContentActive() || !house.isAI()) return false;
    for(const auto& player : house.getPlayerList()) {
        if(dynamic_cast<const RazorAIPlayer*>(player.get()) != nullptr) return true;
        if(const auto* campaignAI = dynamic_cast<const CampaignAIPlayer*>(player.get());
           campaignAI != nullptr && campaignAI->usesOriginalRules()) return true;
    }
    return false;
}
} // namespace

FixPoint House::getEarnedCreditRoom() const {
    // Refined spice and city taxes share one physical store, so they are
    // measured against the capacity together. Starting cash is exempt, but it
    // still counts towards the overall credit ceiling.
    const FixPoint earned = getEarnedCredits();
    const FixPoint gameRoom = FixPoint(MAX_GAME_CREDITS) - (earned + startingCredits);
    if(ignoresStorageCapacity(*this)) {
        return std::max(FixPoint(0), gameRoom);
    }
    const FixPoint storageRoom = FixPoint(capacity) - earned;
    return std::max(FixPoint(0), std::min(storageRoom, gameRoom));
}


void House::enforceCreditCeiling() {
    // Clamp individually to avoid overflow when summing legacy balances.
    startingCredits = std::clamp(startingCredits, FixPoint(0), FixPoint(MAX_GAME_CREDITS));
    storedCredits = std::clamp(storedCredits, FixPoint(0), FixPoint(MAX_GAME_CREDITS) - startingCredits);
    cityCredits = std::clamp(cityCredits, FixPoint(0), FixPoint(MAX_GAME_CREDITS) - startingCredits - storedCredits);
}


void House::enforceCreditCapacity() {
    enforceCreditCeiling();
    // Houses load before their structures register storage. Clamp only once
    // reconstruction is complete, and immediately on subsequent capacity loss.
    if(currentGame && currentGame->gameState == GameState::Loading) return;
    if(ignoresStorageCapacity(*this)) return;
    const FixPoint limit = std::max(FixPoint(0), std::min(FixPoint(capacity),
                                  FixPoint(MAX_GAME_CREDITS) - startingCredits));
    const FixPoint excess = getEarnedCredits() - limit;
    if(excess <= 0) return;
    const FixPoint fromStored = std::min(excess, storedCredits);
    storedCredits -= fromStored;
    cityCredits -= excess - fromStored;
    AITelemetry::log().account(houseID, "storage_lost", excess.getRawValue());
    warnStorageFull(excess > fromStored);
}


FixPoint House::acceptEarnedCredits(FixPoint amount, bool cityTax) {
    if(amount <= 0) {
        return 0;
    }

    enforceCreditCapacity();
    const FixPoint accepted = std::min(amount, getEarnedCreditRoom());
    const FixPoint lost = amount - accepted;
    if(lost > 0) {
        AITelemetry::log().account(houseID, "storage_lost", lost.getRawValue());
        warnStorageFull(cityTax);
    }
    return accepted;
}


void House::warnStorageFull(bool cityTax) {
    if((this != pLocalHouse) || (currentGame == nullptr)) {
        return;
    }

    const Uint32 currentCycle = currentGame->getGameCycleCount();
    if(currentCycle < nextStorageWarningCycle) {
        return;
    }
    nextStorageWarningCycle = currentCycle + MILLI2CYCLES(5*1000);
    if(cityTax) {
        currentGame->addToNewsTicker(capacity <= 0
            ? _("No spice storage: city tax income is lost. Build a Refinery or Silo.")
            : _("Storage full: city tax income is lost. Build a Silo."));
    } else {
        currentGame->addToNewsTicker(_("@DUNE.ENG|145#As insufficient spice storage is available, spice is lost."));
    }
}


void House::setSpiceIncomeMultiplier(Uint32 multiplier) {
    if(!SpiceIncome::isValid(multiplier)) {
        THROW(std::invalid_argument, "House::setSpiceIncomeMultiplier(): invalid factor "
            + std::to_string(multiplier) + ".");
    }
    spiceIncomeMultiplier = multiplier;
}

int House::getFactionID() const {
    return factionForRuntimeHouse(houseID);
}

int House::factionForRuntimeHouse(int runtimeHouse) {
    if(!currentGame || runtimeHouse < 0 || runtimeHouse >= NUM_PLAYER_HOUSES) return runtimeHouse;
    const auto& context = currentGame->getCoopCampaignContext();
    return context ? coop::factionForHouse(*context, runtimeHouse) : runtimeHouse;
}

// The spice quota is measured on the house's physical store. In DuneCity refined spice and city
// taxes share that store (getEarnedCreditRoom) and taxes fill it first, so a quota counted on
// spice alone could never be met (Harkonnen m3, Ordos m1: 80 minutes, docs/ai-scenario-matrix.md).
static void checkQuotaWin(House& house) {
    const auto& shared = currentGame->getGameInitSettings().getCoopHarvestObjective();
    if(shared.quota > 0) {
        if(std::find(shared.houses.begin(), shared.houses.end(), house.getHouseID()) == shared.houses.end()) return;
        FixPoint stored = 0;
        for(const int houseID : shared.houses) {
            if(houseID >= 0 && houseID < NUM_PLAYER_HOUSES) {
                if(const auto* ally = currentGame->getHouse(houseID)) stored += ally->getStoredCredits();
            }
        }
        if(stored >= shared.quota) house.win();
        return;
    }
    if((currentGame->winFlags & WINLOSEFLAGS_QUOTA) == 0 || house.getQuota() == 0) return;
    // A player only ends on its own house's quota (original rule). An observer has no house:
    // any house that meets its quota wins the match for its team.
    const House* outcomeHouse = currentGame->getOutcomeHouse();
    const bool observing = currentGame->isObserving() && outcomeHouse == nullptr;
    if(&house != outcomeHouse && !observing) return;
    const FixPoint banked = currentGame->isCitySimEnabled() ? house.getEarnedCredits() : house.getStoredCredits();
    if(banked < house.getQuota()) return;
    if(observing) currentGame->setWatchedGameOver(house.getTeamID());
    else house.win();
}

FixPoint House::addCredits(FixPoint newCredits, bool wasRefined) {
    if(newCredits > 0) {
        if(wasRefined == true) {
            // Gross statistic: what the refinery processed, before the storage
            // limit decides how much of it the house gets to keep.
            harvestedSpice += newCredits;
            AchievementEvents::refined(this, static_cast<std::uint64_t>(std::max(0, harvestedSpice.floor())));
            AITelemetry::log().account(houseID, "spice_refined", newCredits.getRawValue());
        }

        const FixPoint accepted = acceptEarnedCredits(newCredits);
        storedCredits += accepted;
        checkQuotaWin(*this);
        return accepted;
    }
    return 0;
}




void House::addCityCredits(FixPoint amount) {
    enforceCreditCapacity();
    const auto previous = cityCredits;

    if(amount > 0) {
        // Tax income is earned income: it needs storage like spice does.
        cityCredits += acceptEarnedCredits(amount, true);
        checkQuotaWin(*this);
    } else {
        // Police funding can exceed the tax take; the city never goes negative.
        cityCredits += amount;
        if(cityCredits < 0) {
            cityCredits = 0;
        }
    }

    AITelemetry::log().account(houseID, "city_net_applied", (cityCredits - previous).getRawValue());
}

void House::addCityTaxReceipts(FixPoint grossAmount) {
    // Statistic only: this is what the city actually collected this mission,
    // before police funding, credit caps or any later spending.
    if(grossAmount <= 0) {
        return;
    }

    const FixPoint remaining = FixPoint(MAX_CITY_TAX_RECEIPTS) - cityTaxReceipts;
    cityTaxReceipts += std::min(grossAmount, remaining);
}




House::CreditPayment House::returnCredits(FixPoint newCredits, FixPoint fromStartingCredits) {
    CreditPayment returned;
    if(newCredits > 0) {
        AITelemetry::log().account(houseID, "refunded", newCredits.getRawValue());

        // Only money this payment actually drew from starting cash goes back
        // there, and only as far as the absolute ceiling allows. Everything
        // else is earned income and shares storage, so a refund can never be
        // used to turn earned funds into exempt starting cash.
        const FixPoint startingPart = std::clamp(fromStartingCredits, FixPoint(0), newCredits);
        if(startingPart > 0) {
            enforceCreditCeiling();
            const FixPoint ceilingRoom = std::max(FixPoint(0),
                FixPoint(MAX_GAME_CREDITS) - (startingCredits + getEarnedCredits()));
            const FixPoint restored = std::min(startingPart, ceilingRoom);
            startingCredits += restored;
            AITelemetry::log().account(houseID, "refunded_starting", restored.getRawValue());
            returned.total += restored;
            returned.fromStarting += restored;
        }

        returned.total += addCredits(newCredits - startingPart, false);
    }
    return returned;
}


FixPoint House::takeCredits(FixPoint amount) {
    return payCredits(amount).total;
}


House::CreditPayment House::payCredits(FixPoint amount) {
    // Existing construction/upkeep callers retain their displayed-credit gate.
    return payCreditsExact(getCredits() >= 1 ? amount : FixPoint(0));
}


House::CreditPayment House::payCreditsExact(FixPoint amount) {
    CreditPayment payment;

    if(amount > 0) {
        if(cityCredits >= amount) {
            cityCredits -= amount;
            AITelemetry::log().account(houseID, "spent_total", amount.getRawValue());
            payment.total = amount;
            return payment;
        }

        payment.total = cityCredits;
        amount -= cityCredits;
        cityCredits = 0;

        if(storedCredits >= amount) {
            payment.total += amount;
            storedCredits -= amount;
        } else {
            payment.total += storedCredits;
            amount -= storedCredits;
            storedCredits = 0;

            if(startingCredits >= amount) {
                startingCredits -= amount;
                payment.total += amount;
                payment.fromStarting = amount;
            } else {
                payment.total += startingCredits;
                payment.fromStarting = startingCredits;
                startingCredits = 0;
            }
        }
    }

    AITelemetry::log().account(houseID, "spent_total", payment.total.getRawValue());
    return payment;   //the amount that was actually withdrawn, and where it came from
}




void House::printStat() const {
    SDL_Log("House %s: (Number of Units: %d, Number of Structures: %d)",getHouseNameByNumber( (HOUSETYPE) getHouseID()).c_str(),numUnits,numStructures);
    SDL_Log("Barracks: %d\t\tWORs: %d", numItem[Structure_Barracks],numItem[Structure_WOR]);
    SDL_Log("Light Factories: %d\tHeavy Factories: %d",numItem[Structure_LightFactory],numItem[Structure_HeavyFactory]);
    SDL_Log("IXs: %d\t\t\tPalaces: %d",numItem[Structure_IX],numItem[Structure_Palace]);
    SDL_Log("Repair Yards: %d\t\tHigh-Tech Factories: %d",numItem[Structure_RepairYard],numItem[Structure_HighTechFactory]);
    SDL_Log("Refineries: %d\t\tStarports: %d",numItem[Structure_Refinery],numItem[Structure_StarPort]);
    SDL_Log("Walls: %d\t\tRocket Turrets: %d",numItem[Structure_Wall],numItem[Structure_RocketTurret]);
    SDL_Log("Gun Turrets: %d\t\tConstruction Yards: %d",numItem[Structure_GunTurret],numItem[Structure_ConstructionYard]);
    SDL_Log("Windtraps: %d\t\tRadars: %d",numItem[Structure_WindTrap],numItem[Structure_Radar]);
    SDL_Log("Silos: %d",numItem[Structure_Silo]);
    SDL_Log("Carryalls: %d\t\tFrigates: %d",numItem[Unit_Carryall],numItem[Unit_Frigate]);
    SDL_Log("Devastators: %d\t\tDeviators: %d",numItem[Unit_Devastator],numItem[Unit_Deviator]);
    SDL_Log("Soldiers: %d\t\tTrooper: %d",numItem[Unit_Soldier],numItem[Unit_Trooper]);
    SDL_Log("Saboteur: %d\t\tSandworms: %d",numItem[Unit_Saboteur],numItem[Unit_Sandworm]);
    SDL_Log("Quads: %d\t\tTrikes: %d",numItem[Unit_Quad],numItem[Unit_Trike]);
    SDL_Log("Raiders: %d\t\tTanks: %d",numItem[Unit_RaiderTrike],numItem[Unit_Tank]);
    SDL_Log("Siege Tanks : %d\t\tSonic Tanks: %d",numItem[Unit_SiegeTank],numItem[Unit_SonicTank]);
    SDL_Log("Harvesters: %d\t\tMCVs: %d",numItem[Unit_Harvester],numItem[Unit_MCV]);
    SDL_Log("Ornithopters: %d\t\tRocket Launchers: %d",numItem[Unit_Ornithopter],numItem[Unit_Launcher]);
}




int House::getTechLevel() const {
    return currentGame && currentGame->getGameInitSettings().getGameOptions().researchLab
        ? researchedTechLevel : currentGame ? currentGame->techLevel : researchedTechLevel;
}

int House::getTechResearchCost() const {
    if(!currentGame) return TechResearch::cost(getTechLevel() + 1, TechResearch::Pace::Normal);
    const auto& rules = currentGame->getGameInitSettings().getGameOptions();
    return TechResearch::cost(getTechLevel() + 1, rules.researchPace);
}

int House::techResearchCycles(int target) const {
    if(!currentGame) return TechResearch::cycles(target, TechResearch::Pace::Normal);
    const auto& rules = currentGame->getGameInitSettings().getGameOptions();
    return TechResearch::cycles(target, rules.researchPace);
}

FixPoint House::nextTechResearchDue() const {
    return FixPoint::FromRawValue(TechResearch::cumulativeDueRaw(
        FixPoint(techResearchTotalCost).getRawValue(),
        techResearchTotalCycles - techResearchRemaining + 1, techResearchTotalCycles));
}

bool House::isTechResearchPaused() const {
    return isTechResearchActive() && techResearchInstallment
        && storedCredits + startingCredits + cityCredits < nextTechResearchDue() - techResearchPaid;
}

bool House::canStartTechResearch(Uint32 labObjectID) const {
    if(!currentGame || !currentGame->getGameInitSettings().getGameOptions().researchLab
       || isNatives() || isTechResearchActive() || getTechLevel() >= 9) return false;
    if(!currentGame->getGameInitSettings().getGameOptions().technologyInstallments
       && storedCredits + startingCredits + cityCredits < FixPoint(getTechResearchCost())) return false;
    const auto* lab = dynamic_cast<const ResearchLab*>(currentGame->getObjectManager().getObject(labObjectID));
    return lab && lab->getOwner() == this && lab->isActive() && lab->getHealth() > 0;
}

bool House::startTechResearch(Uint32 labObjectID) {
    if(!canStartTechResearch(labObjectID)) return false;
    techResearchInstallment = currentGame->getGameInitSettings().getGameOptions().technologyInstallments;
    techResearchTotalCost = getTechResearchCost();
    techResearchTarget = researchedTechLevel + 1;
    techResearchTotalCycles = techResearchCycles(techResearchTarget);
    techResearchRemaining = techResearchTotalCycles;
    techResearchLabID = labObjectID;
    techResearchPaid = techResearchInstallment ? FixPoint(0) : takeCredits(techResearchTotalCost);
    if(AITelemetry::log().enabled())
        AITelemetry::log().write(currentGame->getGameCycleCount(), houseID, -1, "tech_research_started",
            AITelemetry::Record().set("from", researchedTechLevel).set("to", techResearchTarget)
                .set("cost", techResearchTotalCost).set("cycles", techResearchTotalCycles).set("lab", labObjectID));
    return true;
}

void House::cancelTechResearch(Uint32 labObjectID) {
    if(!isTechResearchActive() || techResearchLabID != labObjectID) return;
    if(currentGame && AITelemetry::log().enabled())
        AITelemetry::log().write(currentGame->getGameCycleCount(), houseID, -1, "tech_research_cancelled",
            AITelemetry::Record().set("target", techResearchTarget).set("remaining", techResearchRemaining)
                .set("lab", labObjectID));
    techResearchTarget = 0;
    techResearchRemaining = 0;
    techResearchLabID = NONE_ID;
    techResearchInstallment = false;
    techResearchTotalCost = 0;
    techResearchTotalCycles = 0;
    techResearchPaid = 0;
}

void House::updateTechResearch() {
    if(!currentGame->getGameInitSettings().getGameOptions().researchLab || !isTechResearchActive()) return;
    const auto* lab = dynamic_cast<const ResearchLab*>(currentGame->getObjectManager().getObject(techResearchLabID));
    if(!lab || lab->getOwner() != this || !lab->isActive() || lab->getHealth() <= 0) {
        cancelTechResearch(techResearchLabID);
        return;
    }
    if(techResearchInstallment) {
        // Only the next cycle is due. A partial payment is retained, but
        // unfunded work never advances and a pause cannot accumulate debt.
        const FixPoint due = nextTechResearchDue();
        if(techResearchPaid < due)
            techResearchPaid += payCreditsExact(due - techResearchPaid).total;
        if(techResearchPaid < due) return;
    }
    if(--techResearchRemaining > 0) return;
    researchedTechLevel = techResearchTarget;
    techResearchTarget = 0;
    techResearchRemaining = 0;
    techResearchLabID = NONE_ID;
    techResearchInstallment = false;
    techResearchTotalCost = 0;
    techResearchTotalCycles = 0;
    techResearchPaid = 0;
    updateBuildLists();
    if(AITelemetry::log().enabled())
        AITelemetry::log().write(currentGame->getGameCycleCount(), houseID, -1, "tech_research_completed",
            AITelemetry::Record().set("tech_level", researchedTechLevel));
    if(this == pLocalHouse) currentGame->addToNewsTicker(_("Technology level ") + std::to_string(researchedTechLevel));
}

void House::updateAutoUpgrades() {
    if(!autoUpgradeEnabled || currentGame->getGameCycleCount() % MILLI2CYCLES(1000) != 0) return;
    // An upgrade is paid while it runs, so the running ones have a claim on the balance.
    FixPoint available = getCredits();
    std::vector<BuilderBase*> waiting;
    for(StructureBase* structure : structureList) {
        if(structure->getOwner() != this || !structure->isABuilder()) continue;
        auto* builder = static_cast<BuilderBase*>(structure);
        if(builder->isUpgrading()) available -= FixPoint(builder->getUpgradeCost()) - builder->getUpgradeProgress();
        else if(builder->isAllowedToUpgrade()) waiting.push_back(builder);
    }
    std::sort(waiting.begin(), waiting.end(), [](const BuilderBase* a, const BuilderBase* b) {
        return std::make_pair(a->getUpgradeCost(), a->getObjectID()) < std::make_pair(b->getUpgradeCost(), b->getObjectID());
    });
    for(BuilderBase* builder : waiting) {
        const FixPoint cost = builder->getUpgradeCost();
        if(cost > available) break;
        if(builder->doUpgrade()) available -= cost;
    }
}

void House::updateBuildLists() {
    // Full Version: an ally's building meets a requirement too (BuilderBase::meetsRequirement).
    const bool allies = ModManager::instance().isMegaDriveContentActive() && currentGame->megaDriveRules().allyMeetsRequirements;
    for(StructureBase* pStructure : structureList) {
        if(pStructure->isABuilder() && (pStructure->getOwner() == this
                                        || (allies && pStructure->getOwner()->getTeamID() == getTeamID()))) {
            static_cast<BuilderBase*>(pStructure)->updateBuildList();
        }
    }
}

bool House::meetsStarportPopulation() const {
    if(!currentGame->getGameInitSettings().getGameOptions().starportPopulation
       || (isCampaignGameType(currentGame->gameType)
           && !currentGame->getGameInitSettings().isDuneCityCampaign())
       || !currentGame->isCitySimEnabled()) return true;
    // Mission AI permissions follow each controller's hashed policy; a human-only
    // Single mission and every custom game retain their population requirement.
    for(const auto& player:players)
        if(const auto* bot=dynamic_cast<const QuantBot*>(player.get());bot && bot->campaignPolicyApplies())
            return true;
    const auto* sim = currentGame->getCitySimulation();
    if(sim == nullptr || !sim->isInitialized() || houseID < 0 || houseID >= DuneCity::kMaxCityHouses) return true;
    return sim->getHouseState(houseID).getTotalPop() * DuneCity::CitySimulation::kPopDisplayMultiplier
        >= DuneCity::kStarportPopulation;
}

void House::update() {
    enforceCreditCapacity();
    updateTechResearch();
    updateRadarResearch();
    updateAutoUpgrades();
    // The Starport appears in (or leaves) the yard's list when the city crosses the threshold.
    if(const bool met = meetsStarportPopulation(); met != starportPopulationMet) {
        starportPopulationMet = met;
        updateBuildLists();
    }
    if(ModManager::instance().isTornieFamilyContentActive() && !isNatives()
       && isAI() && radarResearch.active < 0 && getCredits() >= 2000) {
        for(int kind = 0; kind < radar::Count; ++kind)
            if(startRadarResearch(kind)) break;
    }
    numVisibleEnemyUnits = 0;
    numVisibleFriendlyUnits = 0;

    if (oldCredits != getCredits()) {
        if((this == pLocalHouse) && (getCredits() > 0) && settings.audio.playCreditsSFX) {
            soundPlayer->playSound(getCredits() < oldCredits ? Sound_CreditsDown : Sound_CreditsTick);
        }
        oldCredits = getCredits();
    }


    powerUsageTimer--;
    if(powerUsageTimer <= 0) {
        powerUsageTimer = MILLI2CYCLES(15*1000);
        const auto powerPaid = isPowerRequired() ? takeCredits(FixPoint(getPowerRequirement()) / 32) : FixPoint(0);
        AITelemetry::log().account(houseID, "power_spent", powerPaid.getRawValue());
    }

    choam.update();

    for(auto& pPlayer : players) {
        pPlayer->update();
    }
}




void House::incrementUnits(int itemID, bool addMilitaryValue) {
    numUnits++;
    numItem[itemID]++;

    if(addMilitaryValue && itemID != Unit_Saboteur
       && itemID != Unit_Frigate
       && !isCarryallUnit(itemID)
       && itemID != Unit_MCV
       && itemID != Unit_Harvester
       && itemID != Unit_RebelHarvester
       && !(ModManager::instance().isTornieFamilyContentActive()
            && (itemID == Unit_FastHarvester || itemID == Unit_CapacityHarvester))
       && itemID != Unit_Sandworm
       && !isAmbientUnit(itemID)) {

            militaryValue += currentGame->objectData.data[itemID][houseID].price;
    }

}


int House::getMaxUnits() const {
    if(currentGame && currentGame->getGameInitSettings().isRazorMissionsCampaign()) {
        const int override = currentGame->getGameInitSettings().getGameOptions().maximumNumberOfUnitsOverride;
        return override >= 0 ? override : maxUnits;
    }
    // Derive from the saved controllers; keep the authored cap intact for
    // Easy/Medium and for houses whose high-difficulty partner is removed.
    for (const auto& player : getPlayerList())
        if (const auto* bot = dynamic_cast<const QuantBot*>(player.get()))
            if (bot->ignoresUnitCountLimit()) return 0;
    return maxUnits;
}

int House::getMaxHarvesters() const {
    // Saved houses may contain the former map-size default. The saved game
    // options distinguish that default from a limit deliberately selected by
    // the player. AI economy targets are decisions, not engine restrictions.
    return currentGame ? currentGame->getGameInitSettings().getGameOptions().harvesterCeiling() : maxHarvesters;
}

bool House::isUnitLimitReached(int itemID) const {
    if(!isUnit(itemID)) {
        return false;
    }

    if(itemID == Unit_Harvester || itemID == Unit_RebelHarvester
       || (ModManager::instance().isTornieFamilyContentActive()
           && (itemID == Unit_FastHarvester || itemID == Unit_CapacityHarvester))) {
        return isHarvesterLimitReached();
    }
    if(isInfantryUnit(itemID)) {
        return isInfantryUnitLimitReached();
    }
    if(isFlyingUnit(itemID)) {
        return isAirUnitLimitReached();
    }
    return isGroundUnitLimitReached();
}



void House::releaseCaptureClaim(Uint32 structureID) {
    const auto claim = captureClaims.find(structureID);
    if(claim != captureClaims.end() && --claim->second == 0) captureClaims.erase(claim);
}

bool House::spareForCapture(const ObjectBase* target) const {
    if(target == nullptr || !target->isAStructure()) return false;
    const Uint32 id = target->getObjectID();
    for(int h = 0; h < NUM_HOUSES; ++h) {
        const House* ally = currentGame->getHouse(h);
        if(ally != nullptr && ally->teamID == teamID && ally->captureClaims.count(id) != 0) return true;
    }
    return false;
}

void House::decrementUnits(int itemID, bool lost) {
    numUnits--;
    if(lost) numItemLosses[itemID]++;

    if(itemID == Unit_Harvester || (ModManager::instance().isTornieFamilyContentActive()
        && (itemID == Unit_FastHarvester || itemID == Unit_CapacityHarvester))) {
        decrementHarvesters(itemID);
    } else {
        numItem[itemID]--;
    }

    for(auto& pPlayer : players) {
        pPlayer->onDecrementUnits(itemID);
    }

    if(itemID != Unit_Saboteur
       && itemID != Unit_Frigate
       && !isCarryallUnit(itemID)
       && itemID != Unit_MCV
       && itemID != Unit_Harvester
       && itemID != Unit_RebelHarvester
       && !(ModManager::instance().isTornieFamilyContentActive()
            && (itemID == Unit_FastHarvester || itemID == Unit_CapacityHarvester))
       && itemID != Unit_Sandworm
       && !isAmbientUnit(itemID)) {

            lossValue += currentGame->objectData.data[itemID][houseID].price;
    }

    // The hack's Fremen without a base come and go with the Atreides Palace: nobody defeated them.
    if (!isAlive())
        lose(houseID == HOUSE_FREMEN && numBuiltStructures == 0 && currentGame->usesRazorUnitRules());


}


void House::cancelCreatedUnit(int itemID) {
    if(itemID < 0 || itemID >= Num_ItemID || numUnits <= 0 || numItem[itemID] <= 0) {
        SDL_Log("House::cancelCreatedUnit(): ignored inconsistent unit %d for house %d", itemID, houseID);
        return;
    }

    --numUnits;
    --numItem[itemID];

    if(itemID != Unit_Saboteur
       && itemID != Unit_Frigate
       && !isCarryallUnit(itemID)
       && itemID != Unit_MCV
       && itemID != Unit_Harvester
       && itemID != Unit_RebelHarvester
       && !(ModManager::instance().isTornieFamilyContentActive()
            && (itemID == Unit_FastHarvester || itemID == Unit_CapacityHarvester))
       && itemID != Unit_Sandworm
       && !isAmbientUnit(itemID)) {

        militaryValue = std::max(0, militaryValue - currentGame->objectData.data[itemID][houseID].price);
    }
}




void House::incrementStructures(int itemID) {
    numStructures++;
    numItem[itemID]++;

    // change power requirements
    int currentItemPower = currentGame->objectData.data[itemID][houseID].power;
    if(currentItemPower >= 0) {
        powerRequirement += currentItemPower;
    }

    // change spice capacity
    capacity += currentGame->objectData.data[itemID][houseID].capacity;
    enforceCreditCapacity();

    if(currentGame->gameState != GameState::Loading) {
        // do not check selection lists if we are loading
        updateBuildLists();
    }
}




void House::decrementStructures(int itemID, const Coord& location, bool recordLoss, bool captured) {
    numStructures--;
    numItem[itemID]--;
    if (recordLoss) numItemLosses[itemID]++;

    // change power requirements
    int currentItemPower = currentGame->objectData.data[itemID][houseID].power;
    if(currentItemPower >= 0) {
        powerRequirement -= currentItemPower;
    }

    // change spice capacity
    capacity -= currentGame->objectData.data[itemID][houseID].capacity;
    enforceCreditCapacity();

    if(currentGame->gameState != GameState::Loading) {
        // do not check selection lists if we are loading
        updateBuildLists();
    }

    if (!isAlive())
        lose();

    if (recordLoss) for(auto& pPlayer : players) {
        if(captured) pPlayer->onCapturedStructureLost(itemID, location);
        else pPlayer->onDecrementStructures(itemID, location);
    }
}




void House::transformStructure(int oldItemID, int newItemID) {
    if(oldItemID == newItemID || !isStructure(oldItemID) || !isStructure(newItemID)
       || numItem[oldItemID] <= 0) {
        return;
    }

    const auto& oldData = currentGame->objectData.data[oldItemID][houseID];
    const auto& newData = currentGame->objectData.data[newItemID][houseID];

    numItem[oldItemID]--;
    numItem[newItemID]++;

    if(oldData.power >= 0) {
        powerRequirement -= oldData.power;
    }
    if(newData.power >= 0) {
        powerRequirement += newData.power;
    }
    capacity += newData.capacity - oldData.capacity;
    enforceCreditCapacity();

    if(currentGame->gameState != GameState::Loading) {
        updateBuildLists();
    }
}



void House::noteDamageLocation(ObjectBase* pObject, int damage, Uint32 damagerID) {
    // A soldier hit inside a garrisoned zone is hidden and takes no orders: its players hear of
    // the hit on the zone itself (Zone Garrisons).
    if(pObject != nullptr && pObject->isAUnit() && !pObject->isActive()) return;
    for(auto& pPlayer : players) {
        pPlayer->onDamage(pObject, damage, damagerID);
    }
}


/**
    This method informs this house that a new unit or structure was built
    \param pObject   the object that was built
*/
void House::informWasBuilt(ObjectBase* pObject, bool produced) {
    AchievementEvents::built(this, pObject, produced);
    int itemID = pObject->getItemID();
    if(pObject->isAStructure()) {
        structureBuiltValue += currentGame->objectData.data[itemID][houseID].price;
        numBuiltStructures++;
    } else {
        unitBuiltValue += currentGame->objectData.data[itemID][houseID].price;
        numBuiltUnits++;
    }

    numItemBuilt[itemID]++;

    for(auto& pPlayer : players) {
        pPlayer->onObjectWasBuilt(pObject);
    }
}



/**
    This method informs this house that one of its units has killed an enemy unit or structure
    \param itemID   the ID of the enemy unit or structure
*/
void House::informHasKilled(Uint32 itemID) {
    destroyedValue += std::max(currentGame->objectData.data[itemID][houseID].price/100, 1);
    if(isStructure(itemID)) {
        numDestroyedStructures++;
    } else {
        numDestroyedUnits++;

        if(itemID != Unit_Saboteur
           && itemID != Unit_Frigate
           && !isCarryallUnit(itemID)
           && itemID != Unit_MCV
           && itemID != Unit_Harvester
           && itemID != Unit_Sandworm
           && !isAmbientUnit(itemID)) {

                killValue += currentGame->objectData.data[itemID][houseID].price;

        }

    }

    numItemKills[itemID]++;


    for(auto& pPlayer : players) {
        pPlayer->onIncrementUnitKills(itemID);
    }
}

/**
 This method informs this house that one of its units has damaged an enemy unit or structure
 \param itemID   the ID of the enemy unit or structure
 */

void House::informHasDamaged(Uint32 itemID, Uint32 damage) {
    numItemDamageInflicted[itemID] += damage;
}


void House::logUnitEconomy(const char* phase) const {
    for(int item = 0; item < Num_ItemID; ++item) {
        const auto& reward = combatRewards[item];
        if(numItemBuilt[item] == 0 && numItemLosses[item] == 0 && reward.total() == 0) continue;
        std::string name;
        try { name = getItemNameByID(item); } catch(const std::exception&) { name = "item_" + std::to_string(item); }
        std::replace(name.begin(), name.end(), ' ', '_');
        SDL_Log("UNIT_ECONOMY: phase=%s house=%d item=%d name=%s kind=%s price=%d built=%d lost=%d damage_value=%lld "
                "kill_bonus=%lld kills=%llu hits=%llu cycle=%u", phase, houseID, item, name.c_str(),
                isUnit(item) ? "unit" : "structure",
                currentGame->objectData.data[item][houseID].price, numItemBuilt[item], numItemLosses[item],
                static_cast<long long>(reward.damageMilli / 1000), static_cast<long long>(reward.killBonusMilli / 1000),
                static_cast<unsigned long long>(reward.kills), static_cast<unsigned long long>(reward.hits),
                currentGame->getGameCycleCount());
    }
}

void House::addCombatReward(Uint32 itemID, const CombatReward::Totals& reward) {
    if (itemID >= Num_ItemID) return;
    auto& total = combatRewards[itemID];
    total.damageMilli += reward.damageMilli; total.killBonusMilli += reward.killBonusMilli;
    total.conversionMilli += reward.conversionMilli; total.hpRemovedMilli += reward.hpRemovedMilli; total.hits += reward.hits; total.kills += reward.kills;
}
int House::killBonusPermilleForOwnType(int itemID, int price) const {
    if (itemID < 0 || itemID >= Num_ItemID || price <= 0)
        return CombatReward::kBaselineBonusPermille;
    // Damage value only. Kill bonuses and the conversion estimate are left out, so a
    // bonus is never an input to the next bonus for the same type. The denominator is
    // the same lost value combatRewardStats() reports, and a victim's own loss is not
    // booked until the engine removes it - after the killing blow - so this stays a
    // pre-kill sample of the type rather than of the type minus the unit just destroyed.
    const int64_t lostCredits = int64_t(std::max(0, numItemLosses[itemID])) * price;
    const int64_t lostMilli = lostCredits > std::numeric_limits<int64_t>::max() / 1000
        ? std::numeric_limits<int64_t>::max() : lostCredits * 1000;
    return CombatReward::typeBonusPermille(combatRewards[itemID].damageMilli, lostMilli, price);
}

int House::killBonusPermilleForVictim(int itemID, Sint32 originalHouseID, int price) {
    if (currentGame == nullptr || originalHouseID < 0 || originalHouseID >= NUM_HOUSES)
        return CombatReward::kBaselineBonusPermille;
    const House* natural = currentGame->getHouse(originalHouseID);
    return natural != nullptr ? natural->killBonusPermilleForOwnType(itemID, price)
                              : CombatReward::kBaselineBonusPermille;
}

AITelemetry::Record House::combatRewardStats(const ObjectData& objectData) const {
    AITelemetry::Record stats;
    for (int i=0; i<Num_ItemID; ++i) {
        const auto& reward = combatRewards[i];
        if (reward.hits == 0 && reward.total() == 0 && numItemLosses[i] == 0) continue;
        stats.set(std::to_string(i), AITelemetry::Record().set("item_name", getItemNameByID(i))
            .set("damage_value_milli", reward.damageMilli).set("kill_bonus_milli", reward.killBonusMilli)
            .set("conversion_value_milli", reward.conversionMilli).set("reward_milli", reward.total())
            .set("hp_removed_milli", reward.hpRemovedMilli).set("hits", reward.hits).set("unit_killing_blows", reward.kills)
            .set("raw_damage", numItemDamageInflicted[i]).set("loss_count", numItemLosses[i])
            .set("lost_value", int64_t(numItemLosses[i])*objectData.data[i][houseID].price));
    }
    return stats;
}

void House::resetLearningLedgerForMeasuredScoring() {
    // Both sides of the learning ratio have to start together. Clearing only the old flat
    // conversion estimate would leave measured rewards from this session divided by a whole
    // match of accumulated losses, and would keep every captured unit's damage booked under
    // the type that fired it. Coverage therefore starts at load; the old match is not rescored.
    for (int i=0; i<Num_ItemID; ++i) {
        combatRewards[i] = CombatReward::Totals();
        numItemDamageInflicted[i] = 0;
        // Structure losses are build-prerequisite evidence ("we owned one and lost it"),
        // not learning input, so they survive. Unit losses are only the learning denominator.
        if (!isStructure(i)) numItemLosses[i] = 0;
    }
    // General historical statistics - kills, destroyed value, built value, loss value - are
    // untouched: they describe the match, not the unit-mix learning ratio.
}

AITelemetry::Record House::deviationRewardStats() const {
    const auto& counters = deviationCounters;
    return AITelemetry::Record().set("ledger_version", DeviationReward::kLedgerVersion)
        .set("outgoing_damage_milli", counters.outgoingDamageMilli)
        .set("outgoing_kill_bonus_milli", counters.outgoingKillBonusMilli)
        .set("outgoing_hp_milli", counters.outgoingHpMilli)
        .set("outgoing_hits", static_cast<int64_t>(counters.outgoingHits))
        .set("outgoing_kills", static_cast<int64_t>(counters.outgoingKills))
        .set("absorbed_damage_milli", counters.absorbedDamageMilli)
        .set("absorbed_hp_milli", counters.absorbedHpMilli)
        .set("absorbed_hits", static_cast<int64_t>(counters.absorbedHits))
        .set("terminal_damage_milli", counters.terminalDamageMilli)
        .set("terminal_kill_bonus_milli", counters.terminalKillBonusMilli)
        .set("terminal_hp_milli", counters.terminalHpMilli)
        .set("detonations", static_cast<int64_t>(counters.detonations))
        .set("captures", static_cast<int64_t>(counters.captures))
        .set("refreshes", static_cast<int64_t>(counters.refreshes))
        .set("releases", static_cast<int64_t>(counters.releases))
        .set("excluded", static_cast<int64_t>(counters.excluded))
        .set("legacy_ledger_reset", static_cast<int64_t>(counters.legacyLedgerReset))
        .set("measured_total_milli", counters.totalMilli());
}

void House::win() {
    const House* outcomeHouse = currentGame->getOutcomeHouse();
    if(outcomeHouse == nullptr) {
        currentGame->setWatchedGameOver(getTeamID());
    } else if(getTeamID() == outcomeHouse->getTeamID()) {
        currentGame->setGameWon();
    } else {
        currentGame->setGameLost();
    }
}




void House::lose(bool bSilent) {
    if(!bSilent) {
        try {
            currentGame->addToNewsTicker(fmt::sprintf(_("House '%s' has been defeated."), getLocalizedHouseName( (HOUSETYPE) getHouseID())));
        } catch (std::exception& e) {
            SDL_Log("House::lose(): %s", e.what());
        }
    }

    const House* outcomeHouse = currentGame->getOutcomeHouse();
    if(outcomeHouse && (getTeamID() == outcomeHouse->getTeamID()) && ((currentGame->winFlags & WINLOSEFLAGS_HUMAN_HAS_BUILDINGS) != 0)) {

        bool finished = true;

        for(int i=0; i < NUM_HOUSES; i++) {
            House* pHouse = currentGame->getHouse(i);
            if(pHouse != nullptr && pHouse->isAlive() && pHouse->getTeamID() == outcomeHouse->getTeamID()) {
                finished = false;
                break;
            }
        }

        if(finished) {
            // The objective house's team is destroyed and this is a game finish condition.
            if((currentGame->loseFlags & WINLOSEFLAGS_HUMAN_HAS_BUILDINGS) != 0) {
                // house has won
                currentGame->setGameWon();
            } else {
                // house has lost
                currentGame->setGameLost();
            }
        }

    } else if(outcomeHouse && (currentGame->winFlags & WINLOSEFLAGS_AI_NO_BUILDINGS) != 0) {
        // If only the objective house's team remains, its native victory rule applies.
        bool finished = true;

        for(int i=0; i < NUM_HOUSES; i++) {
            House* pHouse = currentGame->getHouse(i);
            if(pHouse != nullptr && pHouse->isAlive() && pHouse->getTeamID() != 0 && !pHouse->isNatives() && pHouse->getTeamID() != outcomeHouse->getTeamID()) {
                finished = false;
                break;
            }
        }

        if(finished) {
            // all AI players are destroyed and this is a game finish condition
            if((currentGame->loseFlags & WINLOSEFLAGS_AI_NO_BUILDINGS) != 0) {
                // house has won
                currentGame->setGameWon();
            } else {
                // house has lost
                currentGame->setGameLost();
            }
        }
    }
    // An observer, or a player whose team is already out, has no side for the checks above:
    // its game ends once the match is decided for everybody.
    currentGame->checkWatchedGameDecided();
}




void House::freeHarvester(int xPos, int yPos, const QuantBotMissionAuthority::Origin& origin) {
    const QuantBotMissionAuthority::IssuerScope nativeDefaults(*currentGame, QuantBotMissionAuthority::NoScope);
    // An AI difficulty target also applies to the worker delivered with a new
    // refinery. Initial authored workers and human/allied houses remain intact.
    if (currentGame && currentGame->gameState != GameState::Start)
        for (const auto& player:getPlayerList()) if (const auto* bot=dynamic_cast<const QuantBot*>(player.get())) {
            if (!bot->campaignCanAddHarvester()) return;
        }

    // Don't spawn free harvester if at harvester limit
    if(isHarvesterLimitReached()) {
        return;
    }

    if(currentGameMap->tileExists(xPos, yPos)
        && currentGameMap->getTile(xPos, yPos)->hasAGroundObject()
        && getHarvesterDropoff(currentGameMap->getTile(xPos, yPos)->getGroundObject()) != nullptr)
    {
        StructureBase* refinery = getHarvesterDropoff(currentGameMap->getTile(xPos, yPos)->getGroundObject());
        const bool family = ModManager::instance().isTornieFamilyContentActive();
        if(family && refinery->getItemID() == Structure_Doublefinery && isGroundUnitLimitReached()) return;
        Coord closestPos = currentGameMap->findClosestEdgePoint(
            refinery->getLocation() + Coord(refinery->getStructureSizeX() - 1, 0), Coord(1,1));

        const int productionHouse = family ? refinery->getProductionHouseID() : HOUSE_INVALID;
        Carryall* carryall = static_cast<Carryall*>(createUnit(Unit_Carryall, false, productionHouse));
        Harvester* harvester = static_cast<Harvester*>(createUnit(Unit_Harvester, false, productionHouse));
        harvester->setAmountOfSpice(5);
        carryall->setOwned(false);
        carryall->giveCargo(harvester);
        carryall->deploy(closestPos);
        carryall->setDropOfferer(true);

        if (closestPos.x == 0)
            carryall->setAngle(RIGHT);
        else if (closestPos.x == currentGameMap->getSizeX()-1)
            carryall->setAngle(LEFT);
        else if (closestPos.y == 0)
            carryall->setAngle(DOWN);
        else if (closestPos.y == currentGameMap->getSizeY()-1)
            carryall->setAngle(UP);

        harvester->setTarget(refinery);
        harvester->setActive(false);
        carryall->setTarget(refinery);
        auto& authority = currentGame->getQuantBotMissionAuthority();
        authority.created(*currentGame, *harvester, origin);
        authority.created(*currentGame, *carryall, origin);
    }
}

bool House::plannedRefinerySandFrontage(int x, int y, std::initializer_list<Coord> except) const {
    int yardsLeft = getNumItems(Structure_ConstructionYard);
    for (const auto* structure : structureList) {
        if (!yardsLeft) break;
        if (structure->getOwner() != this || structure->getItemID() != Structure_ConstructionYard) continue;
        --yardsLeft;
        for (const auto& entry : static_cast<const ConstructionYard*>(structure)->getProductionQueue()) {
            if (!entry.reservationID || entry.reservationFailed || !RefineryPlacement::refinery(entry.itemID)) continue;
            if (std::any_of(except.begin(), except.end(),
                    [&](const Coord& at) { return entry.plotX == at.x && entry.plotY == at.y; })) continue;
            const Coord size = getStructureSize(entry.itemID);
            const unsigned sides = RefineryPlacement::sandSides(*currentGameMap,
                entry.plotX, entry.plotY, size.x, size.y);
            if (RefineryPlacement::overlapsSandSide(sides, entry.plotX, entry.plotY,
                    size.x, size.y, x, y, 1, 1)) return true;
        }
    }
    return false;
}

bool House::refineryKeepsCityFrontage(int itemID, int x, int y, bool ignoreUnits, Coord replacing) const {
    if (!isAI() || !currentGame->isCitySimEnabled() || !RefineryPlacement::refinery(itemID)) return true;
    const Coord size = getStructureSize(itemID);
    const auto available = [&](int tx, int ty) {
        return !plannedRefinerySandFrontage(tx, ty, {Coord(x, y), replacing});
    };
    if (!ignoreUnits) {
        return RefineryPlacement::cityFrontage(*currentGameMap, x, y, size.x, size.y,
            RefineryPlacement::sandSides(*currentGameMap, x, y, size.x, size.y), available);
    }
    const RefineryPlacement::StandingOccupancy standing;
    return RefineryPlacement::cityFrontage(*currentGameMap, x, y, size.x, size.y,
        RefineryPlacement::sandSides(*currentGameMap, x, y, size.x, size.y, &standing), available, &standing);
}

StructureBase* House::placeStructure(Uint32 builderID, int itemID, int xPos, int yPos, bool byScenario, bool bForcePlacing, int productionHouseID) {
    if(!currentGameMap->tileExists(xPos,yPos)) {
        return nullptr;
    }

    if (!byScenario && (itemID == Structure_Slab1 || itemID == Structure_Slab4)
        && !currentGame->getGameInitSettings().getGameOptions().concreteRequired) return nullptr;

    // An Airport is 4x4, except the compact (3x3) one the scenario loader asks for on a map
    // with no room for the fourth row and column (Airport::CompactPlacement).
    const Coord requestedStructureSize = itemID == Structure_Airport ? Airport::nextPlacementSize()
                                                                     : getStructureSize(itemID);
    if(requestedStructureSize.x <= 0 || requestedStructureSize.y <= 0
       || xPos + requestedStructureSize.x > currentGameMap->getSizeX()
       || yPos + requestedStructureSize.y > currentGameMap->getSizeY()) {
        return nullptr;
    }

    // Recheck resource terrain when executing city placement, not only when
    // previewing or planning it. The site can change before a queued command
    // arrives. Keep authored scenario placement/load semantics unchanged.
    if(!byScenario && DuneCity::isCityOnlyStructure(itemID)) {
        for(int dy = 0; dy < requestedStructureSize.y; ++dy) {
            for(int dx = 0; dx < requestedStructureSize.x; ++dx) {
                const auto* tile = currentGameMap->getTile(xPos + dx, yPos + dy);
                if(tile->isSpice() || tile->isSpiceBloom() || tile->isSpecialBloom()) {
                    return nullptr;
                }
            }
        }
    }

    // A captured building (bForcePlacing) stays where it stood, also where a mission put it on ground nobody may build on.
    if(!byScenario && !bForcePlacing && ModManager::instance().isMegaDriveContentActive() && itemID != Structure_Slab4) {
        for(int dy = 0; dy < requestedStructureSize.y; ++dy)
            for(int dx = 0; dx < requestedStructureSize.x; ++dx)
                if(!currentGameMap->isBuildableRock(xPos + dx, yPos + dy)) return nullptr;
    }

    if (!byScenario && !refineryKeepsCityFrontage(itemID, xPos, yPos)) return nullptr;

    BuilderBase* pBuilder = (builderID == NONE_ID) ? nullptr : dynamic_cast<BuilderBase*>(currentGame->getObjectManager().getObject(builderID));

    if(pBuilder != nullptr && currentGame->limitedToOne(itemID) && getNumItems(itemID) > 0) {
        if(this == pLocalHouse && pBuilder->isSelected() && !currentGame->isPlanningPlacement()) {
            currentGame->setCursorMode(Game::CursorMode_Normal);
        }
        return nullptr;
    }

    switch (itemID) {
        case (Structure_Slab1): {
            // Slabs are no normal buildings
            currentGameMap->getTile(xPos, yPos)->setType(Terrain_Slab);
            currentGameMap->getTile(xPos, yPos)->setRoad(false);
            currentGameMap->getTile(xPos, yPos)->setOwner(getHouseID());
            currentGameMap->viewMap(getHouseID(), xPos, yPos, currentGame->objectData.data[Structure_Slab1][houseID].viewrange);
    //      currentGameMap->getTile(xPos, yPos)->clearTerrain();

            if(pBuilder != nullptr) {
                pBuilder->unSetWaitingToPlace();

                if(this == pLocalHouse) {
                    if(pBuilder->isSelected() && !currentGame->isPlanningPlacement()) {
                        currentGame->setCursorMode(Game::CursorMode_Normal);
                    }

                    pLocalPlayer->onPlaceStructure(nullptr);
                }
            }

            return nullptr;

        } break;

        case (Structure_Road): {
            if (!byScenario && isAI()
                && (RefineryPlacement::sandFrontageAt(*currentGameMap, xPos, yPos) || plannedRefinerySandFrontage(xPos, yPos)))
                return nullptr;
            // Road is a tile-state structure (like Slab1) — not selectable,
            // no StructureBase object, just a flag on the underlying rock.
            // Power flows globally in DuneCity, so roads don't conduct
            // electricity; they only matter as the city's transport substrate
            // and as a visual road overlay.
            Tile* pTile = currentGameMap->getTile(xPos, yPos);
            pTile->setRoad(true);
            pTile->setDestroyedStructureTile(DestroyedStructure_None);
            pTile->setOwner(getHouseID());
            currentGameMap->viewMap(getHouseID(), xPos, yPos, currentGame->objectData.data[Structure_Road][houseID].viewrange);

            if(pBuilder != nullptr) {
                pBuilder->unSetWaitingToPlace();

                if(this == pLocalHouse) {
                    if(pBuilder->isSelected() && !currentGame->isPlanningPlacement()) {
                        currentGame->setCursorMode(Game::CursorMode_Normal);
                    }

                    pLocalPlayer->onPlaceStructure(nullptr);
                }
            }

            return nullptr;

        } break;

        case (Structure_Slab4): {
            // Slabs are no normal buildings
            currentGameMap->for_each(xPos, yPos, xPos + 2, yPos + 2,
                [=](Tile& t) {
                    if (t.hasAStructure() || !t.isRock() || t.isMountain()
                        || (!byScenario && !currentGameMap->isBuildableRock(t.getLocation().x, t.getLocation().y)))
                        return;

                    t.setType(Terrain_Slab);
                    t.setRoad(false);
                    t.setOwner(houseID);
                    currentGameMap->viewMap(getHouseID(), t.getLocation().x, t.getLocation().y, currentGame->objectData.data[Structure_Slab4][houseID].viewrange);
                    //pTile->clearTerrain();
                });

            if(pBuilder != nullptr) {
                pBuilder->unSetWaitingToPlace();

                if(this == pLocalHouse) {
                    if(pBuilder->isSelected() && !currentGame->isPlanningPlacement()) {
                        currentGame->setCursorMode(Game::CursorMode_Normal);
                    }

                    pLocalPlayer->onPlaceStructure(nullptr);
                }
            }

            return nullptr;

        } break;

        default: {
            ObjectBase* newObject = ObjectBase::createObject(itemID,this,byScenario);
            StructureBase* newStructure = dynamic_cast<StructureBase*>(newObject);
            if(newStructure == nullptr) {
                delete newObject;
                THROW(std::runtime_error, "Cannot create structure with itemID %d!", itemID);
            }
            if(ModManager::instance().isTornieFamilyContentActive()) {
                const int technology = pBuilder ? pBuilder->getProductionHouseID() : productionHouseID;
                // Windtraps credited their constructor output before production technology
                // was known. Remove that contribution before changing the health denominator.
                newStructure->setHealth(0);
                newStructure->setProductionHouseID(isPlayerHouseID(technology) ? technology : getFactionID());
                newStructure->setHealth(newStructure->getMaxHealth());
            }

            const int actualSizeX = newStructure->getStructureSizeX();
            const int actualSizeY = newStructure->getStructureSizeY();
            if(actualSizeX <= 0 || actualSizeY <= 0
               || !currentGameMap->tileExists(xPos + actualSizeX - 1, yPos + actualSizeY - 1)) {
                newStructure->cancelPlacement();
                delete newObject;
                return nullptr;
            }

            if(bForcePlacing == false) {
                // check if there is already something on this tile
                for(int i=0;i<newStructure->getStructureSizeX();i++) {
                    for(int j=0;j<newStructure->getStructureSizeY();j++) {
                        const Tile* pTile = currentGameMap->tileExists(xPos+i, yPos+j) ? currentGameMap->getTile(xPos+i, yPos+j) : nullptr;
                        if(pTile == nullptr || pTile->hasAGroundObject() || pTile->hasCityZone()) {
                            if(pTile != nullptr && isZoneStructure(itemID)) {
                                SDL_Log("placeStructure: refused zone item %d for house %d at (%d,%d): tile (%d,%d) %s",
                                        itemID, houseID, xPos, yPos, xPos+i, yPos+j,
                                        pTile->hasCityZone() ? "already belongs to a zone" : "is occupied");
                            }
                            newStructure->cancelPlacement();
                            delete newObject;
                            return nullptr;
                        }
                    }
                }
            }

            for(int i=0;i<newStructure->getStructureSizeX();i++) {
                for(int j=0;j<newStructure->getStructureSizeY();j++) {
                    if(currentGameMap->tileExists(xPos+i, yPos+j)) {
                        currentGameMap->getTile(xPos+i, yPos+j)->clearTerrain();
                    }
                }
            }

            newStructure->setLocation(xPos, yPos);

            // DuneCity: when city-sim mode is active, auto-pave a 1-tile
            // road ring around any freshly-placed building (zones AND
            // regular Dune structures) so
            // every plot is road-accessible by default — the SimCity
            // "zone with road frontage" pattern, generalised. Only empty
            // rock tiles get the flag; sand, mountain, and tiles with
            // existing ground objects are skipped. The structure's own
            // footprint tiles get any prior road flag cleared so the
            // auto-tiled road overlay doesn't render under the building
            // art. Players can still place buildings on top of these
            // auto-roads later (road is a tile flag, not a StructureBase).
            // A Micropolis park is laid on bare ground with no road frontage.
            if (currentGame && currentGame->isCitySimEnabled() && itemID != Structure_Wall && itemID != Structure_Park) {
                const int sx = newStructure->getStructureSizeX();
                const int sy = newStructure->getStructureSizeY();
                // A refinery's harvester side touches sand, not a road. Keep
                // city frontage on the other sides, without paving this edge.
                const unsigned sandSides = RefineryPlacement::refinery(itemID)
                    ? RefineryPlacement::sandSides(*currentGameMap, xPos, yPos, sx, sy) : 0;
                struct SandEdge { Coord at, size; unsigned sides; };
                std::vector<SandEdge> plannedSandEdges;
                int yardsLeft = getNumItems(Structure_ConstructionYard);
                for (const auto* structure : structureList) {
                    if (!yardsLeft) break;
                    if (structure->getOwner() != this || structure->getItemID() != Structure_ConstructionYard) continue;
                    --yardsLeft;
                    for (const auto& entry : static_cast<const ConstructionYard*>(structure)->getProductionQueue()) {
                        if (!entry.reservationID || entry.reservationFailed || !RefineryPlacement::refinery(entry.itemID)) continue;
                        const Coord size = getStructureSize(entry.itemID);
                        const unsigned sides = RefineryPlacement::sandSides(*currentGameMap,
                            entry.plotX, entry.plotY, size.x, size.y);
                        if (sides) plannedSandEdges.push_back({Coord(entry.plotX, entry.plotY), size, sides});
                    }
                }
                auto protectedSandEdge = [&](int tx, int ty) {
                    for (const auto& edge : plannedSandEdges)
                        if (RefineryPlacement::overlapsSandSide(edge.sides, edge.at.x, edge.at.y,
                                edge.size.x, edge.size.y, tx, ty, 1, 1)) return true;
                    return RefineryPlacement::sandFrontageAt(*currentGameMap, tx, ty);
                };
                for (int dy = 0; dy < sy; ++dy) {
                    for (int dx = 0; dx < sx; ++dx) {
                        if (Tile* t = currentGameMap->getTile(xPos + dx, yPos + dy)) {
                            t->setRoad(false);
                        }
                    }
                }
                for (int dy = -1; dy <= sy; ++dy) {
                    for (int dx = -1; dx <= sx; ++dx) {
                        const bool onFootprint = (dx >= 0 && dx < sx && dy >= 0 && dy < sy);
                        if (onFootprint) continue;
                        if (RefineryPlacement::onSandSide(sandSides, dx, dy, sx, sy)) continue;
                        const int tx = xPos + dx;
                        const int ty = yPos + dy;
                        if (!currentGameMap->tileExists(tx, ty)) continue;
                        Tile* t = currentGameMap->getTile(tx, ty);
                        if (t->hasAGroundObject()) continue;
                        if (!DuneCity::isCityBuildableTerrain(t->getType())) continue;
                        if (protectedSandEdge(xPos + dx, yPos + dy)) continue;
                        // Road overlay preserves the underlying tile/concrete owner.
                        t->setRoad(true);
                    }
                }
            }

            if ((builderID != NONE_ID) && (itemID != Structure_Wall) && (itemID != Structure_Park)) {
                newStructure->setJustPlaced();
            }

            // at the beginning of the game the first refinery gets a harvester for free (brought by a carryall);
            // in Mega Drive campaigns every pre-placed AI Refinery starts with its own Harvester.
            const bool family = ModManager::instance().isTornieFamilyContentActive();
            const bool mdStartRefinery = ModManager::instance().isMegaDriveContentActive()
                && currentGame->gameState == GameState::Start && byScenario && isAI()
                && numItem[Unit_Harvester] < numItem[Structure_Refinery];
            if((itemID == Structure_Refinery || (family && itemID == Structure_Doublefinery))
               && (((currentGame->gameState == GameState::Start)
                    && (numItem[Unit_Harvester] <= 0 || mdStartRefinery)
                    && (!family || byScenario)) || builderID != NONE_ID)) {
                const int gifts = itemID == Structure_Doublefinery ? 2 : 1;
                auto& authority = currentGame->getQuantBotMissionAuthority();
                QuantBotMissionAuthority::Origin origin;
                if(pBuilder) {
                    // A real placement input supersedes the purchase. Reserved native placement
                    // instead continues that order; scenario/replacement gifts stay unclaimed.
                    origin = authority.scopedIssuer() == QuantBotMissionAuthority::NoScope
                        ? pBuilder->getProductionOrigin() : authority.productionOrigin(*currentGame, *pBuilder);
                }
                for(int gift = 0; gift < gifts; ++gift) freeHarvester(xPos, yPos, origin);
            }

            // if this structure was built by a construction yard this construction yard must be informed
            if(pBuilder != nullptr) {
                if(itemID == Structure_RepairYard && AITelemetry::log().repairActive())
                    AITelemetry::log().repairCapitalPlaced(houseID, builderID, newObject->getObjectID(),
                        currentGame->getGameCycleCount(), pBuilder->getProductionProgress().getRawValue());
                pBuilder->unSetWaitingToPlace();

                if(currentGame->limitedToOne(itemID)) {
                    // Enforce the limit across all yards.
                    for(StructureBase* pStructure : structureList) {
                        if(pStructure->getOwner() == this && pStructure->getItemID() == Structure_ConstructionYard) {
                            ConstructionYard* pConstructionYard = static_cast<ConstructionYard*>(pStructure);
                            if(pBuilder != pConstructionYard) {
                                pConstructionYard->doCancelItem(itemID, false);
                            }
                        }
                    }
                }

                if (this == pLocalHouse) {
                    // A reserved building placed by the simulation must not end the
                    // player's planning cursor for the next one.
                    if(pBuilder->isSelected() && !currentGame->isPlanningPlacement()) {
                        currentGame->setCursorMode(Game::CursorMode_Normal);
                    }
                    pLocalPlayer->onPlaceStructure(newStructure);

                    // DuneCity: Check for first zone milestone
                    if (newStructure != nullptr && currentGame != nullptr) {
                        auto* citySim = currentGame->getCitySimulation();
                        if (citySim != nullptr && !citySim->wasFirstZoneMilestoneTriggered()) {
                            // Check if this is a zone structure (R/C/I)
                            ZoneStructure* pZone = dynamic_cast<ZoneStructure*>(newStructure);
                            if (pZone != nullptr) {
                                citySim->onFirstZoneBuilt();
                            }
                        }
                    }
                }

                // only if we were constructed by construction yard
                // => inform house of the building
                pBuilder->getOwner()->informWasBuilt(newObject);
                AITelemetry::log().write(currentGame->getGameCycleCount(), houseID, -1, "construction_completed",
                    AITelemetry::Record().set("builder", builderID).set("item", itemID)
                        .set("object", newObject->getObjectID()).set("x", xPos).set("y", yPos));
            }

            if(newStructure->isABuilder()) {
                static_cast<BuilderBase*>(newStructure)->updateBuildList();
            }

            return newStructure;

        } break;
    }

    return nullptr;
}




UnitBase* House::createUnit(int itemID, bool byScenario, int productionHouseID) {
    ObjectBase* newObject = ObjectBase::createObject(itemID, this, byScenario, productionHouseID);
    UnitBase* newUnit = dynamic_cast<UnitBase*>(newObject);

    if(newUnit == nullptr) {
        delete newObject;
        THROW(std::runtime_error, "Cannot create unit with itemID %d!", itemID);
    }

    return newUnit;
}




UnitBase* House::placeUnit(int itemID, int xPos, int yPos, bool byScenario) {
    UnitBase* newUnit = nullptr;
    if(currentGameMap->tileExists(xPos, yPos) == true) {
        Tile* pTile = currentGameMap->getTile(xPos,yPos);

        if(itemID == Unit_Saboteur || itemID == Unit_Soldier || itemID == Unit_Trooper
           || (ModManager::instance().usesExtendedUnits()
               && (itemID == Unit_GasInfantry || itemID == Unit_FlameTrooper))) {
            if((pTile->hasANonInfantryGroundObject() == true) || (pTile->infantryNotFull() == false)) {
                // infantry units can not placed on non-infantry units or structures (or the tile is already full of infantry units)
                return nullptr;
            }
        } else {
            if(pTile->hasAGroundObject() == true) {
                // non-infantry units can not placed on a tile where already some other unit or structure is placed on
                return nullptr;
            }
        }

        newUnit = createUnit(itemID, byScenario);
    }

    if (newUnit) {
        Coord pos = Coord(xPos, yPos);
        // Full Version starts a few vehicles on mountains, which they can only drive off.
        const Tile* pTile = currentGameMap->getTile(xPos, yPos);
        if (newUnit->canPass(xPos, yPos) || (byScenario && pTile->isMountain() && !pTile->hasAGroundObject()
                && ModManager::instance().getMegaDriveHack() == MegaDriveHack::FullVersion)) {
            // A scenario's own unit is already there when the map starts (keeps a bloom intact).
            if(byScenario) newUnit->deployAtMapStart(pos);
            else newUnit->deploy(pos);
        } else {
            newUnit->setVisible(VIS_ALL, false);
            newUnit->destroy();
            newUnit = nullptr;
        }
    }

    return newUnit;
}


/**
    This method returns the center of the base of this house.
    \return the coordinate of the center in tile coordinates
*/
Coord House::getCenterOfMainBase() const {
    struct StructureCenter {
        const StructureBase* structure;
        Coord centerPx;
    };

    std::vector<StructureCenter> ownedStructures;
    ownedStructures.reserve(structureList.size());

    long long sumX = 0;
    long long sumY = 0;

    for(const StructureBase* pStructure : structureList) {
        if(pStructure->getOwner() != this) {
            continue;
        }

        Coord centerPx = pStructure->getCenterPoint();
        ownedStructures.push_back({pStructure, centerPx});
        sumX += centerPx.x;
        sumY += centerPx.y;
    }

    if(ownedStructures.empty()) {
        return Coord::Invalid();
    }

    const double avgX = static_cast<double>(sumX) / ownedStructures.size();
    const double avgY = static_cast<double>(sumY) / ownedStructures.size();

    const StructureCenter* best = &ownedStructures.front();
    double bestDistSq = std::numeric_limits<double>::max();

    for(const auto& entry : ownedStructures) {
        const double dx = static_cast<double>(entry.centerPx.x) - avgX;
        const double dy = static_cast<double>(entry.centerPx.y) - avgY;
        const double distSq = dx*dx + dy*dy;

        if(distSq < bestDistSq) {
            bestDistSq = distSq;
            best = &entry;
        }
    }

    const Coord structureLocation = best->structure->getLocation();
    const Coord structureSize = best->structure->getStructureSize();

    return structureLocation + Coord(structureSize.x / 2, structureSize.y / 2);
}


/**
    This method returns the position of the strongest unit
    \return the coordinate of the strongest unit
*/
Coord House::getStrongestUnitPosition() const {
    Coord strongestUnitPosition = Coord::Invalid();
    Sint32 strongestUnitCost = 0;
    for(const UnitBase* pUnit : unitList) {
        if(pUnit->getOwner() == this) {
            Sint32 currentCost = currentGame->objectData.data[pUnit->getItemID()][houseID].price;

            if(currentCost > strongestUnitCost) {
                strongestUnitPosition = pUnit->getLocation();
                strongestUnitCost = currentCost;
            }
        }
    }

    return strongestUnitPosition;
}




void House::decrementHarvesters(int itemID) {
    numItem[itemID] = std::max(0, numItem[itemID] - 1);
    const int remainingWorkers = numItem[Unit_Harvester]
        + (ModManager::instance().isTornieFamilyContentActive()
           ? numItem[Unit_FastHarvester] + numItem[Unit_CapacityHarvester] : 0);

    if(remainingWorkers <= 0) {

        if(hasRefinery()) {
            Coord   closestPos;
            FixPoint    closestDistance = FixPt_MAX;
            StructureBase *pClosestRefinery = nullptr;

            for(StructureBase* pStructure : structureList) {
                if(pStructure->acceptsHarvesterDropoff() && (pStructure->getOwner() == this) && (pStructure->getHealth() > 0)) {
                    Coord pos = pStructure->getLocation();

                    Coord closestPoint = pStructure->getClosestPoint(pos);
                    FixPoint refineryDistance = blockDistance(pos, closestPoint);
                    if(!pClosestRefinery || (refineryDistance < closestDistance)) {
                            closestDistance = refineryDistance;
                            pClosestRefinery = pStructure;
                            closestPos = pos;
                    }
                }
            }

            if(pClosestRefinery && (currentGame->gameState == GameState::Running)) {
                freeHarvester(pClosestRefinery->getLocation());
            }
        }
    }
}
