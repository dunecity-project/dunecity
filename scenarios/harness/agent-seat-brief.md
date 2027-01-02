# Informed manual: the Atreides builder seat in "All against Atreides"

This manual explains how the game, and the two computer controllers you share it with, actually behave. Everything here was read from the game source. The generated pages below hold every number: item prices, health, damage, build times and power, the tech tree and prerequisites, the houses, starting credits and bases, distances, the terrain map and the rule flags. Use those pages for numbers and this page for mechanics. All times here are game seconds, the same clock as the state's `seconds` field; one game cycle is 16 ms.

## 1. Your seat and the control split

You are Atreides, alone on team 2. Harkonnen, Ordos, Fremen and Sardaukar are all on team 1: allied with each other, enemies only of you. One house, two controllers; `partner.ownership` states the split.

**You control everything that gets built.**
- Every Construction Yard item and its site: buildings, turrets, walls, concrete slabs.
- Every queue in every factory and the Starport, including `dispatch`, plus repeat settings.
- Producer upgrades, `repair` orders and MCV deployment (`deploy`).

QuantBot does none of this for you. Its build pass is replaced by one that only sets its squad retreat point and fires your Palace. Its produce, place, cancel, hold, upgrade, Starport and deploy commands are all blocked. If you do not order an item, it never exists.

**QuantBot controls everything that moves.** QuantBot is the native AI at difficulty brutal. It drives the harvesters, commands every combat unit and aircraft (targets, base defence, attack timing) and fires your Palace when it is ready. You cannot move or target units. Its expansion logic may drive an MCV you built to a site it picks, but only your `deploy` can turn the MCV into a yard.

**What happens without any order:**
- When an enemy damages one of your buildings, QuantBot orders it repaired; its repair command is not blocked. The engine also starts repairing any of your buildings that drops below half health, because your house counts as computer-controlled. Repair takes credits continuously while it runs, in proportion to the building's price, and stops when credits run out. It competes with your production for the same money.
- Vehicles need a Repair Yard. Carryalls help them get there. Once you own a Repair Yard, QuantBot can send eligible vehicles there when a hit leaves them below 60% health, except after a known turret hit. The engine can also send eligible vehicles below 50% health, even after turret fire, while you own a Carryall. Orders and funding can prevent a repair. A vehicle can drive to the yard or get a lift from a free Carryall. Each yard repairs one vehicle at a time, and a vehicle is sent only to a yard that no other has booked. Units on a repair run are left out of waves.
- A refinery placed by your yard brings a free harvester by carryall, unless you are at the harvester limit. Losing your last harvester while you own a refinery also brings a free one.
- A returning harvester that is far from its refinery, or whose path is blocked, calls one of your carryalls for a lift. Without carryalls there are no lifts. Carryall drops are not manual. On Hard and Brutal, in a game that starts without a Refinery, QuantBot also raids with free Carryalls: it flies up to four free combat units beside an enemy harvester that no enemy weapon covers.

### The army order (informed mode only)

`{"op":"army","command":"attack"}`; the other commands are `"retreat"` and `"auto"`. There is no `builder` field. The receipt only says `queued`. QuantBot applies the order on its next pass, right after its posture update and before its own attack check; it thinks every 50 cycles (0.8 s). Read the outcome next turn in `partner.army_directive`:
- `pending`: an order not yet applied.
- `mode`: the standing directive.
- `last_result`: what happened.
- Counters for attacks ordered, attacks launched and retreats ordered.

**`attack`** launches a wave at once through QuantBot's own launcher. It sets the posture to Offensive if it was held, and it ends any retreat hold. It skips every gate in section 2 except one: the wave must still be viable, meaning at least 4 free ground combat units worth at least 2000 credits of purchase value.
- A free unit is one of your active ground combat units that is not already hunting, not on a repair run, not answering a live attack on your assets, and not a harvester or saboteur.
- Aircraft never join ground waves.
- `last_result.status` is one of:
  - `launched`, with `members`, `value`, `front_house`, `front_object` and `army_value`;
  - `deferred`, with `reason` (normally `wave_readiness`) and `details` showing the available units and value;
  - `not_launched`: no free combat units, no reachable objective, or dispatch suppressed.

**`retreat`** is accepted only while `partner.recovery_active` is true. Otherwise it is rejected with "retreat unavailable: QuantBot's army posture is inactive for this house".
- First pass: QuantBot adds every free hunting ground unit to its tracked wave, recalls the wave to its protected rally point and sets the posture to Withdrawing. `last_result` shows `withdrawing`, `recalled_units`, `adopted_hunters` and `rally`.
- Every later pass pins the posture at Recovering. While held, QuantBot launches no wave of its own, and new and idle troops wait at home. The hold lasts until you send `attack` or `auto`.
- If recovery ever becomes inactive, the result is `released` and the mode returns to auto.

**`auto`** clears your directive. After a retreat the posture is still Recovering. QuantBot returns to Offensive by itself only after a 25 s stabilise dwell, and only once its own readiness test passes (the value threshold and the outnumbered check in section 2).

Without your retreat order, QuantBot never pulls an army back in this game. Brutal's posture withdrawals are switched off, and squad retreat and retreat-preserve are off by default. A launched wave fights until it dies.

**`deploy`**: `{"op":"deploy","unit":ID}` turns an owned MCV into a Construction Yard where it stands. It fails if the MCV cannot deploy at its current position. A second yard is a second building lane.

## 2. How QuantBot decides to attack on its own

QuantBot runs an attack check whenever its attack timer runs out (`partner.readiness.next_check_seconds`). After each check it waits 15 s, randomised to 75-125%. While the army is below the value threshold it rechecks within 15 s.

The check applies these gates in order. The first gate that holds the army is reported in `partner.readiness.last_hold_reason` ("not_checked" before the first check):

1. `army_threshold`: `current_military_value` is below `required_military_value`. The requirement is derived from:
   - brutal's share of its military budget (`partner.military_budget`);
   - a cap for vanilla custom games;
   - a reduction to what your army, credits and remaining map spice can reach;
   - scaling by its wave readiness.
   Read the field rather than recomputing it.
2. `repair_prerequisite`: you own no Repair Yard. At this tech level, QuantBot normally waits for one before sending its own ground wave. Only you can build the Repair Yard. Your own `attack` order does not need one. Losing your last one re-arms this gate.
3. `army_recovery`: the posture is not Offensive. Here that happens only after your `retreat`.
4. `outnumbered_front`: both of these hold:
   - the enemy ground power QuantBot sees at the front it would attack is at least 1.5 times its own front power;
   - its healthy deployable value (`deployable_value`) is below 80% of its configured military budget.
5. `wave_readiness` (inside the launcher): the free ground units are worth less than the readiness share of the requirement, or they are fewer than 4 units, or worth less than 2000.
6. `launched`: a wave left.

**Broke exception.** If your house is broke, QuantBot skips the threshold and Repair Yard gates and sends whatever free units it has. Broke means it cannot afford its cheapest unit, has no fully paid item in production and has no harvester carrying spice, among further conditions.

**What a launch does.** It sends every free ground combat unit at once, in hunt mode. The engine's hunt behaviour then picks each unit's targets; QuantBot gives no routes while Offensive. Units already hunting stay out. Units produced after a launch gather at home until they form a viable wave again, which avoids a drip feed. Each wave is therefore the whole free army. Your production rate and unit choice decide how often waves leave and how strong they are.

Ornithopters are run by a separate air planner and never join ground waves.

## 3. The enemy

All four opponents run the classic Dune Legacy AI (AIPlayer) at Hard, not QuantBot. You are their only enemy, so everything they do is aimed at you. They think every 50 cycles.

**Attack timing.**

| House | First attack | Later attacks, about every |
|---|---|---|
| Harkonnen | 540 s | 240 s |
| Ordos | 600 s | 272 s |
| Fremen | 630 s | 288 s |
| Sardaukar | 660 s | 304 s |

The later interval is 15000 cycles plus 1000 per house id. Because the four intervals differ, the schedules drift apart and later waves overlap irregularly.

**How they attack.** Every unit of the house in guard, area-guard or ambush mode joins, except harvesters, MCVs, carryalls and saboteurs. Each unit moves on its own to the building of yours nearest the first of them, then switches to hunt and keeps attacking the nearest targets. They never retreat. Units already hunting are not re-sent.

**How they defend.** When one of their buildings or harvesters is hit, every idle combat unit of that house (not hunting, no target) goes for the attacker. A guard or ambush unit that is hit switches to hunt. One raid on a base or harvester therefore pulls that house's whole idle army onto the raiders.

**Maintenance.** They repair every damaged building. They upgrade a producer when they hold more than 2000 credits and it is at full health. Their Construction Yard already upgrades above 900 credits, past the first level only once they own a Radar.

**Yard build order**, in priority order:
1. A Windtrap if they have none.
2. Refineries up to three.
3. Radar, Starport, one Rocket Turret, Light Factory, Heavy Factory.
4. Below 1000 credits they stop here. Otherwise: Rocket Turrets up to three, House IX, Repair Yard, Palace, a fourth turret, WOR, High Tech Factory, a fifth turret, a second Heavy Factory.
5. With more than 2000 credits: two Silos and a second Repair Yard.
6. Refineries up to five, then a third Heavy Factory.
7. Rocket Turrets up to ten above 2000 credits, and up to twenty above 3000.

When concrete is required, they queue slabs under each new building's footprint before the building itself. Their bases harden with turrets as they get richer, and your site check refuses sites inside enemy Rocket Turret coverage.

**Units.**
- Heavy Factory: harvesters up to two per refinery. Then, above 1500 credits, the best tank the house has: Sonic Tank if available, else a Devastator, Deviator, Siege Tank or Launcher mix, else Tank.
- Light Factory, Barracks and WOR produce only when the house has no Heavy Factory.
- High Tech Factory: carryalls up to one per two harvesters, then Ornithopters above 2500 credits.
- Starport: harvesters and carryalls first, then up to six cheaply priced tanks or light vehicles above 2000 credits.
- They deploy their MCVs.

**Palaces.** Harkonnen and Sardaukar fire the Death Hand at you. It aims at the building of yours closest to the average position of all your buildings. The Ordos palace sends a Saboteur that hunts the nearest building or vehicle. The Fremen palace calls Fremen troopers who hunt you.

## 4. Game concepts

**Win, loss and draw.**
- A house stays alive while it has any building other than a wall or park, or any unit other than carryalls, harvesters, frigates and sandworms. MCVs and infantry count.
- When `match.loss_on_last_building` is true, your house instead loses as soon as its last building other than a wall or park is destroyed, whatever units it still has.
- You win when every house of team 1 is out.
- If the deadline (`match.deadline_seconds`) comes first, the result is `time_limit`. That is a draw, not a win.
- For scale: in the benchmark's reference run, native QuantBot brutal playing both of your roles on this map won in about 1900 s.

**Visibility.** Fog of war is off and the map starts explored. The state shows every enemy building and unit, and the readiness fields show real values.

**Credits and storage.**
- Your credits are starting credits plus earned credits.
- Refineries and Silos give storage capacity. Earned credits above capacity are lost and counted as `storage_lost`; starting credits never are.
- Watch `economy.capacity`, `stored`, `starting`, `storage_full`, `overflow_headroom` and the `storage_full` alert. Spend, or add storage, before harvest income overflows.

**Spice and harvesters.**
- Income comes only from harvesters unloading spice at refineries. QuantBot drives the harvesters; you decide how many refineries and harvesters exist.
- Sandworms attack only ground units on non-rock tiles (sand, dunes, spice) in their own sand region. Harvesters are therefore exposed while they work; units on rock are safe from worms.
- Sandworms respawn, and a killed sandworm leaves spice.

**Production.**
- A producer builds one item at a time from its queue. It pays progressively while building, so a producer stalls when credits run out. Starport items are the exception: they are paid in full when queued.
- Speed is the producer's health share, capped by its speed limit; `builders[].build_speed` shows the factor. Power has no effect on speed. A damaged factory or yard builds slower until repaired.
- Upgrading a producer unlocks more items. For example, the Construction Yard needs upgrade level 1 for the 2x2 slab and level 2 for Rocket Turrets. The generated pages give every upgrade requirement.
- Research is unavailable here: the Research Lab is disabled in these rules, so `research` always fails.
- Palace troopers count toward your unit cap. `at_unit_cap` is authoritative.

**Starport (CHOAM).**
- Every 60 s each price is re-rolled to between 40% and 160% of the normal price, capped at 999.
- Stock is limited: every 30 s one random item gains one unit of stock, up to 10.
- Purchases cost the full price immediately. Dispatch a nonempty manual order. A standing purchase plan dispatches its own orders automatically.
- Dispatch is final. Normally the Frigate enters the map after 30 seconds, then flies to the Starport and unloads units one by one.

**Power.** In this vanilla ruleset power gates nothing: production speed ignores it, and turrets fire without it. A shortage still costs you building health:
- Every 15 s, each of your buildings whose health is above max health x produced / required loses 1 hit point. That floor is never below half of max health.
- Windtrap output scales with the Windtrap's own health, so damaged Windtraps deepen a shortage.
- Keep `power` produced at or above required mainly to protect building health.

**Concrete.** Concrete is required here.
- Each footprint tile that is not on a slab (or road) takes max health / (2 x tiles) off a building when it is placed. A building with no slab at all therefore starts at half health. Walls, Construction Yards and Parks are exempt.
- A building on an incomplete foundation also decays afterwards: 1 hit point per 180 s for Atreides, while it is above half health.
- A half-health factory builds at half speed until repaired. The engine's own repair starts only below half health, so order `repair` yourself.
- Slabs are Construction Yard items. The 1x1 slab is always offered; the 2x2 slab needs yard upgrade level 1 and lays four tiles in the time of one.
- With automatic concrete on bare rock, a fully funded Refinery at full speed takes about 42 seconds at yard level 0 (six single slabs) or 31 seconds at level 1 (one large and two single slabs).
- Every slab costs yard time that could build a structure. The trade-off is yard time against a repair bill and slower producers.
- When `match.concrete_first` is true, the Construction Yard's Concrete first switch is on: each building you `plan` gets the slabs its footprint still lacks planned first, ahead of it in the same yard's queue and paid like any plan. The receipt's `concrete_plan_ids` lists them, and each of their queue entries carries `concrete_for`, the `shared_sequence` of its building. The building is placed at full health once they are laid; a finished building whose concrete another yard still lays shows `awaiting_concrete`. Do not plan slabs under it yourself. A finished plan that only another planned building brings into build range shows `awaiting_range` with that plan's `builder` and `plan_id`: it is placed once that one stands, so leave it. If you cancel that one, this plan goes too, with its money back. Cancelling or moving the building cancels or re-plans its concrete, and `move_plan` and `reorder_plans` name buildings and ordinary plans only.

**Selling.** Impossible in this ruleset. Every `sell` fails with "selling is unavailable for this building/ruleset". Every credit spent on a building stays in it, so plan the base accordingly.

**Repairs.**
- `repair` needs a damaged building that is not already repairing, and credits above zero.
- Repair restores health gradually and charges as it goes, stopping if credits run out. The charge per hit point follows the building's price divided by its max health. A full repair from zero costs at most about 40% of the price, and the engine's rounding makes it less.
- The house auto-repair toggle is off. QuantBot and the engine still start repairs as described in section 1.
- Vehicles are repaired at a Repair Yard. Section 1 says which ones are sent there and what Carryalls do for them.

**Your Palace.**
- It calls Fremen: 15 rolls, each with a 5 in 6 chance, spawn Fremen troopers around one random free spot on the map.
- The troopers are in hunt mode and attack enemy targets. Neither you nor QuantBot's army logic commands them.
- They are your units and count toward your unit cap. The call stops when you reach the cap.
- It fires automatically whenever it is ready. More than one Palace is allowed.

**Building roles.** Prerequisites and numbers are in the generated pages.
- Construction Yard: places every building, slab and turret on a valid site in range. The state lists legal sites, and sites in enemy Rocket Turret coverage are refused.
- Windtrap: power.
- Refinery: spice unloading, storage and a free harvester. It is best by the sand but need not touch it.
- Silo: storage only.
- Radar: a prerequisite for Heavy and High Tech Factories, the Repair Yard and turrets.
- Light Factory: light vehicles.
- Heavy Factory: harvesters, MCVs and the main tanks.
- High Tech Factory: Ornithopters, and carryalls, which lift harvesters and fly damaged vehicles to a Repair Yard.
- Barracks and WOR: infantry, as the tech tree lists them.
- Repair Yard: unit repair, and the key to QuantBot's own waves.
- Starport: CHOAM imports. It needs no factory. One `dispatch` can bring several Harvesters in a single shipment. After landing, the Starport normally deploys one unit every two seconds. A unit cap can delay unloading.
- House IX: unlocks your Sonic Tank and Ornithopter.
- Palace: the Fremen call.
- Rocket Turret: defence that fires without power.

## 5. Turn discipline

1. Read `outcome`, `alerts`, `partner.readiness` and `partner.army_directive.last_result` before writing orders.
2. Keep every producer and yard busy within your funds. An idle lane is lost time, and income above storage capacity is lost money.
3. A big army holding on `repair_prerequisite` means you need a Repair Yard. Either build one or order `attack` deliberately.
4. Order `attack` only when a viable wave (4+ free units, 2000+ value) exists. Check `last_result` next turn instead of repeating the order blindly.
5. Repair producers whose `build_speed` is below 1 when they are not under fire. Mind power before adding consumers.
6. Remember that selling is impossible and slabs cost yard time. Commit credits only to buildings you need.
7. Keep notes and goals current, so each turn continues one plan.
