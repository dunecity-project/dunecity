#include "QuantBotInternal.h"
#include <dunecity/HospitalCare.h>
#include <players/QuantBotCityPolicy.h>
#include <players/HumanPlayer.h>
#include <House.h>
#include <Game.h>
#include <Map.h>
#include <misc/CampaignControls.h>
#include <dunecity/CitySimulation.h>
#include <players/QuantBotConfig.h>
#include <units/Harvester.h>
#include <sand.h>
#include <structures/StructureBase.h>
#include <units/UnitBase.h>
#include <Trigger/ReinforcementTrigger.h>
#include <Trigger/TriggerManager.h>
#include <FileClasses/INIFile.h>
#include <FileClasses/FileManager.h>
#include <dunecity/CityEffects.h>
#include <mod/ModManager.h>
#include <structures/BuilderBase.h>
#include <structures/ZoneStructure.h>
#include <dunecity/CityStructurePopulation.h>

int QuantBot::getCityPopulationLimit(int mapArea) const {
    if(!currentGame || !currentGame->isCitySimEnabled() || switchedOff()
       || gameMode != GameMode::Custom || campaignPolicyApplies()) return 0;
    // All custom-game QuantBots share the same difficulty ceiling, including
    // helpers in a human-controlled house and support-mode controllers.
    const bool hardCityMatch = difficulty == Difficulty::Hard && botConfig().force.hardCityMatch;
    int limit = QuantBotCityPolicy::populationLimit(static_cast<int>(difficulty), mapArea, hardCityMatch);
    // A population goal is never above the bot's own ceiling: the house it serves must reach it.
    if (const int goal = objectiveTarget(MissionObjectivePolicy::Population); goal > 0 && limit != QuantBotCityPolicy::kUnlimited)
        limit = std::max(limit, goal + goal / 4);
    // Hard grows past its base ceiling while another house's city (last census, the same
    // structure population the ceiling is checked against) is bigger, up to that city.
    const auto* sim = currentGame->getCitySimulation();
    if(hardCityMatch && sim && sim->isInitialized()) {
        int largestOther = 0;
        for(int h=0; h<DuneCity::kMaxCityHouses; ++h) {
            const auto* house=getHouse(h);
            if (h==getHouse()->getHouseID() || !house) continue;
            if (honestEnemyKnowledgeActive() && house->getTeamID()!=getHouse()->getTeamID()) {
                // Known tier-one residential capacity is a proxy; rival population/zone levels are private.
                int capacity=0;
                for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
                    if (contact.structure && contact.owner==h) capacity+=DuneCity::getZonePopulation(contact.item,1);
                largestOther=std::max(largestOther,QuantBotCityPolicy::displayPopulation(capacity));
            } else largestOther=std::max(largestOther,
                QuantBotCityPolicy::displayPopulation(sim->getHouseState(h).getTotalPop()));
        }
        limit = QuantBotCityPolicy::withLargestRival(limit, largestOther);
    }
    return std::max(0, limit);
}

bool QuantBot::isAlliedWithHuman() const {
    if (!getHouse()) return false;
    // The selected campaign house is the player even when no human controller
    // is registered. Reuse every existing player/partner policy consistently.
    if (botConfig().force.campaignPlayerHouse && currentGame
        && campaignPolicyApplies()
        && getHouse()->getHouseID() == currentGame->getGameInitSettings().getHouseID()) return true;
    for (int h=0; h<NUM_HOUSES; ++h) if (const auto* house=getHouse(h)) {
        if (house->getTeamID()!=getHouse()->getTeamID()) continue;
        for (const auto& player : house->getPlayerList())
            if (dynamic_cast<const HumanPlayer*>(player.get())) return true;
    }
    return false;
}

// Original permissions and budget are independent of later construction or spice loss.
bool QuantBot::campaignCityEconomy() const {
    return isCampaignEnemy() && currentGame->isCitySimEnabled()
        && ModManager::instance().isDuneCityContentActive()
        && currentGame->getCitySimulation() && currentGame->getCitySimulation()->isInitialized();
}

void QuantBot::noteCampaignOriginalState(bool legacySave) {
    campaignOriginalStructures.clear();
    for (Uint32 item=ItemID_FirstID; item<=ItemID_LastID; ++item)
        if (isStructure(item) && initialItemCount[item]>0) campaignOriginalStructures.insert(item);
    int refineries = initialItemCount[Structure_Refinery];
    // Old saves contain AI-added permissions in initialItemCount. Recover the
    // authored named-house scenario where available, including destroyed types.
    if (legacySave) {
        try {
            const auto& setup = getGameInitSettings();
            auto file = setup.getFiledata().empty() ? pFileManager->openCampaignFile(setup.getFilename())
                : sdl2::RWops_ptr(SDL_RWFromConstMem(setup.getFiledata().data(),int(setup.getFiledata().size())));
            INIFile scenario(file.get());
            if (scenario.hasSection("STRUCTURES")) {
                std::set<Uint32> types; int authoredRefineries=0; bool namedHouses=false;
                for (const auto& key:scenario.getSection("STRUCTURES")) {
                    std::string houseName,building,health,position;
                    const bool generic=key.getKeyName().compare(0,3,"GEN")==0;
                    if (generic) {
                        if (!splitString(key.getStringValue(),houseName,building)) continue;
                    } else if (key.getKeyName().compare(0,2,"ID")!=0
                        || !splitString(key.getStringValue(),houseName,building,health,position)) continue;
                    const int house = getHouseByName(houseName);
                    if (house<0 || house>=NUM_HOUSES) continue;
                    namedHouses=true;
                    if (house!=getHouse()->getHouseID()) continue;
                    const auto item=getItemIDByName(building);
                    if (!isStructure(item) || !currentGame->objectData.data[item][house].enabled) continue;
                    if (!generic || item==Structure_Wall) types.insert(item);
                    if (item==Structure_Refinery) ++authoredRefineries;
                }
                if (namedHouses) {campaignOriginalStructures=std::move(types);refineries=authoredRefineries;}
            }
        } catch (const std::exception&) {
            // Custom/removed older content retains its saved permissions.
            logWarn("Cannot recover original campaign scenario; retaining legacy building permissions");
        }
    }
    campaignBaseline.refineries=refineries;
    const auto& settings=botConfig().getSettings(int(difficulty));
    int allowedRefineries=difficulty==Difficulty::Hard && getGameInitSettings().getMission()>=21 ? 2 : refineries;
    allowedRefineries=std::max(allowedRefineries,settings.refineryMinimum);
    int allowance=std::max(0,settings.harvesterLimitPerRefineryMultiplier*allowedRefineries);
    if (const int ceiling=harvesterCountCeiling();ceiling>0) allowance=std::min(allowance,ceiling);
    if (const int ceiling=getHouse()->getMaxHarvesters();ceiling>0) allowance=std::min(allowance,ceiling);
    campaignBaseline.allowance=refineries>0 ? allowance : 0;
    campaignBaselineCaptured=true;
}

bool QuantBot::campaignPermitsStructure(Uint32 item) const {
    if (!campaignCityEconomy() || !isStructure(item)) return true;
    if (item == Structure_ResearchLab)
        return currentGame->getGameInitSettings().getGameOptions().researchLab;
    // An RTS building's city employment role is NOT permission to introduce it.
    if (isZoneStructure(item) || item==Structure_PoliceStation || item==Structure_NuclearPlant
        || item==Structure_Stadium || item==Structure_Airport
        || item==Structure_Road || item==Structure_Slab1 || item==Structure_Slab4) return true;
    return campaignBaselineCaptured ? campaignOriginalStructures.count(item)>0 : initialItemCount[item]>0;
}

bool QuantBot::campaignPostSpice() const {
    if (!campaignCityEconomy() || campaignMapHasSpice) return false;
    for (const auto* unit:getUnitList()) if (unit->getOwner()==getHouse() && unit->getHealth()>0)
        if (const auto* worker=dynamic_cast<const Harvester*>(unit);worker && worker->getAmountOfSpice()>0) return false;
    return QuantBotCityCampaignPolicy::postSpiceConfirmed(0,0,campaignSpiceZeroSince,
        getGameCycleCount(),MILLI2CYCLES(30000));
}

QuantBotCityCampaignPolicy::Limits QuantBot::campaignCityLimits() const {
    if (!campaignCityEconomy()) return {};
    return QuantBotCityCampaignPolicy::limits(int(difficulty),
        QuantBotCityCampaignPolicy::displayLevel(currentGame->techLevel),campaignBaseline,
        campaignPostSpice(),getHouse()->getMaxHarvesters());
}

int QuantBot::campaignHarvesterTarget() const {
    return campaignMapHasSpice ? campaignCityLimits().harvesters : 0;
}

int QuantBot::campaignHarvesterCeiling() const {
    if (!campaignCityEconomy() || !campaignBaselineCaptured) return -1;
    return std::min(std::max(0,harvesterLimit),campaignHarvesterTarget());
}

bool QuantBot::campaignCanAddHarvester() const {
    if (switchedOff()) return true;
    const int ceiling = campaignHarvesterCeiling();
    return ceiling < 0 || campaignCommittedCount(Unit_Harvester)
        + campaignCommittedCount(Unit_RebelHarvester) < ceiling;
}

int QuantBot::campaignCommittedCount(Uint32 item) const {
    int count=getHouse()->getNumItems(item);
    for (const auto* structure:getStructureList()) if (structure->getOwner()==getHouse())
        if (const auto* builder=dynamic_cast<const BuilderBase*>(structure))
            for (const auto& queued:builder->getBuildList()) if (queued.itemID==item) count+=queued.num;
    return count;
}

int QuantBot::campaignIncomeForecastPerMinute() const {
    if (!campaignCityEconomy()) return 0;
    const auto* sim=currentGame->getCitySimulation();
    const auto& state=sim->getHouseState(getHouse()->getHouseID());
    const int tax=sim->getCityTax(getHouse()->getHouseID()),land=state.avgLandValue>0 ? state.avgLandValue : 128;
    int income=DuneCity::annualPerMinute(DuneCity::computeAnnualTaxRevenue(state.taxBaseEighths,tax,land));
    // Forecast committed/developing zones using the actual tax and population
    // functions, never a universal credits-per-zone constant.
    for (Uint32 kind:{Structure_ZoneResidential,Structure_ZoneCommercial,Structure_ZoneIndustrial}) {
        int expectedPopulation=std::max(0,campaignCommittedCount(kind)-getHouse()->getNumItems(kind))
            * DuneCity::getZonePopulation(kind,1);
        for (const auto* structure:getStructureList()) if(structure->getOwner()==getHouse() && structure->getItemID()==kind) {
            const auto pos=structure->getLocation();
            if (!getMap().tileExists(pos.x,pos.y)) continue;
            const int population=DuneCity::getStructurePopulation(structure,getMap().getTile(pos.x,pos.y)->getCityZoneDensity());
            expectedPopulation+=std::max(0,DuneCity::getZonePopulation(kind,1)-population);
        }
        income+=DuneCity::annualPerMinute(DuneCity::computeAnnualTaxRevenue(DuneCity::taxablePopulationEighths(kind,expectedPopulation,1),tax,land)/2);
    }
    income-=DuneCity::annualPerMinute(state.lastPoliceExpense);
    if (getHouse()->isPowerRequired()) income-=getHouse()->getPowerRequirement()/8;
    if (campaignMapHasSpice) {
        const int workers=std::max(campaignHarvesterTarget(),campaignCommittedCount(Unit_Harvester)+campaignCommittedCount(Unit_RebelHarvester));
        income+=workers*QuantBotCityCampaignPolicy::kReferenceIncomePerHarvester;
    }
    return std::max(0,income);
}

bool QuantBot::campaignAllowsZone(int zonesIncludingQueued) const {
    return !campaignCityEconomy() || QuantBotCityCampaignPolicy::allowsDiscretionaryExpansion(
        zonesIncludingQueued,campaignCityLimits().sharedZoneCap,campaignIncomeForecastPerMinute(),
        QuantBotCityCampaignPolicy::totalIncomeGoalPerMinute(campaignBaseline));
}

bool QuantBot::campaignAvailableToBuild(const BuilderBase* builder, Uint32 item) const {
    if (!builder->isAvailableToBuild(item) || !campaignPermitsStructure(item)) return false;
    if (item==Unit_MCV && !campaignPermitsStructure(Structure_ConstructionYard)) return false;
    if (campaignCityEconomy() && isZoneStructure(item))
        return campaignAllowsZone(campaignCommittedCount(Structure_ZoneResidential)
            +campaignCommittedCount(Structure_ZoneCommercial)+campaignCommittedCount(Structure_ZoneIndustrial));
    return true;
}

void QuantBot::doProduceItem(const BuilderBase* builder, Uint32 item, bool allowEmergencySingle) const {
    if (!campaignAvailableToBuild(builder,item)) return;
    // Authoritative order boundary: a missed selector cannot leak an ordinary single. Only the
    // validated build-pass air response can grant the counted Trooper exception.
    if ((item == Unit_Soldier || item == Unit_Trooper) && infantryOrderFor(builder, item) != item
        && !(allowEmergencySingle && item == Unit_Trooper)) return;
    if ((item == Unit_Infantry || item == Unit_Troopers) && botConfig().force.squadOrders
        && getHouse()->getCredits() < purchasePrice(builder, item)) return;
    // InfantryCap: the authoritative boundary for every controller's infantry order (build pass,
    // front garrison, capture reserve, levy, lanes). Over the cap the house just stops buying.
    if (!infantryCapAdmits(builder, item)) {
        ++infantryCapBlocks_;
        const Uint32 now = getGameCycleCount();
        if (infantryCapLogCycle_ == std::numeric_limits<Uint32>::max()
            || now - infantryCapLogCycle_ >= Uint32(MILLI2CYCLES(30000))) {
            infantryCapLogCycle_ = now;
            int64_t infantry = 0, army = 0;
            infantryCapState(infantry, army);
            SDL_Log("INFANTRY_CAP: event=blocked house=%d item=%u infantry_value=%lld army_value=%lld"
                    " cap_percent=%d blocked_total=%llu cycle=%u",
                getHouse()->getHouseID(), item, static_cast<long long>(infantry),
                static_cast<long long>(army), kInfantryCapPercent,
                static_cast<unsigned long long>(infantryCapBlocks_), now);
        }
        return;
    }
    if (campaignCityEconomy() && (item==Unit_Harvester || item==Unit_RebelHarvester)) {
        const int ceiling=campaignHarvesterCeiling();
        if (ceiling>=0 && campaignCommittedCount(Unit_Harvester)+campaignCommittedCount(Unit_RebelHarvester)>=ceiling) return;
    }
    Player::doProduceItem(builder,item);
}

int QuantBot::harvesterCountCeiling() const {
    return difficulty == Difficulty::Brutal && isCampaignEnemy() ? 7 : 0;
}

int QuantBot::campaignAllyHarvesterLimit() const {
    return currentGame && campaignPolicyApplies()
        && difficulty == Difficulty::Brutal && isAlliedWithHuman()
        && currentGame->getGameInitSettings().getMission() >= CampaignControls::firstMission(8)
        && currentGame->getGameInitSettings().getGameOptions().harvesterCeiling() == 0
        ? 20 : 0;
}

bool QuantBot::campaignPolicyApplies() const {
    // The DuneCity campaign's missions are build-from-scratch skirmish maps: their QuantBots
    // keep Custom rules instead of Classic Campaign's fixed-base rebuild cap. So does a Razor
    // house that starts without a base, and the Razor maps of old saved games.
    if(currentGame && (currentGame->getGameInitSettings().isDuneCityCampaign()
                       || currentGame->getGameInitSettings().isLegacyRazorCampaign()
                       || (currentGame->getGameInitSettings().isRazorMissionsCampaign()
                           && gameMode == GameMode::Custom))) return false;
    return currentGame && (isCampaignGameType(currentGame->gameType)
        || (isScenarioGameType(currentGame->gameType) && botConfig().force.singleMissionCampaignPolicy));
}

bool QuantBot::objectivePlanningActive() const {
    if (!currentGame || botConfig().force.cityObjectivePlanning == 0 || switchedOff() || getHouse() == nullptr) return false;
    if (!currentGame->getMissionObjectives().isActive()) return false;
    const House* outcome = currentGame->getOutcomeHouse();
    return outcome != nullptr && outcome->getTeamID() == getHouse()->getTeamID();
}

bool QuantBot::customRulesGame() const {
    if (!currentGame) return false;
    const auto& init = currentGame->getGameInitSettings();
    const auto type = init.getGameType();
    return type == GameType::CustomGame || type == GameType::CustomMultiplayer
        || init.isDuneCityCampaign() || init.isLegacyRazorCampaign()
        || (init.isRazorMissionsCampaign() && gameMode == GameMode::Custom);
}

bool QuantBot::objectiveGracePeriod() const {
    if (!currentGame || getHouse() == nullptr) return false;
    const auto& objectives = currentGame->getMissionObjectives();
    if (!objectives.enemyAttacksHeld(getGameCycleCount())) return false;
    const House* outcome = currentGame->getOutcomeHouse();
    return outcome != nullptr && outcome->getTeamID() != getHouse()->getTeamID();
}

int QuantBot::objectiveTarget(int goal) const {
    if (goal < 0 || goal >= MissionObjectivePolicy::GoalCount || !objectivePlanningActive()) return 0;
    const auto& targets = currentGame->getMissionObjectives().targets;
    return targets.used[goal] ? std::max(1, targets.value[goal]) : 0;
}

bool QuantBot::isCampaignEnemy() const {
    return currentGame && campaignPolicyApplies()
        && !builderOnly() && difficulty != Difficulty::Defend && !isAlliedWithHuman();
}

CampaignDifficultyPolicy::Profile QuantBot::campaignProfile() const {
    auto profile=CampaignDifficultyPolicy::profile(static_cast<int>(difficulty),currentGame->techLevel);
    // The second difficulty lever: the value one ground wave may hold. Easy keeps its smaller
    // early-mission waves in proportion (900 / 1,200 of 1,700 at the defaults).
    const auto& force=botConfig().force;
    if (difficulty==Difficulty::Easy) {
        profile.value=int(int64_t(profile.value)*force.campaignEasyWaveValue/1700);
        if (easiestCampaign()) {
            profile.value=EasiestPolicy::waveValue(profile.value);
            profile.units=EasiestPolicy::waveUnits(profile.units);
        }
    }
    else if (difficulty==Difficulty::Medium) profile.value=force.campaignMediumWaveValue;
    else if (difficulty==Difficulty::Hard) {
        profile.value=force.campaignHardWaveValue;
        if(force.campaignHouseWaveExperiment && isCampaignEnemy() && !currentGame->isCitySimEnabled()) {
            int bases=0;
            for(int h=0;h<NUM_HOUSES;++h) {
                const auto* house=getHouse(h);
                if (honestEnemyKnowledgeActive() && house && house->getTeamID()!=getHouse()->getTeamID()) continue;
                if(house && !house->isNatives() && house->isAlive()
                   && house->getTeamID()==getHouse()->getTeamID()
                   && house->getNumStructures()>house->getNumItems(Structure_Wall)+house->getNumItems(Structure_Park)) ++bases;
            }
            profile.value=CampaignDifficultyPolicy::hardWaveValue(profile.value,bases,force.campaignHouseWaveExperiment,
                force.campaignHouseWaveOneValue,force.campaignHouseWaveTwoValue,force.campaignHouseWaveThreeValue);
        }
    }
    return profile;
}

bool QuantBot::campaignCombatUnit(const UnitBase* unit) const {
    return unit && unit->getOwner()==getHouse() && unit->getHealth()>0
        && unit->canAttack() && unit->getItemID()!=Unit_Saboteur
        && !QuantBotInternal::harvesterItem(unit->getItemID()) && unit->getItemID()!=Unit_Sandworm
        && unit->getItemID()!=Unit_MCV && unit->getItemID()!=Unit_Carryall;
}

bool QuantBot::reserveDamagedUnitForRepair(const UnitBase* unit) const {
    // Only a unit that can actually be repaired may be withheld for repair.
    // UnitBase::doRepair is empty and only GroundUnit drives to a repair yard,
    // so reserving a damaged aircraft removes it from every later order and
    // never heals it. Damaged aircraft remain available for combat.
    if (unit->isAFlyingUnit()) return false;
    // A deviated unit is refused by our repair yards for as long as we hold it, so reserving it
    // has the same effect as reserving an aircraft: withdrawn from every order, never healed.
    if (!unit->isEligibleForRepair()) return false;
    // HospitalInfantry or Wounded Infantry Seek Hospital: a soldier on a Hospital trip belongs to the
    // trip until it is healed.
    if (unit->isInfantry() && (sendsInfantryToHospital() || DuneCity::HospitalCare::seeksHospital())
        && DuneCity::HospitalCare::tripOf(unit)) return true;
    if (retreatPreserveActive() && !fighterOnly() && unit->isAGroundUnit() && !unit->isInfantry()
        && QuantBotInternal::mobileCombatItem(unit->getItemID()) && getHouse()->hasRepairYard()
        && !declinesUnfundedRepair(unit)) {
        const auto* target = honestEnemyKnowledgeActive() ? observedArmyTarget(unit) : unit->getTarget();
        // A repair trip owns the unit until full health, not just until it
        // crosses the entry threshold. Both target and health are saved state.
        if (unit->getHealth() * 5 < unit->getMaxHealth() * 4
            || (target && target->getOwner() == getHouse() && target->getItemID() == Structure_RepairYard
                && unit->getHealth() < unit->getMaxHealth())) return true;
    }
    // Easy/Medium campaign troops cannot recover at home without a repair yard.
    // Keep them available for combat instead of withdrawing and excluding them
    // from every later wave. Explicit retreat/manual orders remain protected.
    return unit->isBadlyDamaged() && !declinesUnfundedRepair(unit)
        && !(currentGame && campaignPolicyApplies()
            && (difficulty==Difficulty::Easy || difficulty==Difficulty::Medium) && !getHouse()->hasRepairYard());
}

CampaignDifficultyPolicy::Pressure QuantBot::campaignPressure() const {
    CampaignDifficultyPolicy::Pressure result;
    result.lastActive=campaignWave.lastActive;
    for (auto id : campaignWave.members) {
        const auto* unit=dynamic_cast<const UnitBase*>(getObject(id));
        // Include transported survivors so pickup cannot free an assault slot.
        if (!campaignCombatUnit(unit)) continue;
        ++result.units;
        result.value+=std::max(100,currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price);
    }
    result.houses=result.units>0 ? 1 : 0;
    return result;
}


bool QuantBot::campaignCanLaunch() const {
    if (!isCampaignEnemy()) return true;
    // Each successful Easy/Medium/Hard dispatch starts its next-wave countdown.
    // Surviving attackers keep fighting but never block a later ready wave.
    return campaignWave.initialized && getGameCycleCount() >= campaignWave.opening
        && (!campaignProfile().limitedWave || attackTimer <= 0);
}

bool QuantBot::campaignLocalContact(Uint32 targetID) const {
    if (honestEnemyKnowledgeActive()) {
        const auto* contact = defenceContact(targetID);
        if (!contact) return false;
        const int radius = std::max(difficulty <= Difficulty::Medium ? 7 : 10, contact->range + 2);
        for (const auto* building : getStructureList())
            if (building->getOwner() == getHouse() && building->getHealth() > 0
                && blockDistance(contact->location, building->getClosestPoint(contact->location)) <= radius) return true;
        for (const auto* worker : getUnitList())
            if (worker->getOwner() == getHouse() && QuantBotInternal::harvesterItem(worker->getItemID())
                && worker->isActive() && blockDistance(contact->location, worker->getLocation())
                    <= std::max(4, contact->range + 2)) return true;
        return false;
    }
    const auto* target = getObject(targetID);
    if (!target || target->getHealth()<=0 || !target->isActive()) return false;
    // Artillery can fire from beyond the old seven-tile perimeter. Include its
    // firing range so a base cannot be shelled without its defenders responding.
    const int radius=std::max(difficulty<=Difficulty::Medium ? 7 : 10,target->getWeaponRange()+2);
    for (const auto* building : getStructureList())
        if (building->getOwner()==getHouse() && building->getHealth()>0
            && blockDistance(target->getLocation(),building->getClosestPoint(target->getLocation()))<=radius) return true;
    // Workers need protection wherever the spice field is. The contact remains
    // bounded around the worker, including an artillery attacker's firing range.
    for (const auto* worker : getUnitList())
        if (worker->getOwner()==getHouse() && QuantBotInternal::harvesterItem(worker->getItemID()) && worker->isActive()
            && blockDistance(target->getLocation(),worker->getLocation())<=std::max(4,target->getWeaponRange()+2)) return true;
    return false;
}

bool QuantBot::campaignDefensiveContact(const UnitBase* unit, Uint32 targetID) const {
    if (honestEnemyKnowledgeActive()) {
        if (!unit) return false;
        if (localDefenceRequestActive(unit)) return true;
        const auto assigned = defenceAssignments.find(unit->getObjectID());
        if (targetID == NONE_ID && assigned != defenceAssignments.end()) targetID = assigned->second;
        const auto* contact = defenceContact(targetID);
        if (!contact) return false;
        if (campaignLocalContact(targetID)) return true;
        return assigned != defenceAssignments.end() && assigned->second == targetID
            && blockDistance(contact->location, unit->getGuardPoint())
                <= std::max(unit->getWeaponRange(), contact->range) + 2;
    }
    const auto* target = getObject(targetID);
    if (!target || target->getHealth()<=0 || !target->isActive()) return false;
    if (campaignLocalContact(targetID)) return true;
    // A lone defender also fights back when shot outside the base perimeter.
    // Anchor this response to where it was hit, rather than authorizing a chase
    // across the map. Existing assignment/guard-point state survives save/load.
    const auto assigned=defenceAssignments.find(unit->getObjectID());
    return assigned!=defenceAssignments.end() && assigned->second==target->getObjectID()
        && blockDistance(target->getLocation(),unit->getGuardPoint())
            <= std::max(unit->getWeaponRange(),target->getWeaponRange())+2;
}

void QuantBot::onScriptedReinforcement(const UnitBase* unit) {
    if (!isCampaignEnemy() || !campaignCombatUnit(unit)) return;
    // Authored attacks keep their orders independently of automatic wave slots
    // and timers. Register cargo now so transit and save/load preserve intent.
    scriptedAssaults.insert(unit->getObjectID());
    traceDecision("campaign_scripted_assault",AITelemetry::Record()
        .set("unit",unit->getObjectID()).set("item",unit->getItemID())
        .set("active",unit->isActive()));
}

void QuantBot::holdCampaignUnit(const UnitBase* unit) {
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return;
    if (!campaignCombatUnit(unit) || !unit->isActive() || !unit->isRespondable() || unit->getAttackMode()==RETREAT) return;
    const StructureBase* home=nullptr; int distance=INT32_MAX;
    for (const auto* building : getStructureList()) {
        if (building->getOwner()!=getHouse() || building->getHealth()<=0) continue;
        int d=blockDistance(unit->getLocation(),building->getLocation()).lround();
        if (d<distance) {home=building;distance=d;}
    }
    const Coord point=home ? home->getClosestPoint(unit->getLocation()) : unit->getLocation();
    defenceAssignments.erase(unit->getObjectID());
    if (unit->hasATarget()) doMove2Pos(unit,unit->getX(),unit->getY(),false);
    if (unit->hasATarget() || unit->getAttackMode()!=AREAGUARD) doSetAttackMode(unit,AREAGUARD);
    const_cast<UnitBase*>(unit)->setGuardPoint(point);
    if (home && distance>6 && (!unit->isMoving() || !unit->wasForced()))
        doMove2Pos(unit,point.x,point.y,true);
}

void QuantBot::updateCampaignWave() {
    if (!isCampaignEnemy()) return;
    const auto now=getGameCycleCount();
    const auto profile=campaignProfile();
    if (!campaignWave.initialized) {
        // The map's first offensive enemy reinforcement is the opening signal.
        // Human deliveries, home reinforcements and economic cargo do not count.
        Uint32 anchor=std::numeric_limits<Uint32>::max();
        for (const auto& trigger : currentGame->getTriggerManager().getTriggers()) {
            const auto* reinforcement=dynamic_cast<const ReinforcementTrigger*>(trigger.get());
            if (!reinforcement || reinforcement->getDropLocation()==Drop_Homebase) continue;
            const auto* house=getHouse(reinforcement->getHouseID());
            if (!house || house->getTeamID()!=getHouse()->getTeamID()) continue;
            bool enemy=false;
            for (const auto& player : house->getPlayerList())
                if (const auto* bot=dynamic_cast<const QuantBot*>(player.get());bot && bot->isCampaignEnemy()) enemy=true;
            if (!enemy) continue;
            bool combat=false;
            for (auto item : reinforcement->getDroppedUnits())
                combat |= item!=Unit_Harvester && item!=Unit_RebelHarvester
                    && item!=Unit_Carryall && item!=Unit_MCV && item!=Unit_Sandworm;
            if (combat) anchor=std::min(anchor,reinforcement->getCycleNumber());
        }
        // The original first two levels have no reinforcement entries. Give
        // their existing troops an explicit four-minute opening signal rather
        // than adding free units. Easy/Medium then stagger within minutes 4–6.
        const auto& setup=getGameInitSettings();
        // So do the Razor missions without an offensive reinforcement.
        const bool earlyCoreMap=setup.isRazorMissionsCampaign() || (setup.getMission()>=1 && setup.getMission()<=4
            && (ModManager::instance().isVanillaRules(setup.getModName()) || ModManager::instance().isDuneCityContentActive()));
        const bool earlySignal=anchor==std::numeric_limits<Uint32>::max() && earlyCoreMap;
        if (earlySignal) anchor=MILLI2CYCLES(4*60000);
        // An unknown missing trigger must never authorize an immediate attack.
        if (anchor==std::numeric_limits<Uint32>::max()) {
            campaignWave.opening=anchor;campaignWave.initialized=true;
            attackTimer=std::numeric_limits<Sint32>::max();
            traceDecision("campaign_opening_missing_trigger",AITelemetry::Record());
            return;
        }
        // The third difficulty lever: seconds an Easy/Medium/Hard opponent waits after the
        // map's reinforcement trigger, on top of its 0-2 minute stagger. Brutal opens on the
        // trigger. Missions 1-4 have no trigger and keep their fixed minute 4-6 opening.
        const auto& force=botConfig().force;
        const int waitSeconds=earlySignal ? 0
            : difficulty==Difficulty::Easy ? force.campaignEasyOpeningDelaySec
                + (easiestCampaign() ? EasiestPolicy::kCampaignOpeningDelaySec : 0)
            : difficulty==Difficulty::Medium ? force.campaignMediumOpeningDelaySec
            : difficulty==Difficulty::Hard ? force.campaignHardOpeningDelaySec : 0;
        const auto delay=CampaignDifficultyPolicy::openingDelayMs(static_cast<int>(difficulty),
            getGameInitSettings().getRandomSeed(),anchor,getHouse()->getHouseID())
            + static_cast<uint32_t>(waitSeconds)*1000u;
        campaignWave.opening=anchor+MILLI2CYCLES(delay);
        campaignWave.initialized=true;
        attackTimer=campaignWave.opening>now ? campaignWave.opening-now : 0;
        traceDecision("campaign_opening",AITelemetry::Record().set("trigger_cycle",anchor)
            .set("delay_ms",delay).set("opening_cycle",campaignWave.opening)
            .set("early_map_signal",earlySignal).set("lever_opening_delay_s",waitSeconds)
            .set("lever_wave_value",profile.limitedWave ? profile.value : -1)
            .set("harvester_limit",harvesterLimit).set("military_limit",militaryValueLimit)
            .set("repair_yard_target",initialItemCount[Structure_RepairYard]));
    }
    // Easy/Medium retain their saved break between waves. Hard/Brutal use
    // readiness alone after the opening signal.
    if (now>=campaignWave.opening && !profile.limitedWave) attackTimer=0;
    const bool lostFront=honestEnemyKnowledgeActive() && campaignWave.front!=NONE_ID && !defenceContact(campaignWave.front);
    if (lostFront) campaignWave.front=NONE_ID;
    for(auto it=scriptedAssaults.begin();it!=scriptedAssaults.end();) {
        const auto* unit=dynamic_cast<const UnitBase*>(getObject(*it));
        if (unit && honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) {
            it=scriptedAssaults.erase(it); continue;
        }
        if (!campaignCombatUnit(unit)) it=scriptedAssaults.erase(it);
        else if (unitRole(unit, {UnitRole::Repair}) != UnitRole::Free || unit->getAttackMode()==RETREAT) {
            holdCampaignUnit(unit);it=scriptedAssaults.erase(it);
        } else ++it;
    }
    const bool hadWave=!campaignWave.members.empty();
    for (auto it=campaignWave.members.begin();it!=campaignWave.members.end();) {
        const auto* unit=dynamic_cast<const UnitBase*>(getObject(*it));
        if (unit && honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) {
            it=campaignWave.members.erase(it); continue;
        }
        if (!campaignCombatUnit(unit)) {it=campaignWave.members.erase(it);continue;}
        if (lostFront && unit->isActive() && unit->isRespondable() && unit->isHuntingToward()
            && !unit->hasATarget() && unitRole(unit,{UnitRole::Repair,UnitRole::Defence})==UnitRole::Free)
            advanceKnownObjective(unit,nullptr);
        if (unitRole(unit, {UnitRole::Repair}) != UnitRole::Free || unit->getAttackMode()==RETREAT
            || (unit->isActive() && !unit->hasATarget() && !unit->isMoving()
                && now-campaignWave.launched>=MILLI2CYCLES(profile.sortieMs))) {
            holdCampaignUnit(unit); it=campaignWave.members.erase(it); continue;
        }
        ++it;
    }
    if (hadWave || !campaignWave.members.empty()) campaignWave.lastActive=now;
    if (hadWave && campaignWave.members.empty()) {
        traceDecision("campaign_wave_end",AITelemetry::Record().set("next_attack_in_cycles",std::max(0,attackTimer)));
    }
    for (const auto* unit : getUnitList()) if (campaignCombatUnit(unit) && unit->isActive()
        && (!honestEnemyKnowledgeActive() || defenceOrdersAllowed(unit))
        && !campaignWave.members.count(unit->getObjectID())
        && !scriptedAssaults.count(unit->getObjectID())) {
        // Authored offensive arrivals are registered at the trigger. Only
        // unassigned troops and autonomous defensive pursuit are held here.
        const auto* target=honestEnemyKnowledgeActive() ? observedArmyTarget(unit) : unit->getTarget();
        if (unit->getAttackMode()==HUNT || (target && !campaignDefensiveContact(unit,target->getObjectID())))
            holdCampaignUnit(unit);
    }
}

const ObjectBase* QuantBot::campaignObjective(const UnitBase* unit, int group) const {
    if (honestEnemyKnowledgeActive()) {
        const auto* contact=knownOffensiveObjective(unit,-1,-1,group);
        return contact ? observedDefenceTarget(*contact) : nullptr;
    }
    const ObjectBase* chosen=nullptr; int best=INT32_MAX;
    for (const auto* building : getStructureList()) {
        if (building->getOwner()->getTeamID()==getHouse()->getTeamID() || building->getHealth()<=0
            || !building->isVisible(getHouse()->getTeamID())) continue;
        int score=blockDistance(unit->getLocation(),building->getLocation()).lround()*10;
        if (difficulty>=Difficulty::Hard && group>0
            && (building->getItemID()==Structure_Refinery || building->getItemID()==Structure_HeavyFactory)) score-=100;
        if (difficulty==Difficulty::Brutal && group>0)
            score+=(building->getOwner()->getHouseID()+getHouse()->getHouseID()+group)%3*30;
        if (score<best) {best=score;chosen=building;}
    }
    return chosen;
}

bool QuantBot::scoutCampaignFront(const UnitBase* unit) {
    // HUNT can repeatedly acquire a distant carryall, which ground units then
    // refuse to chase. Explore terrain when there is no visible base instead
    // of treating HUNT alone as an exploration order. No hidden objects are read.
    if (!unit->isAGroundUnit() || !unit->isActive() || !unit->isRespondable()
        || unit->isMoving() || unit->hasATarget() || unit->getAttackMode()==RETREAT
        || unitRole(unit, {UnitRole::Human, UnitRole::Repair}) != UnitRole::Free) return false;
    if (honestEnemyKnowledgeActive()) {
        if (!defenceOrdersAllowed(unit)) return false;
        return advanceKnownObjective(unit,knownOffensiveObjective(unit,-1,-1,0));
    }
    Coord destination=Coord::Invalid();int best=-1;
    for (int y=0;y<getMap().getSizeY();++y) for (int x=0;x<getMap().getSizeX();++x) {
        if (getMap().getTile(x,y)->isExploredByTeam(getHouse()->getTeamID()) || !unit->canPass(x,y)) continue;
        const int distance=blockDistance(unit->getLocation(),Coord(x,y)).lround();
        if (distance>best) {best=distance;destination=Coord(x,y);}
    }
    if (!destination.isValid()) return false;
    doMove2Pos(unit,destination.x,destination.y,true);
    doSetAttackMode(unit,HUNT);
    traceDecision("campaign_scout",AITelemetry::Record().set("unit",unit->getObjectID())
        .set("x",destination.x).set("y",destination.y));
    return true;
}

bool QuantBot::campaignControlsUnit(const UnitBase* unit) {
    if (!campaignCombatUnit(unit)) return false;
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return false;
    if (!isCampaignEnemy()) {
        // Only an already dispatched helper attacker can scout. Home guards,
        // economy-only support and manual orders keep their existing roles.
        if (campaignPolicyApplies() && !builderOnly()
            && unit->isActive() && unit->isRespondable()
            && unitRole(unit, {UnitRole::Human, UnitRole::Repair}) == UnitRole::Free && unit->getAttackMode()==HUNT
            && !unit->isMoving() && !unit->hasATarget()) {
            if (honestEnemyKnowledgeActive()) {
                const int house=botConfig().force.campaignHelperSingleTarget && campaignEconomySupport()
                    ? campaignHelperTargetHouse(unit) : -1;
                return advanceKnownObjective(unit,knownOffensiveObjective(unit,-1,house,0));
            }
            // CampaignHelperSingleTarget (default off): the house the wave is finishing first.
            const ObjectBase* objective = nullptr;
            if (botConfig().force.campaignHelperSingleTarget && campaignEconomySupport())
                if (const int house = campaignHelperTargetHouse(unit); house >= 0)
                    objective = campaignHelperTargetStructure(unit, house);
            if (!objective) objective = campaignObjective(unit,0);
            if (objective) {
                doAttackObject(unit,objective,true);
                return true;
            }
            return scoutCampaignFront(unit);
        }
        return false;
    }
    if (!campaignWave.members.count(unit->getObjectID()) && !scriptedAssaults.count(unit->getObjectID())) {
        const auto* target = honestEnemyKnowledgeActive() ? observedArmyTarget(unit) : unit->getTarget();
        if (!campaignDefensiveContact(unit,target ? target->getObjectID() : Uint32(NONE_ID))) {holdCampaignUnit(unit);return true;}
        return false; // Defenders retain combat micro.
    }
    if (!unit->isActive() || !unit->isRespondable() || unitRole(unit, {UnitRole::Repair}) != UnitRole::Free) return true;
    // Ordinary combat micro may respond to close threats. Only redirect idle
    // survivors; never override an evasive move or a repair order.
    if (unit->isAGroundUnit() && !unit->hasATarget() && !unit->isMoving()) {
        const auto& members=scriptedAssaults.count(unit->getObjectID()) ? scriptedAssaults : campaignWave.members;
        const auto index=std::distance(members.begin(),members.find(unit->getObjectID()));
        const int group=difficulty>=Difficulty::Hard ? index%2 : 0;
        if (honestEnemyKnowledgeActive()) {
            const auto* objective=group==0 ? defenceContact(campaignWave.front) : nullptr;
            if (!objective) objective=knownOffensiveObjective(unit,-1,-1,group);
            if (group==0) campaignWave.front=objective ? objective->id : Uint32(NONE_ID);
            advanceKnownObjective(unit,objective,true);
            return true;
        }
        const auto* objective = group==0 ? getObject(campaignWave.front) : nullptr;
        if (!objective || objective->getHealth()<=0 || objective->getOwner()->getTeamID()==getHouse()->getTeamID()) {
            objective=campaignObjective(unit,group);
            if (group==0) campaignWave.front=objective ? objective->getObjectID() : NONE_ID;
        }
        if (objective) {
            doSetAttackMode(unit,AREAGUARD);
            doAttackObject(unit,objective,true);
        } else if (!scoutCampaignFront(unit)) doSetAttackMode(unit,HUNT);
    }
    return false;
}
