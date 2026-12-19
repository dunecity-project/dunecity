#pragma once

#include <players/UnitMixPolicy.h>

#include <algorithm>
#include <cstdint>

namespace StarportBuyingPolicy {
// Default (level 0) admits Starport combat imports at fair price or better
// (market <= factory). Level 1 requires at least a 20% discount; level 2 also
// admits up to fair price. Above fair price is never admitted.
constexpr bool admitted(int market, int factory, int level) {
    return market > 0 && factory > 0
        && (level == 1 ? int64_t(market) * 100 <= int64_t(factory) * 80
                       : market <= factory);
}
constexpr bool preserveCash(int cash, int orderPrice, int factoryPrice, int level) {
    return level > 0 && int64_t(cash) - orderPrice < int64_t(factoryPrice) * level;
}

// Discount-scaled target share (in basis points, 0..10000) for a Starport offer.
//
// UnitMixPolicy derives army ratios from performance scores via weight ~ score^1.5.
// Buying a unit at market price P_m <= P_f multiplies its value-per-credit by
// m = P_f / P_m, so its sharpened weight scales by k = m^1.5 relative to the
// rest of the army (1 - r):
//
//     r_eff = (k * r) / (k * r + (1 - r))
//
// At fair price (P_m == P_f): k = 1, so r_eff == baseBps (exact ratio).
// At a discount (P_m < P_f):  k > 1, so r_eff rises smoothly above baseBps
// proportionately to the discount (e.g. base 20% -> 22.6% at -10%, 25.9% at -20%,
// 35.0% at -40%, 41.4% at -50%, 49.7% at -60%).
// Pure integer arithmetic via UnitMixPolicy::integerSqrt for lockstep determinism.
inline int effectiveTargetBps(int baseBps, int market, int fair) {
    if(baseBps <= 0 || market <= 0 || fair <= 0 || market > fair) return 0;
    if(baseBps >= 10000) return 10000;
    if(market == fair) return baseBps;
    const uint64_t mBps = std::min<uint64_t>(100000, uint64_t(fair) * 10000 / uint64_t(market));
    const uint64_t sqrtM = UnitMixPolicy::integerSqrt(mBps * 10000);
    const uint64_t kBps = std::max<uint64_t>(10000, mBps * sqrtM / 10000);
    const uint64_t num = kBps * uint64_t(baseBps);
    const uint64_t den = num + uint64_t(10000 - baseBps) * 10000;
    if(den == 0) return baseBps;
    return static_cast<int>(std::clamp<uint64_t>(num * 10000 / den, uint64_t(baseBps), 10000));
}

// Deterministic purchase priority for an eligible Starport combat offer with
// positive shortfall (effectiveBps > currentShareBps):
//   priority ~ (effectiveBps - currentShareBps) * (fair / market)
// Deeper discounts and larger ratio shortfalls both raise priority, so bargains
// are snapped up first while fair-price offers fill underrepresented slots.
inline int64_t purchasePriority(int64_t deficitScaled, int horizon, int market, int fair) {
    if(deficitScaled <= 0 || horizon <= 0 || market <= 0 || fair <= 0) return 0;
    const int64_t shortfallMille = std::max<int64_t>(1, deficitScaled * 10 / horizon);
    return shortfallMille * int64_t(fair) * 100 / int64_t(market);
}
}
