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

// QuantBot strategies and the test-only play styles (docs/ai-play-styles.md).
//
// Strategies (production): the unit-mix strategy and tempo of QuantBot::strategy, picked once per
// game by QuantBotStrategy::pick from the game seed, the house and the hashed config, and saved.
// The mix is the prior the learned unit mix starts from (QuantBotBuild.cpp), the tempo the wave
// readiness and the smallest wave (QuantBotForce.cpp, QuantBotArmy.cpp).
//
// Play styles (test-only): the behaviours of QuantBot::PlayStyle that no QuantBot Config.ini key
// can express - a style composition, counter-composition and harvester raids. The harness
// (tests/ai/formation-duel.inc) sets QuantBot::playStyle; the game never does, so every real game
// keeps the inert defaults.
//
// Deterministic: scans run in the fixed unit list order, raiders are kept in id order, and only
// integer arithmetic decides.

#include "QuantBotInternal.h"

#include <bitset>
#include <functional>

namespace {

int tiles(Coord a, Coord b) { return blockDistance(a, b).lround(); }

bool lightItem(Uint32 item) {
    return QuantBotBuildPolicy::isLightRaider(item) || item == Unit_Infantry || item == Unit_Soldier
        || item == Unit_Trooper || item == Unit_Troopers
        || (ModManager::instance().isTornieFamilyContentActive()
            && (item == Unit_Troopers5 || item == Unit_Infantry5 || item == Unit_GasInfantry || item == Unit_FlameTrooper));
}

bool launcherItem(Uint32 item) {
    return item == Unit_Launcher || item == Unit_EliteLauncher || item == Unit_Deviator;
}

bool enemyHarvester(const ObjectBase* object) {
    return object && object->isAUnit()
        && isHarvesterLikeUnit(object->getItemID());
}

} // namespace

const QuantBot::PlayStyle& QuantBot::style() const {
    static const PlayStyle inert;
    return autonomousCustomArmy() ? playStyle : inert;
}

bool QuantBot::costlyEconomy() const {
    // Tournament Edition's prices are Dune II's, but its duels start from one Construction Yard and 1,850 credits.
    return currentGame && !currentGame->isCitySimEnabled()
        && (currentGame->objectData.data[Structure_Refinery][getHouse()->getHouseID()].price >= 600
            || ModManager::instance().getMegaDriveHack() == MegaDriveHack::TournamentEdition);
}

int QuantBot::rocketYardLevel() const {
    return costlyEconomy() ? currentGame->objectData.data[Structure_RocketTurret][getHouse()->getHouseID()].upgradeLevel : 2;
}

bool QuantBot::structureObtainable(int item, int tech) const {
    const auto& data = currentGame->objectData.data;
    const int houseID = getHouse()->getHouseID();
    std::bitset<Structure_LastID + 1> seen;
    // The Construction Yard is where a game starts.
    std::function<bool(int)> obtainable = [&](int structure) {
        if (structure == Structure_ConstructionYard) return true;
        if (structure < Structure_FirstID || structure > Structure_LastID || seen[structure]) return false;
        const auto& spec = data[structure][houseID];
        if (!spec.enabled || spec.price <= 0 || spec.builder == ItemID_Invalid || spec.techLevel > tech) return false;
        seen[structure] = true;
        bool ok = obtainable(spec.builder);
        for (int prerequisite = Structure_FirstID; ok && prerequisite <= Structure_LastID; ++prerequisite)
            if (spec.prerequisiteStructuresSet[prerequisite]) ok = obtainable(prerequisite);
        seen[structure] = false;
        return ok;
    };
    return obtainable(item);
}

bool QuantBot::lightWarfareHouse() const {
    return costlyEconomy() && getHouse()->getNumItems(Structure_HeavyFactory) == 0
        && !structureObtainable(Structure_HeavyFactory, getHouse()->getTechLevel());
}

UnitMixPolicy::Slots QuantBot::fieldableMixSlots(int tech) const {
    const bool houseTech = tech < 0;
    if (houseTech) {
        tech = getHouse()->getTechLevel();
        if (fieldableSlotsCached && fieldableSlotsTech == tech) return fieldableSlots;
    }
    const int houseID = getHouse()->getHouseID();
    const auto& data = currentGame->objectData.data;
    auto buildable = [&](Uint32 item) {
        const auto& spec = data[item][houseID];
        if (!spec.enabled || spec.price <= 0 || spec.builder == ItemID_Invalid || spec.techLevel > tech) return false;
        if (!structureObtainable(spec.builder, tech)) return false;
        for (int prerequisite = Structure_FirstID; prerequisite <= Structure_LastID; ++prerequisite)
            if (spec.prerequisiteStructuresSet[prerequisite] && !structureObtainable(prerequisite, tech)) return false;
        return true;
    };
    UnitMixPolicy::Slots slots{};
    for (size_t i = 0; i < slots.size(); ++i)
        for (const Uint32 item : mixSlotItems(i)) slots[i] = slots[i] || buildable(item);
    if (houseTech) {
        fieldableSlots = slots;
        fieldableSlotsTech = tech;
        fieldableSlotsCached = true;
    }
    return slots;
}

int QuantBot::techBand() const {
    const auto slots = fieldableMixSlots();
    int band = getHouse()->getTechLevel();
    while (band > 1 && fieldableMixSlots(band - 1) == slots) --band;
    return band;
}

void QuantBot::pickStrategy() {
    if (currentGame == nullptr || getHouse() == nullptr) return;
    if (strategyPicked) {
        // Research unlocks new slots without rerolling the saved mix or tempo.
        if (currentGame->getGameInitSettings().getGameOptions().researchLab
            && strategyTechLevel != getHouse()->getTechLevel()) resolveStrategyProfile();
        return;
    }
    const int houseID = getHouse()->getHouseID();
    auto buildable = [&](Uint32 item) {
        const auto& spec = currentGame->objectData.data[item][houseID];
        return spec.enabled && spec.price > 0 && spec.builder != ItemID_Invalid
            && spec.techLevel <= getHouse()->getTechLevel();
    };
    const UnitMixPolicy::Slots slots = fieldableMixSlots();
    const bool infantry = buildable(Unit_Soldier) || buildable(Unit_Infantry)
        || buildable(Unit_Trooper) || buildable(Unit_Troopers);
    const bool active = playsStrategy();
    const Uint32 seed = currentGame->getGameInitSettings().getRandomSeed();
    strategy = active ? QuantBotStrategy::pick(botConfig().strategy, seed, houseID,
                                                QuantBotStrategy::eligibleMixes(slots, infantry))
                      : QuantBotStrategy::Choice{};
    // Tuned and Bounded resolve their starting ratios now, once: the house's tuned ratios for the
    // game's tech band (none for the band: the house's top mix, renormalised over the band's slots)
    // or the draw of seed and house, bounded over what the house can produce (saved, 9866/9868).
    strategyPrior = {};
    if (strategy.mix == QuantBotStrategy::Mix::Tuned) {
        const auto& tuned = botConfig().getTunedRatios(houseID, techBand());
        if (*std::max_element(tuned.begin(), tuned.end()) > 0) strategyPrior = QuantBotStrategy::bound(tuned, slots);
    } else if (strategy.mix == QuantBotStrategy::Mix::Bounded) {
        strategyPrior = QuantBotStrategy::randomMix(seed, houseID, slots);
    }
    strategyPicked = true;
    resolveStrategyProfile();
    const std::string start = QuantBotStrategy::ratiosText(startingPrior(slots));
    SDL_Log("QUANTBOT_STRATEGY: house=%d mix=%s tempo=%s mode=%s active=%d start_mix=%s", houseID,
            QuantBotStrategy::name(strategy.mix), QuantBotStrategy::name(strategy.tempo),
            QuantBotStrategy::modeText(botConfig().strategy).c_str(), int(active), start.c_str());
    if (AITelemetry::log().enabled())
        traceDecision("strategy", AITelemetry::Record().set("mix", QuantBotStrategy::name(strategy.mix))
            .set("tempo", QuantBotStrategy::name(strategy.tempo))
            .set("mode", QuantBotStrategy::modeText(botConfig().strategy))
            .set("mix_weights", QuantBotStrategy::weightsText(botConfig().strategy.mixWeights))
            .set("tempo_weights", QuantBotStrategy::weightsText(botConfig().strategy.tempoWeights))
            .set("start_mix", start)
            .set("seed", int64_t(seed)).set("active", active));
}

void QuantBot::resolveStrategyProfile() {
    strategyTechLevel = getHouse()->getTechLevel();
    strategyProfile = QuantBotStrategy::profile(strategy.mix);
    strategyStart = UnitMixPolicy::expandGroups(strategyProfile.prior, fieldableMixSlots());
    if (strategy.mix != QuantBotStrategy::Mix::Tuned && strategy.mix != QuantBotStrategy::Mix::Bounded) return;
    for (size_t i = 0; i < strategyPrior.size(); ++i) strategyStart[i] = strategyPrior[i];
    // No tuned ratios for this house: the configured opening, as Learned.
    strategyProfile.priorBps = *std::max_element(strategyPrior.begin(), strategyPrior.end()) > 0 ? 10000 : 0;
}

const QuantBotStrategy::MixProfile* QuantBot::strategyMix() const {
    if (!strategyPicked || strategy.mix == QuantBotStrategy::Mix::Learned || !playsStrategy()) return nullptr;
    return &strategyProfile;
}

UnitMixPolicy::Weights QuantBot::startingPrior(const UnitMixPolicy::Slots& available) const {
    const auto& ratios = botConfig().getRatios(getHouse()->getHouseID());
    // The configured [Unit Ratios] have one special share: split between the house's specials.
    UnitMixPolicy::GroupWeights group{};
    group[0] = static_cast<int>(ratios.tank*10000);
    group[1] = static_cast<int>(ratios.siegeTank*10000);
    group[2] = static_cast<int>(ratios.launcher*10000);
    group[3] = static_cast<int>(ratios.special*10000);
    group[4] = static_cast<int>(ratios.ornithopter*10000);
    UnitMixPolicy::Slots slots = fieldableMixSlots();
    for (size_t i = 0; i < slots.size(); ++i) slots[i] = slots[i] || available[i];
    const auto configured = UnitMixPolicy::expandGroups(group, slots);
    const bool sharedArsenal = currentGame->isCitySimEnabled()
        && currentGame->getGameInitSettings().getGameOptions().allUnitsForAllHouses;
    const auto shareSpecialPrior = [sharedArsenal](UnitMixPolicy::Weights& prior,
                                                  const UnitMixPolicy::Slots& fieldable) {
        if(!sharedArsenal) return;
        // The tuned house tables predate the shared arsenal. Keep their total
        // special budget, but do not reserve it for the old native special.
        int64_t total = 0;
        for(size_t s = 0; s < UnitMixPolicy::kSpecialSlots; ++s)
            total += prior[UnitMixPolicy::kFirstSpecialSlot + s];
        const auto shares = UnitMixPolicy::splitShare(total, UnitMixPolicy::specials(fieldable));
        for(size_t s = 0; s < UnitMixPolicy::kSpecialSlots; ++s)
            prior[UnitMixPolicy::kFirstSpecialSlot + s] = shares[s];
    };
    // Without the bounds (test style): the 1.0.847 opening over this pass's producible slots.
    if (!style().startBounds) {
        const auto opening = UnitMixPolicy::openingMix(getHouse()->getTechLevel(), configured, available);
        UnitMixPolicy::Weights prior{};
        for (size_t i = 0; i < prior.size(); ++i) prior[i] = opening[i];
        if (const auto* mix = strategyMix())
            prior = QuantBotStrategy::applyPrior(prior, mix->counter ? enemyCounterPrior() : strategyStart, mix->priorBps, available);
        shareSpecialPrior(prior, available);
        return prior;
    }
    // The starting mix is defined over the slots the house can produce in this game (ObjectData,
    // tech level; plus anything producible now) and bounded there: every such slot 2%-50%
    // (docs/ai-play-styles.md, section 8). A pass then plays it over the slots producible at that
    // pass, renormalised - the factories not yet standing do not re-shape it.
    const auto opening = UnitMixPolicy::openingMix(getHouse()->getTechLevel(), configured, slots);
    UnitMixPolicy::Weights prior{};
    for (size_t i = 0; i < prior.size(); ++i) prior[i] = opening[i];
    // A mix strategy replaces this prior with its own starting ratios (or, Counter, with the counter
    // of the remembered enemy army).
    if (const auto* mix = strategyMix())
        prior = QuantBotStrategy::applyPrior(prior, mix->counter ? enemyCounterPrior() : strategyStart, mix->priorBps, slots);
    shareSpecialPrior(prior, slots);
    const auto bounded = QuantBotStrategy::bound(prior, slots);
    UnitMixPolicy::Weights masked{};
    for (size_t i = 0; i < masked.size(); ++i) masked[i] = available[i] ? bounded[i] : 0;
    const auto mix = UnitMixPolicy::normalize(masked);
    for (size_t i = 0; i < prior.size(); ++i) prior[i] = mix[i];
    return prior;
}

const QuantBotStrategy::TempoProfile* QuantBot::strategyTempo() const {
    if (!strategyPicked || strategy.tempo == QuantBotStrategy::Tempo::Base || !playsStrategy()) return nullptr;
    const auto& tempo = QuantBotStrategy::profile(strategy.tempo);
    if (tempo.minutes > 0 && getGameCycleCount() >= Uint32(MILLI2CYCLES(tempo.minutes * 60000))) return nullptr;
    return &tempo;
}

int QuantBot::duelOpeningPlan() const {
    const int plan = botConfig().force.duelOpeningPlan;
    if (!plan || !autonomousCustomArmy()
        || getGameCycleCount() >= Uint32(MILLI2CYCLES(8 * 60000))) return 0;
    const auto& settings = currentGame->getGameInitSettings();
    const bool city = ModManager::instance().isDuneCityContentActive();
    if (!ModManager::instance().isVanillaRules(settings.getModName()) && !city) return 0;
    // The fresh duel screen rejected this opening in Vanilla; only the city
    // production gap justified confirmation. Other plans remain experiment arms.
    if (plan == 2 && !city) return 0;
    if (settings.getInitialSpiceTilePermille() <= 0) return 0;
    size_t controllers = 0;
    bool enemy = false;
    for (const auto& house : settings.getHouseInfoList()) {
        controllers += house.playerInfoList.size();
        if (!house.playerInfoList.empty() && house.team != getHouse()->getTeamID()) enemy = true;
    }
    return controllers == 2 && enemy ? plan : 0;
}

int QuantBot::duelReachableSpiceShare(const StructureBase* yard) const {
    // Geographic ground reachability, ignoring temporary units/buildings.
    // Both occupied controllers share the reachable pool conservatively.
    const int width = currentGameMap->getSizeX(), height = currentGameMap->getSizeY();
    const Coord start = yard->getLocation();
    const auto* knowledge = honestEnemyKnowledgeActive() ? &knownEnemyKnowledge() : nullptr;
    std::vector<unsigned char> seen(width * height, 0);
    std::vector<int> queue;
    queue.reserve(width * height);
    const int first = start.y * width + start.x;
    seen[first] = 1;
    queue.push_back(first);
    int64_t spice = 0;
    for (size_t head = 0; head < queue.size(); ++head) {
        const int x = queue[head] % width, y = queue[head] / width;
        const auto* tile = currentGameMap->getTile(x, y);
        if (!knowledge && tile->hasSpice()) spice += tile->getSpice().lround();
        for (const Coord d : {Coord(-1, 0), Coord(1, 0), Coord(0, -1), Coord(0, 1)}) {
            const int nx = x + d.x, ny = y + d.y;
            if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
            const int next = ny * width + nx;
            if (seen[next] || currentGameMap->getTile(nx, ny)->isMountain()) continue;
            seen[next] = 1;
            queue.push_back(next);
        }
    }
    if (knowledge) {
        const Uint32 now = getGameCycleCount();
        for (const auto& [at, sight] : knowledge->terrain)
            if (sight.spice > 0 && QuantBotKnowledge::recent(sight, now) && seen[at.first * width + at.second])
                spice += sight.spice;
    }
    return int(std::min<int64_t>(spice / 2, std::numeric_limits<int>::max()));
}

bool QuantBot::lightFirstOpening() const {
    if (style().active()) return style().lightFirst;
    if (duelOpeningPlan() == 2) return true;
    const auto* tempo = strategyTempo();
    return tempo && tempo->lightFirst;
}

int QuantBot::minWaveUnits() const {
    const auto& opening = style();
    const bool styled = opening.active();
    const auto* tempo = styled ? nullptr : strategyTempo();
    const int units = styled ? opening.minWaveUnits : tempo ? tempo->minWaveUnits : PlayStyle{}.minWaveUnits;
    return mcvRushFirstWaveActive() ? std::min(units, 3) : units;
}

int QuantBot::minWaveValue() const {
    const auto& opening = style();
    const bool styled = opening.active();
    const auto* tempo = styled ? nullptr : strategyTempo();
    const int value = styled ? opening.minWaveValue : tempo ? tempo->minWaveValue : PlayStyle{}.minWaveValue;
    return mcvRushFirstWaveActive() ? std::min(value, 900) : value;
}

UnitMixPolicy::Weights QuantBot::enemyCounterPrior() const {
    // The remembered enemy ground army by class, plus the hostile wing in sight.
    int64_t light = 0, armour = 0, launchers = 0;
    if (honestEnemyKnowledgeActive()) {
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
            if (!contact.groundFighter || !QuantBotKnowledge::recent(contact, getGameCycleCount())
                || !QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())) continue;
            if (launcherItem(contact.item)) launchers += contact.value;
            else if (lightItem(contact.item)) light += contact.value;
            else armour += contact.value;
        }
    } else {
        for (const auto& [id, sighting] : enemySightings) {
            const auto* unit = dynamic_cast<const UnitBase*>(getObject(id));
            if (!unit) continue;
            const Uint32 item = unit->getItemID();
            if (launcherItem(item)) launchers += sighting.value;
            else if (lightItem(item)) light += sighting.value;
            else armour += sighting.value;
        }
    }
    const int64_t air = int64_t(visibleHostileAircraft())
        * std::max(1, currentGame->objectData.data[Unit_Ornithopter][getHouse()->getHouseID()].price);
    return UnitMixPolicy::expandGroups(QuantBotStrategy::counterPrior(light, armour, launchers, air), fieldableMixSlots());
}

UnitMixPolicy::Mix QuantBot::styledUnitMix(const UnitMixPolicy::Mix& mix, const UnitMixPolicy::Slots& available) const {
    const PlayStyle& s = style();
    UnitMixPolicy::Mix result = mix;
    auto blend = [&](const UnitMixPolicy::Weights& weights, int bps) {
        UnitMixPolicy::Weights masked{};
        for (size_t i = 0; i < masked.size(); ++i) masked[i] = available[i] ? std::max<int64_t>(0, weights[i]) : 0;
        const auto target = UnitMixPolicy::normalize(masked);
        if (*std::max_element(target.begin(), target.end()) == 0) return;
        const int share = std::clamp(bps, 0, 10000);
        UnitMixPolicy::Weights blended{};
        for (size_t i = 0; i < blended.size(); ++i)
            blended[i] = int64_t(result[i]) * (10000 - share) + int64_t(target[i]) * share;
        result = UnitMixPolicy::normalize(blended);
    };
    if (s.mixBps > 0 && (s.mixMinutes <= 0 || getGameCycleCount() < Uint32(MILLI2CYCLES(s.mixMinutes * 60000))))
        blend(UnitMixPolicy::expandGroups(s.mix, fieldableMixSlots()), s.mixBps);
    if (s.counterBps > 0) {
        const auto counter = enemyCounterPrior();
        if (*std::max_element(counter.begin(), counter.end()) > 0) blend(counter, s.counterBps);
    }
    return result;
}

bool QuantBot::duelOpeningRaider(const UnitBase* unit) const {
    if (duelOpeningPlan() != 2 || getGameCycleCount() < Uint32(MILLI2CYCLES(4 * 60000))) return false;
    if (botConfig().force.rushMcvGarrison && mcvRushStart()) return false;
    const auto eligible = [&](const UnitBase* candidate) {
        return candidate && candidate->getOwner() == getHouse() && candidate->getHealth() > 0
            && candidate->isActive() && candidate->isRespondable() && candidate->isAGroundUnit()
            && QuantBotBuildPolicy::isLightRaider(candidate->getItemID())
            && unitRole(candidate, {UnitRole::Human, UnitRole::Repair, UnitRole::BaseDefence,
                                   UnitRole::LiveDefence, UnitRole::Escort}) == UnitRole::Free;
    };
    if (!eligible(unit)) return false;
    // Derive membership from current deterministic state at every caller.
    // The test-style set is runtime-only and must not decide a saved AI policy.
    int earlier = 0;
    for (const auto* candidate : getUnitList())
        if (candidate->getObjectID() < unit->getObjectID() && eligible(candidate) && ++earlier >= 4) return false;
    return true;
}

void QuantBot::updateStyleRaiders() {
    const int wanted = style().raidUnits;
    if (wanted <= 0) { styleRaiders.clear(); return; }
    auto usable = [&](const UnitBase* unit) {
        return unit && unit->getOwner() == getHouse() && unit->getHealth() > 0 && unit->isActive()
            && unit->isRespondable() && unit->isAGroundUnit() && QuantBotBuildPolicy::isLightRaider(unit->getItemID())
            && unitRole(unit, {UnitRole::Human, UnitRole::Repair, UnitRole::BaseDefence, UnitRole::LiveDefence,
                               UnitRole::Escort}) == UnitRole::Free;
    };
    for (auto it = styleRaiders.begin(); it != styleRaiders.end();)
        it = usable(dynamic_cast<const UnitBase*>(getObject(*it))) ? std::next(it) : styleRaiders.erase(it);
    if (int(styleRaiders.size()) >= wanted) return;
    // Top up in object-id order: the unit list order is the same on every peer, ids decide.
    std::vector<Uint32> free;
    for (const auto* unit : getUnitList())
        if (usable(unit) && !styleRaiders.count(unit->getObjectID())) free.push_back(unit->getObjectID());
    std::sort(free.begin(), free.end());
    for (const Uint32 id : free) {
        if (int(styleRaiders.size()) >= wanted) break;
        styleRaiders.insert(id);
    }
}

bool QuantBot::raidWithStyle(const UnitBase* raider) {
    if (honestEnemyKnowledgeActive()) {
        // Idle or HOLD never supplies provenance for a human/Unknown actor.
        if (!defenceOrdersAllowed(raider)) return false;
        const int team = getHouse()->getTeamID();
        const Uint32 now = getGameCycleCount();
        const ObjectBase* current = raider->getTarget();
        if (current && currentlyObserves(current, team) && current->getOwner() && current->getOwner()->getTeamID() != team
            && (enemyHarvester(current) || current->getItemID() == Structure_Refinery)) return true;
        const auto& contacts = knownEnemyKnowledge().contacts;
        const QuantBotKnowledge::Contact* best = nullptr;
        int distance = std::numeric_limits<int>::max();
        const auto economic = [](const auto& c) {
            return QuantBotInternal::harvesterItem(c.item) || c.item == Structure_Refinery;
        };
        const auto gap = [&](const auto& c) {
            return tiles(raider->getLocation(), Coord(std::clamp(raider->getX(), c.location.x, c.location.x + c.size.x - 1),
                                                       std::clamp(raider->getY(), c.location.y, c.location.y + c.size.y - 1)));
        };
        // An accepted bot mission keeps its last legitimate economic goal, never a live lock.
        auto& authority = currentGame->getQuantBotMissionAuthority();
        if (const auto* mission = authority.find(raider->getObjectID()); mission && authority.controls(*currentGame, *raider)) {
            const auto found = contacts.find(mission->target);
            if (found != contacts.end() && economic(found->second) && QuantBotKnowledge::retained(found->second, now)
                && QuantBotKnowledge::hostile(found->second, *currentGame, team)) {
                best = &found->second;
                distance = gap(*best);
            }
        }
        // Nearest remembered enemy harvester; with none, the nearest remembered enemy refinery.
        for (int kind = 0; !best && kind < 2; ++kind)
            for (const auto& [id, c] : contacts) {
                if ((kind == 0 ? !QuantBotInternal::harvesterItem(c.item) : c.item != Structure_Refinery)
                    || !QuantBotKnowledge::retained(c, now) || !QuantBotKnowledge::hostile(c, *currentGame, team)) continue;
                if (const int d = gap(c); d < distance) { best = &c; distance = d; }
            }
        if (!best) return false;
        const ObjectBase* live = getObject(best->id);
        if (live && currentlyObserves(live, team) && raider->canAttack(live)) {
            if (raider->getTarget() == live) return true;
            doAttackObject(raider, live, true);
        } else {
            // Remembered mobile TTL / persistent building memory authorizes a walk to the last
            // known location, not an object order; the walk already under way is kept.
            if (raider->getDestination() == best->location && !raider->hasATarget()) return true;
            doMove2Pos(raider, best->location.x, best->location.y, true);
        }
        if (duelOpeningPlan() == 2) traceDecision("duel_opening_raid", AITelemetry::Record()
            .set("unit", raider->getObjectID()).set("target", best->id).set("target_item", int(best->item))
            .set("distance", distance).set("known_goal", 1));
        ++forceStats.raidOrders;
        return true;
    }
    const int myTeam = getHouse()->getTeamID();
    const bool duelRaid = duelOpeningPlan() == 2;
    const ObjectBase* current = raider->getTarget();
    auto hostile = [&](const ObjectBase* object) {
        return object && object->getOwner() && object->getOwner()->getTeamID() != myTeam
            && object->getHealth() > 0 && object->isActive() && (duelRaid || object->isVisible(myTeam));
    };
    if (hostile(current) && (enemyHarvester(current) || current->getItemID() == Structure_Refinery)) return true;
    // Nearest visible enemy harvester; with none, the nearest enemy refinery.
    const ObjectBase* best = nullptr;
    int bestTiles = std::numeric_limits<int>::max();
    for (const auto* unit : getUnitList())
        if (enemyHarvester(unit) && hostile(unit) && raider->canAttack(unit)) {
            const int distance = tiles(raider->getLocation(), unit->getLocation());
            if (distance < bestTiles) { best = unit; bestTiles = distance; }
        }
    if (!best)
        for (const auto* structure : getStructureList())
            if (structure->getItemID() == Structure_Refinery && hostile(structure) && raider->canAttack(structure)) {
                const int distance = tiles(raider->getLocation(), structure->getClosestPoint(raider->getLocation()));
                if (distance < bestTiles) { best = structure; bestTiles = distance; }
            }
    if (!best) return false;
    doAttackObject(raider, best, true);
    if (duelRaid) traceDecision("duel_opening_raid", AITelemetry::Record()
        .set("unit", raider->getObjectID()).set("target", best->getObjectID())
        .set("target_item", int(best->getItemID())).set("distance", bestTiles));
    ++forceStats.raidOrders;
    return true;
}
