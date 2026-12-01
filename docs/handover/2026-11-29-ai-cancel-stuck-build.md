# AiCancelStuckBuild (protocol 213, QuantBot switch, default 0, Air dev ON)

Stefan, 2026-11-29: "if a building is stuck on waiting for too long, cancel it".

## Before (and still with the switch off)

A Construction Yard's finished building waits in the yard until QuantBot's build pass (about every 1.6 s,
`QuantBot::placeYardStructure`) finds it a site. Meanwhile the yard builds nothing else. The pass holds it when
there is no site (`no_dynamic_site`), its planned site is blocked and no other is found (`planned_site_blocked`),
own units stand on the site (`own_units_leaving_site`), the site would close a ground exit (`ground_exit_blocked`),
a finished road has no useful gap, the placement is refused, a front battery's lot clearance is deferred, or a
deliberate wait holds it (LowValuePalaces/FrontPalaces site until the plan expires after 300 s, a redevelopment
order's site until it times out after 180 s).

After 60 s without a safe site the held-site fallback (protocol 135) takes the least threatened legal site.
With no legal site at all the building is held for the rest of the game and blocks its yard. Only four rules cancel
a finished building: a Nuclear Plant without a safe footprint, an Industrial zone crowded by homes
(IndustrySeparation), and a foundation slab whose footprint is gone or already prepared.

## Change

- `[Force Concentration] AiCancelStuckBuild=0` (switch) and `AiCancelStuckBuildSeconds=60` (10..3600).
- Every build pass dates each yard's finished, unplaced building (`QuantBot::stuckBuilds`: yard, item, first pass
  seen). Placing, cancelling, a new item or the yard's loss ends the wait.
- At the timeout, switch on: the yard first tries the least threatened legal site (the held-site fallback, whatever
  held the building). If it is still waiting, the building is cancelled through the player's cancel
  (`Player::doCancelItem`, CMD_BUILDER_CANCEL_ITEM), which refunds the finished building in full. Its site plans are
  dropped and the yard goes on with its queue. The house orders the building again when its planner finds a site.
  If a later order of the same building is queued, the player's cancel removes that one first; the finished one
  follows on the next passes.
- Applies to every finished Construction Yard building, including the deliberate palace and redevelopment waits
  once they are longer than the timeout. Airlift-held Colonist turrets never reach placement and are not affected.
- Switch off: no decision changes. The wait is only counted once it passes the timeout.
- Log: `AI_STUCK_BUILD: event=held` (both modes, once per wait, with `reason=` and `switch=`), `event=cancelled`
  (refund, credits before/after, `freed`, next item), `event=placed` or `event=ended` when a counted wait ends
  otherwise. `vanilla-match.py` writes them to `stuck.csv`. Activation: `event=cancelled freed=1`.
- Saved state: none. The wait is spectator checkpoint state (`QuantBot::saveObserverRuntime`, protocol 213). A disk
  load starts every wait again on every peer alike, as `heldWithoutSiteSince` does. No save layout change.
- The config hash changes only with the switch on (then it includes the timeout).

## Acceptance

| Request line | Test | Assertion |
|---|---|---|
| a building with no legal site is cancelled and refunded after the timeout, the factory continues | `quantbot_cancel_stuck_build` (4P DuneCity, real build pass) | Stadium finished, every free tile mountain (no site, threatened or not), Wind Trap queued behind it. On: held one cycle before the timeout; at the timeout cancelled, credits rise by the full price, the Wind Trap is in production, no wait or site plan left |
| OFF matches current behaviour | same test | Off: held at 10x the timeout with the queue, progress and credits unchanged; one `event=held switch=0` line |
| clock determinism, reset and load | same test | A spectator checkpoint restores the exact wait; a disk save starts it again (held a further full timeout after the load) |
| existing placement behaviour | `quantbot_held_site_threat`, genome and activation contracts | unchanged |

Results: the targeted run of this commit, recorded with its job in STATUS.md. Not verified: Air GUI play, and the
outcome over many games (no study, as asked).
