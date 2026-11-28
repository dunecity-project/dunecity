#ifndef INFANTRY_BALANCE_H
#define INFANTRY_BALANCE_H

#include <DataTypes.h>

// Observational hooks used by the real-engine combat fixture. No allocation, RNG,
// logging or simulation mutation occurs when no observer is installed.
namespace InfantryBalance {

enum class DeathCause { Shot, Splash, Crushed };
using DeathObserver = void (*)(Uint32 object, int house, int item, DeathCause cause);
inline DeathObserver deathObserver = nullptr;
inline Uint32 impactTarget = NONE_ID;

class ImpactScope {
public:
    explicit ImpactScope(Uint32 target) : observing(deathObserver != nullptr) {
        if(observing) {
            previous = impactTarget;
            impactTarget = target;
        }
    }
    ~ImpactScope() {
        if(observing) impactTarget = previous;
    }
    ImpactScope(const ImpactScope&) = delete;
    ImpactScope& operator=(const ImpactScope&) = delete;
private:
    bool observing;
    Uint32 previous = NONE_ID;
};

} // namespace InfantryBalance

#endif
