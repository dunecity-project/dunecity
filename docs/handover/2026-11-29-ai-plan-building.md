# AiPlanBuilding (protocol 234, QuantBot switch, default 0, Air dev ON)

Stefan, 2026-11-29: "the AI should use planning mode for constructing buildings".

## Before (and still with the switch off)

QuantBot orders a Construction Yard building as an ordinary order and keeps the site it chose in its own memory
(`QuantBot::reservedStructures`, the yard's `builderPlaceLocations`). Nothing in the game holds the plot while the
building is made: the house's own zones and roads (yard orders and the city road tool) can take it. When the building
is finished, the build pass (about every 1.6 s, `QuantBot::placeYardStructure`) places it on the kept site if that is
still valid, otherwise it searches again or holds it (see `2026-11-29-ai-cancel-stuck-build.md`). A yard holds one
order at a time.

## Change

- `[Force Concentration] AiPlanBuilding=0` (switch), `AiPlanBuildingAhead=2` (1..5: plans a yard may hold, the one
  in production included) and `AiPlanBuildingStaleSeconds=60` (10..3600).
- Active only in custom and multiplayer games whose `Plan Building Sites` rule is on (where a player may plan),
  never in a campaign.
- The building the yard planner chooses (`placeYardChoice`) is planned on the site the placement rules found, through
  the player's plan executor `Player::doReservePlacement` (CMD_BUILDER_RESERVE_PLACEMENT's checks: the rule, the
  item may be planned, the plot is valid). From there the engine does what it does for a player's plan
  (`docs/preplace-queue.md`): it holds the plot, builds on it when the building is finished (Retry Planned
  Placement included) and, with Shared Yard Queue, lets an idle yard take a waiting plan. The AI keeps no site of its
  own for a plan.
- If the engine refuses the plot (`AI_PLAN: event=refused verdict=...`), an empty yard orders the building as
  before; behind a plan nothing is ordered.
- Not planned (ordinary orders as before): roads, slabs, buildings on foundations (Concrete Required),
  redevelopment and battery-clearance sites, sites a rule keeps itself (Parks, relocated Industrial zones,
  LowValuePalaces/FrontPalaces), and the special paths (saved-technology foundations, colonist turrets, road
  repairs).
- Look-ahead: while a yard's queue holds only its own unfinished plans, it may plan up to `AiPlanBuildingAhead`
  buildings, so the next one is planned while the first is built. The unpaid price of queued buildings is already
  withheld from the planner's money (`queuedProductionCost`). Behind its plans a yard only plans: no ordinary
  order, and no yard upgrade (`upgradeWithLogging`), which would stop the planned building's production.
- The house's searches keep off its plans (`QuantBot::overlapsHousePlan`): building and zone sites, the yard's road
  and slab sites, and the city road builder's roads (`manageCityBuilding`). The engine itself does not stop a zone or
  a road from taking a planned plot.
- Stale plans: a plan whose plot is blocked (the finished building cannot be placed on it, or its tiles are no longer
  usable) or whose building the yard can no longer build is cancelled after `AiPlanBuildingStaleSeconds` through the
  player's cancel (`Player::doCancelReservation`, CMD_BUILDER_CANCEL_RESERVATION), which refunds what was paid. A plan
  the engine turned into an ordinary finished building (Retry Planned Placement off) is left to placement and
  AiCancelStuckBuild.
- Switch off: no decision changes (the yard gate, selection and placement are the old path).
- Log: `AI_PLAN: event=planned` (queue length, money, rule), `refused` (engine verdict), `adopted` (after a disk
  load), `built` (seconds since planned, `order_s`), `gone` (the engine cancelled it: hostile unit on the plot,
  range lost, yard lost) and `dropped` (reason, stale and order seconds, refund, credits). `AI_PLACED` gains
  `order_s=` (order or plan to placement, -1 unknown) and `plan=`. `vanilla-match.py` writes `plans.csv` and the two
  placement columns. Activation: `event=planned` fires, `event=built` succeeds.
- Saved state: nothing new on disk. A plan is the engine's reservation, saved as a player's. The AI's records
  (`QuantBot::plans`: plot, item, yard, plan cycle, stale since; `orderedBuildings` for `order_s`) are spectator
  checkpoint state (`QuantBot::saveObserverRuntime`, protocol 234). After a disk load an AI-only house adopts its
  yards' plans again, dated from the load, on every peer alike; a house a player shares leaves the player's plans
  alone. No save layout change.
- The config hash changes only with the switch on (then it includes the two settings).

## Acceptance

| Request line | Test | Assertion |
|---|---|---|
| the AI uses planning mode for its buildings | `quantbot_plan_building` (4P DuneCity, real build pass and yard, Stefan's plan rules, no concrete) | On: the building is planned on exactly the site the off arm ordered for; the AI keeps no site of its own; the record holds item, yard and cycle |
| OFF unchanged | same test | Off: an ordinary order, the AI keeps its site and places the finished building there; no `AI_PLAN` line |
| the plot stays reserved while a zone or road tries to take it | same test | A second yard's finished Residential zone and Road, sited on the plot, take it with nothing protecting the plan (control) and keep off it with the switch on; the city road builder lays no road on it |
| the AI builds on it | same test | The finished plan is built on its plot by the yard (`AI_PLAN event=built`, `AI_PLACED plan=1`); its record goes |
| look-ahead | same test | Ahead 1: nothing behind the plan. Ahead 2: the yard gets a second slot and uses it only for a plan clear of the first, never an ordinary order or an upgrade, and no third. In this fixture (game start) the AI's pick behind the plan was the yard upgrade before that was refused, so a second plan is logged (`ahead_item`), not forced; the study counts look-ahead plans (`plans.csv`, `queue>=1`) |
| checkpoint and load | same test | A spectator checkpoint restores the records exactly; a disk save keeps the plan and the AI adopts it after the load |
| existing behaviour | `quantbot_cancel_stuck_build`, `quantbot_held_site_threat`, placement probes, genome and activation contracts | unchanged |

Results: the targeted run of this commit, recorded with its job in STATUS.md. Not verified: Air GUI play.

## AiCancelStuckBuild on Stefan's Air deck (frequency)

Six games per arm on `air-1v3` (90 min, brutal, seeds 9441-9446, every house on the Air deck, switch off vs on):
one building waited past the 60 s timeout in each arm, the same one (seed 9445, house 5, a Nuclear Plant whose
placement was refused). Off: placed by itself after 105 s. On: cancelled at 60 s with a 2001-credit refund. The six
games ended alike in both arms.
