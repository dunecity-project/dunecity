# Stuck builds are cancelled for people too (game rule, no switch)

Stefan, 2026-11-29, asked whether stuck-build cancel (QuantBot AiCancelStuckBuild, protocol 213) should also
apply to human build items: "after a while yes".

## Rule

- A Construction Yard of a house played by people alone (every controller a `HumanPlayer`) counts how long its
  finished building has waited to be placed: by hand, or on its planned plot when the pre-placement queue could
  not place it yet (`BuilderBase::stuckPlacementWaitCycles`, `ConstructionYard::updateStuckPlacement`).
- At `StuckBuild::kHumanTimeoutSeconds` (180 s, three times the AI's default `AiCancelStuckBuildSeconds`,
  `StuckBuild::kAiTimeoutSeconds` = 60, both in `include/structures/StuckBuildPolicy.h`) the building is
  cancelled. The refund is the same as the player's own cancel, which the AI's rule uses too
  (`refundProductionProgress`): the finished order's progress goes back to the pools that paid for it. The
  order cancelled is the finished front one itself, never a later order of the same building, and the yard
  goes on with its queue.
- The player sees `<building> cancelled: stuck waiting to be placed` on the ticker. The log line is
  `HUMAN_STUCK_BUILD: event=cancelled ...`.
- Placing the building, or anything else ending the wait (the player cancels it, the yard is captured), starts
  the next wait from zero.
- AI houses are untouched. A house that an AI also plays (a co-op AI partner) is left to that AI, which places
  the house's finished buildings under its own AiCancelStuckBuild switch.
- Factory units never wait: a finished unit deploys on the spot, so the rule only concerns buildings.

## Compatibility

- Protocol 244 (placeholder) and save 9922 (placeholder): each builder's wait is saved at the end of the
  BuilderBase record. An older save starts every wait at 0.

## Test

`human_cancel_stuck_build` (`tests/ai/human-stuck-build-probe.inc`, `run-campaign-balance.py
--human-stuck-build-probe`), through the real game loop and commands on a human-only house:

| Case | Expected |
| --- | --- |
| Two Wind Traps, each placed after waiting 10 cycles short of the timeout (over the timeout together) | Neither cancelled; each placement ends its wait |
| Finished Silo, Wind Trap queued behind, never placed | Held past the AI's 60 s; wait carried through a disk save and load; held at timeout-1; cancelled on the timeout cycle; Wind Trap goes into production; ticker message shown; refund equals the Silo's progress (runner checks the log's credits) |
| AI house's finished Silo, its yard updated for the timeout + 10 cycles | Held, no wait counted |

The AI's own rule is covered by the unchanged `quantbot_cancel_stuck_build`.
