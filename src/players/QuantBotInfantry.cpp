// Infantry squads and infantry production for QuantBot (docs/infantry-squads.md).
//
// Stefan, 2026-11-28: "in the original dune you could build three troopers for a discount" ... "yes and the
// ai should use it if it wants to build these men. also additional infantry and wor should be built if the ai
// needs more capacity similar to factories. also include infantry in the calculation for what to build (same
// performance algorithm)". Three switches, each default off until measured:
//  - SquadOrders: always take an available squad, save its full quote; count genuine air-emergency singles.
//  - InfantryLanes: another Barracks or WOR by the Light/Heavy Factory lane rule
//    (QuantBotBuildPolicy::needsProductionLane).
//  - InfantryInMix: in a city game the Barracks and WOR build to the measured infantry share, not only
//    against observed aircraft.
// Every decision is a match-log line (INFANTRY_MIX, INFANTRY_LANE; the engine logs INFANTRY_ORDER and
// INFANTRY_SQUAD) that tests/ai/run-infantry-squads-real-game.py and tests/ai/activation-events.json read.

#include "QuantBotInternal.h"
#include <players/QuantBotBuildPass.h>
#include <structures/BuilderBase.h>
#include <dunecity/InfantrySquadPolicy.h>

#include <algorithm>

namespace {
/// One INFANTRY_MIX line a house per game minute.
constexpr Uint32 kInfantryMixLogCycles = MILLI2CYCLES(60 * 1000);
/// One INFANTRY_LANE backlog line a house and producer per game minute.
constexpr Uint32 kInfantryLaneLogCycles = MILLI2CYCLES(60 * 1000);
/// "if the ai needs more capacity": the factory lane rule must hold this long, and the deficit must be at least
/// kLaneDeficitOrders orders per existing lane. A lane added on one busy moment sat idle in the first real games
/// (men per 10 minutes 10 -> 10 and 13 -> 7 after the lane): demand, not capacity, was the limit.
constexpr Uint32 kLaneSustainCycles = MILLI2CYCLES(120 * 1000);
constexpr int kLaneDeficitOrders = 3;

size_t laneIndex(Uint32 producer) { return producer == Structure_WOR ? 1 : 0; }
}

const char* QuantBot::squadOrderRefusal(const BuildPass& pass, const BuilderBase* builder, Uint32 item) const {
    const bool squad = DuneCity::InfantrySquad::threeManSquad(item);
    const bool single = item == Unit_Soldier || item == Unit_Trooper;
    if (!squad && !single) return nullptr;
    if (!botConfig().force.squadOrders)
        return squad && !ModManager::instance().isTornieFamilyContentActive() && !currentGame->fieldsSquads()
            ? "squad_orders_off" : nullptr;
    if (single && infantryOrderFor(builder, item) != item && !infantrySingleEmergency(pass, builder, item))
        return "save_for_available_squad";
    return nullptr;
}

Uint32 QuantBot::infantryOrderFor(const BuilderBase* builder, Uint32 single) const {
    if (single != Unit_Soldier && single != Unit_Trooper) return single;
    if (!botConfig().force.squadOrders) return single;
    const Uint32 squad = DuneCity::InfantrySquad::squadOf(single);
    return squad != ItemID_Invalid && campaignAvailableToBuild(builder, squad) ? squad : single;
}

bool QuantBot::infantrySingleEmergency(const BuildPass& pass, const BuilderBase* builder, Uint32 single) const {
    if (single != Unit_Trooper || !botConfig().force.squadOrders
        || pass.hostileAircraft <= 0 || !pass.airEngaged) return false;
    const Uint32 squad = infantryOrderFor(builder, single);
    if (squad == single) return false;
    const int64_t money = int64_t(pass.money) - (pass.citySimEnabled ? pass.cityWorkingReserve : 0);
    const int singlePrice = purchasePrice(builder, single);
    const int squadPrice = purchasePrice(builder, squad);
    if (money < singlePrice || money >= squadPrice) return false;
    // The planner's income is a whole horizon, not credits per minute. An observed wing may use a
    // single only while aircraft are over our territory and that forecast cannot fund the squad in three seconds.
    const int64_t incoming = int64_t(std::max(0, pass.forecastNetIncome)) * 3
        / (60 * QuantBotSpendingPolicy::horizonMinutes);
    return money + incoming < squadPrice;
}

void QuantBot::planInfantrySquadSavings(BuildPass& pass) {
    pass.infantrySquadCashReserve = 0;
    pass.infantrySquadSavingsItem = NONE_ID;
    if (!botConfig().force.squadOrders || getHouse()->isGroundUnitLimitReached()) return;
    const int houseID = getHouse()->getHouseID();
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || !structure->isActive() || structure->getHealth() <= 0) continue;
        const Uint32 type = structure->getItemID();
        if (type != Structure_Barracks && type != Structure_WOR && type != Structure_Worfinery) continue;
        const auto* builder = static_cast<const BuilderBase*>(structure);
        if (builder->isUpgrading() || builder->getProductionQueueSize() > 0) continue;
        const Uint32 single = type == Structure_Barracks ? Unit_Soldier : Unit_Trooper;
        const Uint32 squad = infantryOrderFor(builder, single);
        if (squad == single || !campaignAvailableToBuild(builder, single)) continue;
        const int value = currentGame->objectData.data[single][houseID].price;
        const bool share = (!pass.citySimEnabled || cityInfantryShare() || pass.cityAntiAirInfantryDemand)
            && ((!pass.citySimEnabled && pass.infantryCount < 3) || infantryQuotaAdmits(pass, value, single));
        const bool support = single == Unit_Trooper && pass.trooperSupport && pass.trooperCount < pass.trooperTarget;
        if ((!share && !support) || int64_t(pass.militaryValue) + value > pass.lightBudget
            || (openingWorkersNeeded(pass) && pass.hostileAircraft == 0)
            || infantrySingleEmergency(pass, builder, single) || !infantryCapAdmits(builder, squad)) continue;
        const int price = purchasePrice(builder, squad);
        if (price > 0 && (pass.infantrySquadCashReserve == 0 || price < pass.infantrySquadCashReserve)) {
            pass.infantrySquadCashReserve = price;
            pass.infantrySquadSavingsItem = squad;
        }
    }
}

void QuantBot::logInfantryMix(const BuildPass& pass, int bps, bool learning, int64_t reward, int64_t loss,
                              int64_t score, bool troopers) {
    if (infantryMixOpeningBps_ < 0) infantryMixOpeningBps_ = bps;
    const Uint32 now = currentGame->getGameCycleCount();
    if (infantryMixLogged_ && now < infantryMixLogCycle_ + kInfantryMixLogCycles) return;
    infantryMixLogged_ = true;
    infantryMixLogCycle_ = now;
    // on_share: the infantry the house has reaches at least half of the share the mix gives it.
    const bool onShare = bps >= 200 && int64_t(pass.infantryValue) * 20000 >= int64_t(pass.militaryValue) * bps;
    SDL_Log("INFANTRY_MIX: house=%d share_bps=%d opening_bps=%d learning=%d reward_milli=%lld loss_milli=%lld score=%lld type=%s infantry_value=%d military_value=%d on_share=%d cycle=%u",
        getHouse()->getHouseID(), bps, infantryMixOpeningBps_, learning ? 1 : 0, static_cast<long long>(reward),
        static_cast<long long>(loss), static_cast<long long>(score), troopers ? "trooper" : "soldier",
        pass.infantryValue, pass.militaryValue, onShare ? 1 : 0, now);
}

Uint32 QuantBot::infantryLaneProducer() const {
    const int houseID = getHouse()->getHouseID();
    const auto& trooper = currentGame->objectData.data[Unit_Trooper][houseID];
    // The Troopers are the infantry the house buys once it can field them (planUnitMix scores them).
    const bool troopers = trooper.enabled && trooper.price > 0 && trooper.techLevel <= getHouse()->getTechLevel()
        && getHouse()->getNumItems(Structure_WOR) > 0;
    return troopers ? Structure_WOR : Structure_Barracks;
}

bool QuantBot::infantryLaneBacklog(BuildPass& pass, Uint32& producer) {
    producer = infantryLaneProducer();
    if (!botConfig().force.infantryLanes || ModManager::instance().isTornieFamilyContentActive()
        || getHouse()->isGroundUnitLimitReached()) return false;
    // The infantry share's value of the army the house is funding, as the vehicle lanes compare the
    // funded mix with what is fielded and queued (planYardLanes).
    const int64_t army = std::max<int64_t>(pass.militaryValue, int64_t(pass.vehiclePlanValue) + pass.infantryValue);
    // InfantryCap: no backlog (and no extra Barracks/WOR) for infantry the cap would refuse.
    const int deficit = int(std::min<int64_t>(std::max<int64_t>(0, army * pass.infantryPercent / 100 - pass.infantryValue),
                                              infantryCapRoom()));
    int busy = 0;
    for (const StructureBase* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getItemID() != int(producer)) continue;
        if (static_cast<const BuilderBase*>(structure)->getProductionQueueSize() > 0) ++busy;
    }
    const int houseID = getHouse()->getHouseID();
    const int actual = getHouse()->getNumItems(producer);
    const auto& data = currentGame->objectData.data;
    const Uint32 single = producer == Structure_WOR ? Unit_Trooper : Unit_Soldier;
    const Uint32 squad = DuneCity::InfantrySquad::squadOf(single);
    const int orderValue = botConfig().force.squadOrders && data[squad][houseID].enabled
        ? data[squad][houseID].price : data[single][houseID].price;
    // Production has a short empty-queue gap between delivery and the AI's next order. Sustain the
    // funded demand, not uninterrupted queue occupancy; still require busy lanes when expanding.
    const bool demand = QuantBotBuildPolicy::needsProductionLane(actual, pass.itemCount[producer], actual, deficit,
        pass.money, pass.economyReserve, data[producer][houseID].price)
        && int64_t(deficit) >= int64_t(kLaneDeficitOrders) * actual * std::max(1, orderValue);
    const Uint32 now = currentGame->getGameCycleCount();
    auto& since = infantryLaneRuleSince_[laneIndex(producer)];
    if (!demand) since = 0;
    else if (since == 0) since = std::max<Uint32>(1, now);
    const bool backlog = demand && busy * 4 >= actual * 3 && now >= since + kLaneSustainCycles;
    auto& stateLogged = infantryLaneStateLogCycle_[laneIndex(producer)];
    if (stateLogged == 0 || now >= stateLogged + kInfantryLaneLogCycles) {
        stateLogged = std::max<Uint32>(1, now);
        const int64_t required = std::max<int64_t>(data[producer][houseID].price,
            int64_t(kLaneDeficitOrders) * actual * std::max(1, orderValue));
        const char* reason = actual == 0 ? "no_producer"
            : pass.itemCount[producer] != actual ? "pending_producer"
            : deficit < required ? "below_demand_threshold"
            : int64_t(pass.money) < int64_t(pass.economyReserve) + data[producer][houseID].price + 1000 ? "cash_reserve"
            : !busy ? "idle_producer" : !backlog ? "sustaining_demand" : "ready";
        SDL_Log("INFANTRY_LANE: event=state house=%d producer=%u have=%d busy=%d deficit=%d required_deficit=%lld price=%d credits=%d reserve=%d share_bps=%d sustain_cycles=%u reason=%s cycle=%u",
            houseID, producer, actual, busy, deficit, static_cast<long long>(required),
            data[producer][houseID].price, pass.money, pass.economyReserve, pass.infantryPercent * 100,
            since == 0 ? 0 : now - since, reason, now);
    }
    auto& logged = infantryLaneLogCycle_[laneIndex(producer)];
    if (backlog && (logged == 0 || now >= logged + kInfantryLaneLogCycles)) {
        logged = std::max<Uint32>(1, now);
        SDL_Log("INFANTRY_LANE: event=backlog house=%d producer=%u have=%d busy=%d deficit=%d credits=%d cycle=%u",
            houseID, producer, actual, busy, deficit, pass.money, now);
    }
    return backlog;
}

void QuantBot::noteInfantryLaneOrdered(Uint32 producer) {
    const size_t lane = laneIndex(producer);
    ++infantryLaneOrdered_[lane];
    SDL_Log("INFANTRY_LANE: event=ordered house=%d producer=%u have=%d cycle=%u", getHouse()->getHouseID(),
        producer, getHouse()->getNumItems(producer), currentGame->getGameCycleCount());
}

void QuantBot::updateInfantryLanes() {
    // A lane ordered by the rule stands once the house has more of that producer than before the order.
    for (const Uint32 producer : {Structure_Barracks, Structure_WOR}) {
        const size_t lane = laneIndex(producer);
        const int have = getHouse()->getNumItems(producer);
        if (infantryLaneOrdered_[lane] > 0 && have > infantryLaneSeen_[lane]) {
            --infantryLaneOrdered_[lane];
            SDL_Log("INFANTRY_LANE: event=standing house=%d producer=%u count=%d cycle=%u", getHouse()->getHouseID(),
                producer, have, currentGame->getGameCycleCount());
        }
        infantryLaneSeen_[lane] = have;
    }
}

bool QuantBot::cityInfantryShare() const {
    return botConfig().force.infantryInMix && !ModManager::instance().isTornieFamilyContentActive();
}

int QuantBot::infantryDemandValue(Uint32 item, int value) const {
    // The choice is unconditional. Test demand as the single the AI wanted, but reserve/pay the
    // entire squad quote; a quota or value ceiling may not turn that purchase back into a single.
    if (!botConfig().force.squadOrders
        || !DuneCity::InfantrySquad::threeManSquad(item)) return value;
    const Uint32 single = item == Unit_Infantry ? Unit_Soldier : Unit_Trooper;
    return currentGame->objectData.data[single][getHouse()->getHouseID()].price;
}

Uint32 QuantBot::infantryFirstProducer(BuildPass& pass, const BuilderBase* yard) const {
    const bool frontProducer = pass.citySimEnabled && zoneFrontTrooperDemand_ > 0
        && pass.itemCount[Structure_WOR] == 0;
    if (!frontProducer && (!cityInfantryShare() || pass.infantryPercent < 2
        || pass.itemCount[Structure_Barracks] + pass.itemCount[Structure_WOR] > 0)) return NONE_ID;
    const int houseID = getHouse()->getHouseID();
    for (const Uint32 producer : {Structure_WOR, Structure_Barracks}) {
        if (pass.itemCount[producer] > 0) continue;
        if (!campaignAvailableToBuild(yard, producer)) continue;
        const int price = currentGame->objectData.data[producer][houseID].price;
        // pass.money is already net of strategic/economy reservations. Keep the city's working
        // cash once, rather than adding those reservations again and starving the first Barracks.
        if (int64_t(pass.money) < int64_t(pass.cityWorkingReserve) + price) return NONE_ID;
        if (frontProducer)
            SDL_Log("ZONE_GARRISON: event=front_producer house=%d producer=%u deficit=%d credits=%d cycle=%u",
                houseID, producer, zoneFrontTrooperDemand_, pass.money, currentGame->getGameCycleCount());
        return producer;
    }
    return NONE_ID;
}
