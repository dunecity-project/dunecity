#ifndef STUCK_BUILD_POLICY_H
#define STUCK_BUILD_POLICY_H

#include <Definitions.h>

#include <SDL_stdinc.h>

/**
    How long a finished building may wait to be placed before it is cancelled and refunded.
    The AI's rule is QuantBot's AiCancelStuckBuild switch (protocol 213, Stefan, 2026-11-29: "if a
    building is stuck on waiting for too long, cancel it"); asked whether it should also apply to
    human build items, Stefan said "after a while yes": a human-only house's finished building is
    cancelled once it has waited three times the AI's timeout (BuilderBase::updateStuckPlacement,
    always on).
*/
namespace StuckBuild {

/// AiCancelStuckBuildSeconds' default.
inline constexpr int kAiTimeoutSeconds = 60;
/// A human waits three times the AI's timeout.
inline constexpr int kHumanTimeoutSeconds = 3 * kAiTimeoutSeconds;
inline constexpr Uint32 kHumanTimeoutCycles = MILLI2CYCLES(Uint32(kHumanTimeoutSeconds) * 1000);

} // namespace StuckBuild

#endif // STUCK_BUILD_POLICY_H
