# Bounded game logs and rejected guard-mode retry

## Request and acceptance (before code)

Main, 2026-11-29: “Fix the root cause rather than just silencing it … Native test: a rejected mode change isn't re-issued every cycle.” Also: “route those fprintfs through the normal log levels, and add the launch rotation and size cap”; keep the AI decision lines used by QualTriage and FrontLineGarrison, and do not touch Stefan's live log while he plays.

| Request | Measurable acceptance |
|---|---|
| Find the bulk writer | Bounded read-only Air sample identifies message families and byte shares; trace them to the producer and rejecting rule. |
| Stop retrying rejected mode changes | A real sheltered, inactive Soldier/Trooper remains alive and GUARD; one deliberate command demonstrates rejection, then repeated native army passes generate zero further rejected guard-mode attempts. A normal active unit still changes mode and emits its diagnostic. |
| Normal log levels, preserve diagnostics | Player debug/warning output uses SDL DEBUG/WARN with the same player/house/message content. DEBUG opt-in still emits decision lines; WARN suppresses DEBUG but not actual refusals. Structured AI capture and garrison decision emitters remain intact. |
| Bounded launch archives | Before opening/truncating the next native session log, retain at most two archives, each the newest 256 MiB of its session. Test smaller byte caps, repeated launches, exact tail bytes, missing/empty logs and I/O failure. No runtime rotation or changes to Stefan's currently open file. |
| No accepted game-order change | Only skip a guard-mode attempt that Player already rejects for inactivity; retain its defence-in-depth check. Check real garrison/active-unit state and ask Integrator to decide protocol implications if observed game behaviour differs. |
| Performance | Measure the affected native path; use isolated Mini performance evidence if the difference is material. No games or benchmarks on Stefan's Air. |

## Initial evidence

A read-only 2,097,152-byte tail contained 34,203 complete lines. Rejected attack-mode warnings used 62.47% of sampled bytes; GUARD→AREAGUARD Trooper and Soldier traces used 31.10% and 2.42% (95.99% together, plus 0.53% blank warning lines). `Player::logDebug` and `logWarn` both write unconditional `fprintf`/`vfprintf`, bypassing SDL priorities. `QuantBot::checkAllUnits` logs the proposed transition before calling `Player::doSetAttackMode`; the latter requires the unit to be owned **and active**. The guard fallback does not check activity, while real garrison occupants remain live but inactive/picked up, so the rejected unit stays GUARD and qualifies again next pass.

## Scope and limits

This change is confined to logging and removal of an already-rejected inactive-unit attempt. It does not change garrison permission, retention, evacuation or valid active-unit orders. Archive caps apply at launch; the currently running session is never rotated or edited, and this is not a hard runtime byte cap. No published-package qualification or Air deployment is claimed by this workstream; Integrator owns landing and the existing autodeployer.

## Implementation

- `QuantBot::checkAllUnits` only issues GUARD→AREAGUARD to active units. `Player::doSetAttackMode` already rejected inactive (garrisoned/carried) units without any state change, so game orders and saves are unchanged (no protocol bump).
- `Player::logDebug`/`logWarn` go through `SDL_LogMessage` at DEBUG/WARN with the old `name (House):   message` prefix; a caller's trailing newline no longer produces a blank line. Default priority is WARN (VERBOSE with Diagnostic Logs on).
- At launch, `Dune City.log` is rotated to `.1` → `.2`, each keeping its newest 256 MiB. Empty sessions do not displace history; symlinks/non-regular archive paths are refused. A rotation failure does not stop the game: the log is opened as before and the reason is logged as a warning.
- Tests: `log_rotation_tests` (integration, `dunelegacy_tests "[log-rotation]"`) and the `inactive_guard_retry` case of `garrison_hold_probe` (one witnessed rejection of a real sheltered unit, then 512 native army passes with zero re-issued orders; active units still change mode; DEBUG/WARN levels and long payloads intact).
