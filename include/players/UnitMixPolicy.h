#ifndef UNIT_MIX_POLICY_H
#define UNIT_MIX_POLICY_H
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
namespace UnitMixPolicy {
// The unit-mix slots: tank, siege tank, launcher, the three specials (Devastator, Sonic Tank,
// Deviator, each its own slot since SAVEGAMEVERSION 9868), ornithopter, trike, raider trike, quad.
constexpr size_t kSlots = 10;
constexpr size_t kFirstSpecialSlot = 3, kSpecialSlots = 3, kOrnithopterSlot = 6, kFirstLightSlot = 7, kQuadSlot = 9;
using Weights = std::array<int64_t, kSlots>;
using Mix = std::array<int, kSlots>;
using Slots = std::array<bool, kSlots>;
// The group form (the 8-slot layout before 9868): tank, siege tank, launcher, special (one share
// for all three specials), ornithopter, trike, raider trike, quad. The configured [Unit Ratios],
// the presets, the counter prior and the test play-style mix are written in it; expandGroups()
// splits the special share between the specials a house can build.
constexpr size_t kGroupSlots = 8;
using GroupWeights = std::array<int64_t, kGroupSlots>;
/// The group-form slot of mix slot \a slot.
constexpr size_t groupOf(size_t slot) {
    return slot < kFirstSpecialSlot ? slot : slot < kOrnithopterSlot ? 3 : slot - (kSpecialSlots - 1);
}
// Full-match evidence is authoritative in House's saved combat counters.
// Keep the former window's serialized layout so existing saves can be read;
// update replaces even a loaded decayed window with the complete match totals.
// The layout stays the eight group slots (the specials summed into one) after the
// specials got their own slots (9868): what is loaded is replaced before it is read.
struct PerformanceHistory {
    uint32_t sampled=0;
    bool initialized=false;
    Weights previousReward{},previousLoss{},reward{},loss{};
    void update(uint32_t cycle,const Weights& totals,const Weights& losses) {
        reward=totals; loss=losses;
        previousReward=totals; previousLoss=losses; sampled=cycle; initialized=true;
    }
    template<class Stream> void save(Stream& stream) const {
        stream.writeUint32(sampled); stream.writeBool(initialized);
        for (const auto* values:{&previousReward,&previousLoss,&reward,&loss}) {
            GroupWeights group{};
            for (size_t i=0; i<kSlots; ++i) group[groupOf(i)] += (*values)[i];
            for (const auto value:group) stream.writeSint64(value);
        }
    }
    /// The special group's values go to the first special slot.
    template<class Stream> void load(Stream& stream) {
        sampled=stream.readUint32(); initialized=stream.readBool();
        for (auto* values:{&previousReward,&previousLoss,&reward,&loss}) {
            *values = {};
            for (size_t g=0; g<kGroupSlots; ++g) {
                const int64_t value=stream.readSint64();
                (*values)[g < kFirstSpecialSlot ? g : g == 3 ? kFirstSpecialSlot : g + kSpecialSlots - 1] = value;
            }
        }
    }
};
inline int64_t performanceScore(int64_t damage, int64_t lostValue, int priorPrice) {
    return std::max<int64_t>(0, damage) * 1000000
        / std::max<int64_t>(1, std::max<int64_t>(0, lostValue) + std::max(1, priorPrice));
}
// (score*evidence + prior*uncertainty) / (evidence+uncertainty), the evidence-weighted
// blend of a measured score with the prior. Lifetime evidence in milli units can make the
// products exceed 64 bits; both weights are then halved together until the sum fits, which
// keeps their ratio. Whenever the sum already fits the result is exactly the plain formula.
// evidence >= 0, uncertainty >= 1.
inline int64_t blendWithPrior(int64_t score, int64_t evidence, int64_t prior, int64_t uncertainty) {
    constexpr int64_t kMax = std::numeric_limits<int64_t>::max();
    const int64_t a = score < 0 ? -score : score;
    const int64_t b = prior < 0 ? -prior : prior;
    auto fits = [&] {
        if (evidence > kMax - uncertainty) return false;
        if (evidence != 0 && a > kMax / evidence) return false;
        if (b > kMax / uncertainty) return false;
        return a * evidence <= kMax - b * uncertainty;
    };
    while (!fits()) {
        evidence >>= 1;
        uncertainty = std::max<int64_t>(1, uncertainty >> 1);
    }
    return (score*evidence + prior*uncertainty)/(evidence+uncertainty);
}
// Keep a fading trial prior for each available type, rather than starving
// an untested type when other types already have combat results.
inline Weights exploredScores(const Weights& scores, const Weights& rewards,
        const Weights& losses, const Weights& prices, const Slots& available) {
    int64_t prior = 0, count = 0;
    for (size_t i=0; i<kSlots; ++i) if (available[i] && scores[i]>0) { prior+=scores[i]; ++count; }
    prior = count ? prior/count : 1000000;
    Weights result{};
    for (size_t i=0; i<kSlots; ++i) if (available[i]) {
        const int64_t evidence = std::max<int64_t>(0,rewards[i]) + std::max<int64_t>(0,losses[i]);
        const int64_t uncertainty = std::max<int64_t>(1,prices[i])*4;
        result[i] = blendWithPrior(scores[i], evidence, prior, uncertainty);
    }
    return result;
}
inline Mix normalize(const Weights& weights) {
    int64_t total = 0;
    for (auto weight : weights) total += std::max<int64_t>(0, weight);
    Mix result{};
    if (total == 0) return result;
    int assigned = 0;
    for (size_t i=0; i<result.size(); ++i) {
        result[i] = static_cast<int>(std::max<int64_t>(0, weights[i]) * 10000 / total);
        assigned += result[i];
    }
    *std::max_element(result.begin(), result.end()) += 10000-assigned;
    return result;
}
// Integer square root keeps the 1.5 exponent identical on every platform.
inline uint64_t integerSqrt(uint64_t value) {
    uint64_t result=0, bit=uint64_t(1)<<62;
    while (bit>value) bit>>=2;
    while (bit) {
        if (value>=result+bit) { value-=result+bit; result=(result>>1)+bit; }
        else result>>=1;
        bit>>=2;
    }
    return result;
}
inline Weights sharpenScores(const Weights& scores) {
    // Normalise first to bound products even for a loss-free veteran type.
    const auto shares=normalize(scores);
    Weights weights{};
    for (size_t i=0;i<weights.size();++i)
        weights[i]=int64_t(shares[i])*integerSqrt(uint64_t(shares[i])*1000000);
    return weights;
}
// Opening light support shrinks as heavier technology becomes available.
inline int openingLightShare(int tech) {
    return tech >= 7 ? 400 : tech >= 5 ? 800 : tech >= 4 ? 1500 : 3000;
}
inline Mix openingMix(int tech, const Weights& configured, const Slots& available) {
    Weights heavy{}, light{};
    for (size_t i=0; i<kSlots; ++i) if (available[i]) {
        if (i < kFirstLightSlot) heavy[i] = std::max<int64_t>(0, configured[i]);
        else light[i] = i == kQuadSlot ? 2 : 1; // Prefer quads within the small support share.
    }
    // A zero configured ratio must not stall the only available production type.
    if (*std::max_element(heavy.begin(), heavy.end()) == 0)
        for (size_t i=0; i<kFirstLightSlot; ++i) if (available[i]) heavy[i] = 1;
    const Mix heavyMix = normalize(heavy), lightMix = normalize(light);
    const bool hasHeavy = *std::max_element(heavyMix.begin(), heavyMix.end()) > 0;
    const bool hasLight = *std::max_element(lightMix.begin(), lightMix.end()) > 0;
    const int lightBps = !hasLight ? 0 : !hasHeavy ? 10000 : openingLightShare(tech);
    Mix result{};
    auto distribute = [&](const Mix& shares, int budget) {
        if (budget == 0 || *std::max_element(shares.begin(), shares.end()) == 0) return;
        int assigned = 0;
        for (size_t i=0; i<kSlots; ++i) {
            const int amount = shares[i]*budget/10000;
            result[i] += amount;
            assigned += amount;
        }
        result[std::max_element(shares.begin(), shares.end())-shares.begin()] += budget-assigned;
    };
    distribute(heavyMix,10000-lightBps);
    distribute(lightMix,lightBps);
    return result;
}
// The opening mix is a prior. Its influence fades as the value of units lost
// in combat grows relative to the army currently fielded. This gives early
// games a stable composition and lets a battle-tested army follow results.
inline int evidenceConfidenceBps(int64_t lostValue, int64_t armyValue) {
    const int64_t evidence = std::max<int64_t>(0, lostValue);
    const int64_t prior = std::max<int64_t>(1, armyValue);
    return static_cast<int>(evidence * 10000 / (evidence + prior));
}
inline Mix blendByEvidence(const Mix& baseline, const Mix& performance,
                           int64_t lostValue, int64_t armyValue) {
    const int confidence = evidenceConfidenceBps(lostValue, armyValue);
    Weights blend{};
    for (size_t i=0; i<blend.size(); ++i)
        blend[i] = int64_t(baseline[i]) * (10000-confidence)
                 + int64_t(performance[i]) * confidence;
    return normalize(blend);
}
inline Mix allocate(const Weights& scores, const Weights& defaults, bool learning,
                    int64_t lostValue = 0, int64_t armyValue = 0) {
    const Mix baseline = normalize(defaults);
    Mix result = normalize(sharpenScores(scores));
    if (!learning || *std::max_element(result.begin(), result.end()) == 0) return baseline;
    result = blendByEvidence(baseline, result, lostValue, armyValue);
    auto cap = [&](size_t index, int limit) {
        if (result[index] <= limit) return;
        Weights others{};
        for (size_t i=0; i<others.size(); ++i) if (i != index) others[i] = result[i];
        Mix shares = normalize(others);
        if (*std::max_element(shares.begin(), shares.end()) == 0) {
            for (size_t i=0; i<others.size(); ++i) if (i != index) others[i] = baseline[i];
            shares = normalize(others);
        }
        if (*std::max_element(shares.begin(), shares.end()) == 0) return;
        int assigned = limit;
        for (size_t i=0; i<result.size(); ++i) if (i != index) {
            result[i] = shares[i] * (10000-limit) / 10000;
            assigned += result[i];
        }
        result[index] = limit;
        const auto recipient = std::max_element(shares.begin(), shares.end()) - shares.begin();
        result[recipient] += 10000-assigned;
    };
    for (size_t i=0; i<result.size(); ++i) cap(i,8000);
    return result;
}
/// The infantry share of the army's value. Stefan, 2026-11-26: "why do troopers have a fixed 10% ratio
/// ?? i never asked for that", then "i want it on - i never wanted a 10% rule for troopers". It was a
/// fixed quota per difficulty (18/15/12/10%, DuneCity 1.0.529); now infantry is one more slot of the
/// mix: its score blended with the mean slot score as exploredScores blends a little tested type,
/// then sharpened (share^1.5, sharpenScores) and normalised with the slots' \a slotScores (the
/// starting mix's weights before the mix learns). Capped like a slot (allocate: 8000). 0 when no slot
/// and no infantry has a score.
constexpr int kMeasuredInfantryCapBps = 8000;
struct InfantryChannelInput {
    bool available = false;
    int64_t score = 0;
    int64_t evidence = 0;
    int64_t priceMilli = 1;
};
struct InfantryShares {
    int trooperBps = 0;
    int soldierBps = 0;
    int64_t trooperScore = 0;
    int64_t soldierScore = 0;
};
inline InfantryShares rawInfantryShares(const Weights& slotScores, const Slots& available,
                                        const InfantryChannelInput& trooperIn,
                                        const InfantryChannelInput& soldierIn) {
    InfantryShares out{};
    if (!trooperIn.available && !soldierIn.available) return out;
    int64_t prior = 0, count = 0;
    for (size_t i = 0; i < kSlots; ++i) if (available[i] && slotScores[i] > 0) { prior += slotScores[i]; ++count; }
    prior = count ? prior / count : 1000000;
    auto explored = [&](const InfantryChannelInput& in) -> int64_t {
        if (!in.available) return 0;
        return std::max<int64_t>(0, blendWithPrior(in.score, std::max<int64_t>(0, in.evidence),
                                                   prior, std::max<int64_t>(1, in.priceMilli) * 4));
    };
    out.trooperScore = explored(trooperIn);
    out.soldierScore = explored(soldierIn);
    std::array<int64_t, kSlots + 2> all{};
    for (size_t i = 0; i < kSlots; ++i) all[i] = available[i] ? std::max<int64_t>(0, slotScores[i]) : 0;
    all[kSlots] = out.trooperScore;
    all[kSlots + 1] = out.soldierScore;
    int64_t total = 0;
    for (const int64_t value : all) total += value;
    if (total == 0) return out;
    int64_t sharpened = 0, ownTrooper = 0, ownSoldier = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        const int64_t share = all[i] * 10000 / total;
        const int64_t weight = share * int64_t(integerSqrt(uint64_t(share) * 1000000));
        sharpened += weight;
        if (i == kSlots) ownTrooper = weight;
        else if (i == kSlots + 1) ownSoldier = weight;
    }
    if (sharpened == 0) return out;
    int trooperBps = trooperIn.available ? static_cast<int>(ownTrooper * 10000 / sharpened) : 0;
    int soldierBps = soldierIn.available ? static_cast<int>(ownSoldier * 10000 / sharpened) : 0;
    if (trooperBps + soldierBps > kMeasuredInfantryCapBps) {
        const int64_t sum = int64_t(trooperBps) + soldierBps;
        const int scaledTrooper = static_cast<int>(int64_t(trooperBps) * kMeasuredInfantryCapBps / sum);
        const int scaledSoldier = static_cast<int>(int64_t(soldierBps) * kMeasuredInfantryCapBps / sum);
        const int rem = kMeasuredInfantryCapBps - scaledTrooper - scaledSoldier;
        trooperBps = scaledTrooper;
        soldierBps = scaledSoldier;
        if (rem > 0) {
            if (trooperBps >= soldierBps && trooperIn.available) trooperBps += rem;
            else if (soldierIn.available) soldierBps += rem;
            else trooperBps += rem;
        }
    }
    out.trooperBps = std::min(kMeasuredInfantryCapBps, trooperBps);
    out.soldierBps = std::min(kMeasuredInfantryCapBps, soldierBps);
    return out;
}
/// Separate WOR (Trooper) and Barracks (Soldier) infantry shares against the vehicle slots,
/// using the same evidence-weighted ramp-up (\a blendByEvidence) as UnitMixPolicy::allocate()
/// across every mod.
inline InfantryShares measuredInfantryShares(const Weights& slotScores, const Weights& defaults,
                                             const Slots& available,
                                             const InfantryChannelInput& trooperIn,
                                             const InfantryChannelInput& soldierIn,
                                             bool learning,
                                             int64_t totalLostValue = 0, int64_t armyValue = 0) {
    InfantryChannelInput openingTrooper = trooperIn;
    openingTrooper.score = 0; openingTrooper.evidence = 0;
    InfantryChannelInput openingSoldier = soldierIn;
    openingSoldier.score = 0; openingSoldier.evidence = 0;
    const InfantryShares opening = rawInfantryShares(defaults, available, openingTrooper, openingSoldier);
    if (!learning) {
        InfantryShares out = opening;
        out.trooperScore = trooperIn.available ? std::max<int64_t>(0, trooperIn.score) : 0;
        out.soldierScore = soldierIn.available ? std::max<int64_t>(0, soldierIn.score) : 0;
        return out;
    }
    const InfantryShares measured = rawInfantryShares(slotScores, available, trooperIn, soldierIn);
    const int confidence = evidenceConfidenceBps(totalLostValue, armyValue);
    InfantryShares out = measured;
    out.trooperBps = static_cast<int>((int64_t(opening.trooperBps) * (10000 - confidence)
                                       + int64_t(measured.trooperBps) * confidence + 5000) / 10000);
    out.soldierBps = static_cast<int>((int64_t(opening.soldierBps) * (10000 - confidence)
                                       + int64_t(measured.soldierBps) * confidence + 5000) / 10000);
    if (out.trooperBps + out.soldierBps > kMeasuredInfantryCapBps) {
        const int excess = out.trooperBps + out.soldierBps - kMeasuredInfantryCapBps;
        if (out.trooperBps >= out.soldierBps) out.trooperBps -= excess;
        else out.soldierBps -= excess;
    }
    return out;
}
inline int measuredInfantryBps(const Weights& slotScores, const Slots& available, int64_t trooperScore,
                               int64_t trooperEvidence, int64_t trooperPriceMilli) {
    return rawInfantryShares(slotScores, available,
                             {true, trooperScore, trooperEvidence, trooperPriceMilli}, {}).trooperBps;
}
/// The infantry quota in per cent from measuredInfantryBps, rounded. Like a slot it can reach 0; the
/// mean-score prior (blendWithPrior) keeps an infantry type with little evidence from vanishing.
constexpr int measuredInfantryPercent(int bps) { return std::max(0, (bps + 50) / 100); }

/// Minimum mobile AA value share while visible hostile aircraft justify it.
/// This role budget is a tactical heuristic, not an optimal battle ratio.
constexpr int kMobileAntiAirFloorBps = 2000;

/// Raise one entry to a floor, funding it from the other entries in proportion
/// to their current share. Deterministic, order-independent and total-preserving
/// (the mix still sums to 10000). Existing upper caps are unaffected: the
/// floored entry only rises towards the floor and every other entry only falls.
inline Mix applyFloor(const Mix& mix, size_t index, int floorBps) {
    if(index >= mix.size() || floorBps <= 0 || mix[index] >= floorBps) return mix;
    int othersTotal = 0;
    for(size_t i = 0; i < mix.size(); ++i) if(i != index) othersTotal += std::max(0, mix[i]);
    if(othersTotal <= 0) return mix;        // Nothing to redistribute from.
    Mix result = mix;
    const int shortfall = floorBps - mix[index];
    result[index] = floorBps;
    int taken = 0;
    for(size_t i = 0; i < result.size(); ++i) {
        if(i == index) continue;
        const int cut = static_cast<int>(int64_t(shortfall) * std::max(0, mix[i]) / othersTotal);
        result[i] -= cut;
        taken += cut;
    }
    // Integer division leaves at most one basis point per other entry. Hand the
    // remainder to the largest remaining share, lowest index breaking ties, so
    // every peer computes the identical mix.
    for(int remaining = shortfall - taken; remaining > 0; --remaining) {
        size_t best = index;
        int bestShare = 0;
        for(size_t i = 0; i < result.size(); ++i)
            if(i != index && result[i] > bestShare) { bestShare = result[i]; best = i; }
        if(best == index) { result[index] -= remaining; break; }
        --result[best];
    }
    return result;
}

inline int64_t deficit(int targetBps, int armyValue, int currentCount, int price) {
    return int64_t(targetBps) * std::max(0, armyValue)
        - int64_t(std::max(0, currentCount)) * std::max(0, price) * 10000;
}
// Pick one indivisible unit against the army that exists (including committed
// queues), never cash or a future military-value cap. Only types at or below
// their existing share compete by post-order error. A missing heavy supplier
// must not turn its deficit into more already-overweight cheap units. Empty or
// exactly balanced armies may take one indivisible step and then rebalance.
inline size_t nextExistingSlot(const Mix& target, const Weights& current,
                              const Weights& prices, const Slots& available) {
    int64_t total = 0;
    for (const auto value : current) total += std::max<int64_t>(0, value);
    size_t selected = kSlots;
    int64_t bestError = INT64_MAX, bestDeficit = INT64_MIN;
    for (size_t i = 0; i < kSlots; ++i) {
        if (!available[i] || target[i] <= 0 || prices[i] <= 0) continue;
        const int64_t deficit = int64_t(target[i]) * total - current[i] * 10000;
        if (total > 0 && deficit < 0) continue;
        const int64_t after = total + prices[i];
        int64_t error = 0;
        for (size_t j = 0; j < kSlots; ++j) {
            const int64_t actual = (std::max<int64_t>(0, current[j]) + (i == j ? prices[i] : 0)) * 10000 / after;
            error += actual > target[j] ? actual - target[j] : target[j] - actual;
        }
        if (error < bestError || (error == bestError && deficit > bestDeficit)) {
            selected = i; bestError = error; bestDeficit = deficit;
        }
    }
    return selected;
}
// The share of a group (the special slot: Devastator, Sonic Tank, Deviator) split between its
// \a buildable members: equal parts, the rounding remainder to the lowest buildable members, 0 for
// the others. A house that can build several specials divides the share; none gets all of it.
template<class T, size_t N>
std::array<T, N> splitShare(T bps, const std::array<bool, N>& buildable) {
    std::array<T, N> result{};
    T count = 0;
    for (const bool b : buildable) count += b ? 1 : 0;
    if (count == 0 || bps <= 0) return result;
    T remainder = bps % count;
    for (size_t i = 0; i < N; ++i) if (buildable[i]) {
        result[i] = bps / count + (remainder > 0 ? 1 : 0);
        if (remainder > 0) --remainder;
    }
    return result;
}
/// The specials among the \a fieldable mix slots (Devastator, Sonic Tank, Deviator).
inline std::array<bool, kSpecialSlots> specials(const Slots& fieldable) {
    return {fieldable[kFirstSpecialSlot], fieldable[kFirstSpecialSlot + 1], fieldable[kFirstSpecialSlot + 2]};
}
/// \a group in the mix slots: the special share split between the \a fieldable specials
/// (splitShare; none fieldable: dropped), every other slot as it is.
inline Weights expandGroups(const GroupWeights& group, const Slots& fieldable) {
    Weights result{};
    for (size_t i = 0; i < kSlots; ++i)
        if (i < kFirstSpecialSlot || i >= kOrnithopterSlot) result[i] = group[groupOf(i)];
    const auto shares = splitShare<int64_t>(std::max<int64_t>(0, group[3]), specials(fieldable));
    for (size_t s = 0; s < kSpecialSlots; ++s) result[kFirstSpecialSlot + s] = shares[s];
    return result;
}
/// The group-form slots of \a slots (the special group: any special).
inline std::array<bool, kGroupSlots> groupSlots(const Slots& slots) {
    std::array<bool, kGroupSlots> result{};
    for (size_t i = 0; i < kSlots; ++i) result[groupOf(i)] = result[groupOf(i)] || slots[i];
    return result;
}

/// Whole-army Goal % breakdown for Stats display (basis points, 0..10000).
/// QuantBot budgets infantry up to \a infantryQuotaBps of total army value and splits the
/// remaining (10000 - infantryQuotaBps) vehicle budget according to \a vehicleBps.
/// Scaling the allocated vehicle slots into that remaining budget guarantees that the displayed
/// Goal % column (allocated vehicles + Trooper) sums to 100.00% (10000 bps).
struct DisplayArmyShares {
    Mix slots{};
    int trooperBps = 0;
    int soldierBps = 0;
};

inline DisplayArmyShares displayArmyShares(const Mix& vehicleBps, const Slots& allocated,
                                           int trooperQuotaBps, bool showTrooper,
                                           int soldierQuotaBps = 0, bool showSoldier = false) {
    DisplayArmyShares out{};
    bool anyAllocated = false;
    int64_t vehicleSum = 0;
    for (size_t i = 0; i < kSlots; ++i) {
        if (!allocated[i]) continue;
        anyAllocated = true;
        vehicleSum += std::max(0, vehicleBps[i]);
    }
    const int clampedTrooper = showTrooper ? std::clamp(trooperQuotaBps, 0, 10000) : 0;
    const int clampedSoldier = showSoldier ? std::clamp(soldierQuotaBps, 0, 10000 - clampedTrooper) : 0;
    auto fillInfantryOnly = [&]() {
        const int64_t infSum = int64_t(clampedTrooper) + clampedSoldier;
        if (infSum <= 0) return;
        out.trooperBps = static_cast<int>(int64_t(clampedTrooper) * 10000 / infSum);
        out.soldierBps = static_cast<int>(int64_t(clampedSoldier) * 10000 / infSum);
        const int rem = 10000 - out.trooperBps - out.soldierBps;
        if (rem > 0) {
            if (clampedTrooper >= clampedSoldier && showTrooper) out.trooperBps += rem;
            else if (showSoldier) out.soldierBps += rem;
            else out.trooperBps += rem;
        }
    };
    if (!anyAllocated) {
        fillInfantryOnly();
        return out;
    }
    out.trooperBps = clampedTrooper;
    out.soldierBps = clampedSoldier;
    const int vehicleBudget = 10000 - out.trooperBps - out.soldierBps;
    if (vehicleBudget > 0 && vehicleSum > 0) {
        std::array<int64_t, kSlots> rem{};
        int assigned = 0;
        for (size_t i = 0; i < kSlots; ++i) {
            if (!allocated[i]) continue;
            const int64_t num = int64_t(std::max(0, vehicleBps[i])) * vehicleBudget;
            out.slots[i] = static_cast<int>(num / vehicleSum);
            rem[i] = num % vehicleSum;
            assigned += out.slots[i];
        }
        std::array<bool, kSlots> bumped{};
        for (int leftover = vehicleBudget - assigned; leftover > 0; --leftover) {
            size_t best = kSlots;
            for (size_t i = 0; i < kSlots; ++i) {
                if (!allocated[i] || bumped[i]) continue;
                if (best == kSlots || rem[i] > rem[best]
                    || (rem[i] == rem[best] && vehicleBps[i] > vehicleBps[best])) {
                    best = i;
                }
            }
            if (best == kSlots) break;
            ++out.slots[best];
            bumped[best] = true;
        }
    } else if (vehicleBudget > 0 && (clampedTrooper > 0 || clampedSoldier > 0)) {
        fillInfantryOnly();
    }
    return out;
}
}
#endif
