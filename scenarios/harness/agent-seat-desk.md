# Desk manual: the Atreides commander in "All against Atreides"

You command the Atreides house. You make every decision except fighting: what is built and where, every factory queue, upgrades, repairs, the Starport, where the harvesters work, where MCVs deploy, and when the army attacks. QuantBot, the native AI, does the fighting.

This manual explains how the game and QuantBot actually behave. Everything here was read from the game source. The generated pages below hold every number: item prices, health, damage, build times and power, the tech tree and prerequisites, the houses, starting credits and bases, distances, the terrain map and the rule flags. Use those pages for numbers and this page for mechanics. All times are game seconds; one game cycle is 16 ms.

## 1. Your seat and the control split

You are Atreides, alone on team 2. Harkonnen, Ordos, Fremen and Sardaukar are all on team 1: allied with each other, enemies only of you. `partner.ownership` in the state lists the split.

**You decide, and nothing of this happens unless you order it:**
- Every Construction Yard item and its site: buildings, turrets, walls, concrete slabs (`plan`).
- Every queue in every factory and the Starport (`queue`, `cancel`, `repeat`, `dispatch`).
- Producer upgrades (`upgrade`) and every building repair you want (`repair`).
- Where each harvester works (`move` to a spice tile) and when it heads home (`return`).
- Where each MCV goes and where it becomes a Construction Yard (`deploy` with a site).
- When the army attacks, if you want a wave sooner than QuantBot would send it (`army`).

**QuantBot fights.** It runs in its fighter role at difficulty brutal. It commands every combat unit and aircraft (targets, base defence, wave timing), fires your Palace when it is ready, pulls harvesters out of danger when attackers come near them, and sends damaged ground vehicles (not infantry) below 60% health to a Repair Yard once you own one. It never builds, queues, upgrades, repairs a building, moves a harvester for income, or moves or deploys an MCV. You cannot move or target combat units.

**What the engine does by itself:**
- It starts repairing any of your buildings that drops below half health, because your house counts as computer-controlled. Repair charges credits continuously, in proportion to the building's price, and stops when credits run out. There is no order that stops a repair.
- A harvester sent to a spice tile harvests there. When its tile runs dry it moves to the nearest spice. When full it returns to the refinery with the fewest harvesters booked (the nearest among equals), unloads, and goes back to the spice nearest the field you last sent it to. An empty idle harvester looks for spice near that field again every 1.6 s. Harvesters therefore keep working without orders; `move` changes the field they work.
- A harvester heading for spice 6 or more tiles away, or a returning harvester far from its refinery or with its path blocked, calls one of your carryalls for a lift. Without carryalls there are no lifts.
- A refinery placed by your yard brings a free harvester by carryall, unless you are at the harvester limit. Losing your last harvester while you own a refinery also brings a free one.

### Orders

Send orders with the `order` tool: a list of up to 64 objects. Each gets its own receipt `{ok, reason?, ...}`; a rejected order changes nothing.
- `{"op":"plan","builder":YARD,"item":ITEM,"at":[x,y]}`: build at a site; `at` is the footprint's top-left tile. Take sites from the `sites` tool. Receipt: `plan_id`, and `concrete_plan_ids` when the yard lays slabs first.
- `{"op":"queue","builder":FACTORY,"item":ITEM}`: one item; send it again to queue another. A yard refuses `queue`: use `plan`.
- `{"op":"cancel","builder":ID,"item":ITEM}` or, for a yard, `{"op":"cancel","builder":YARD,"plan_id":N}`.
- `{"op":"move_plan","builder":YARD,"plan_id":N,"at":[x,y]}` and `{"op":"reorder_plans","builder":YARD,"plan_ids":[...]}` (name every plan once).
- `{"op":"repeat","builder":FACTORY,"item":ITEM,"enabled":true}`: the factory rebuilds that unit whenever its queue empties.
- `{"op":"upgrade","builder":ID}`, `{"op":"repair","builder":BUILDING}`, `{"op":"dispatch","builder":STARPORT}`.
- `{"op":"move","unit":HARVESTER_OR_MCV,"at":[x,y]}`: on explored ground the receipt says whether the target tile holds spice. A harvester sent onto spice harvests there.
- `{"op":"return","unit":HARVESTER}`: back to a refinery now, with whatever it carries.
- A harvester in a refinery or a carryall, or an MCV in a carryall, takes no order until it is out; `status` and `harvesters` mark it.
- `{"op":"deploy","unit":MCV}` deploys where it stands; `{"op":"deploy","unit":MCV,"at":[x,y]}` drives to that site and deploys there (`sites` with the MCV's id lists legal sites). The receipt says `driving`; the outcome arrives later as an `mcv_deploy` event (`deployed`, `site_blocked`, `stopped_short`, `timed_out` or `mcv_gone`) and a `deploy_failed` alert when it did not deploy. A second yard is a second building lane.
- `{"op":"army","command":"attack"}` is the only army order.

Selling is impossible in this ruleset and `research` always fails.

### The army order

`{"op":"army","command":"attack"}` has no `builder` field. The receipt only says `queued`. QuantBot applies the order on its next pass, right after its posture update and before its own attack check; it thinks every 50 cycles (0.8 s). Read the outcome in `partner.army_directive` (the `army` tool shows it):
- `pending`: an order not yet applied.
- `last_result`: what happened.
- Counters for attacks ordered and attacks launched.

`partner.readiness.waves_launched` counts every ground wave your house has launched, QuantBot's own and yours. Each launch also raises a `wave_launched` alert: its `number`, `members` (units), `value`, `front` (the target house) and `ordered` (true when your attack order sent it).

**`attack`** launches a wave at once through QuantBot's own launcher, before QuantBot's own check would. It skips every gate in section 2 except one: the wave must still be viable, meaning at least 4 free ground combat units worth at least 2000 credits of purchase value.
- A free unit is one of your active ground combat units that is not already hunting, not on a repair run, not answering a live attack on your assets, and not a harvester or saboteur.
- Aircraft never join ground waves.
- `last_result.status` is one of:
  - `launched`, with `members`, `value`, `front_house`, `front_object` and `army_value`;
  - `deferred`, with `reason` (normally `wave_readiness`) and `details` showing the available units and value;
  - `not_launched`: no free combat units, no reachable objective, or dispatch suppressed.

QuantBot keeps launching its own waves whenever its check in section 2 passes; they need no order. The order only makes a wave leave sooner while a viable army waits on a gate. QuantBot never pulls an army back in this game: posture withdrawals are switched off, and a launched wave fights until it dies.

## 2. How QuantBot decides to attack on its own

QuantBot runs an attack check whenever its attack timer runs out (`partner.readiness.next_check_seconds`). After each check it waits 15 s, randomised to 75-125%. While the army is below the value threshold it rechecks within 15 s.

The check applies these gates in order. The first gate that holds the army is reported in `partner.readiness.last_hold_reason` ("not_checked" before the first check):

1. `army_threshold`: `current_military_value` is below `required_military_value`. The requirement is derived from:
   - brutal's share of its military budget (`partner.military_budget`);
   - a cap for vanilla custom games;
   - a reduction to what your army, credits and remaining map spice can reach;
   - scaling by its wave readiness.
   Read the field rather than recomputing it.
2. `repair_prerequisite`: you own no Repair Yard. At this tech level, QuantBot never sends its own ground wave without one, however large the army is. Only you can build the Repair Yard. Losing your last one re-arms this gate.
3. `army_recovery`: the posture is not Offensive. That does not happen in this game: posture withdrawals are switched off.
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
- For scale: in the benchmark's reference run, native QuantBot brutal playing this whole seat on this map won in about 1900 s.

**Visibility.** Fog of war is off and the map starts explored. You see every enemy building and unit, and the readiness fields show real values.

**Credits and storage.**
- Your credits are starting credits plus earned credits.
- Refineries and Silos give storage capacity. Earned credits above capacity are lost and counted as `storage_lost`; starting credits never are.
- Watch capacity, stored credits and the `storage_full` alert. Spend, or add storage, before harvest income overflows.

**Spice and harvesters.**
- Income comes only from harvesters unloading spice at refineries. You decide how many refineries and harvesters exist and where the harvesters work; QuantBot only pulls them out of danger.
- A field far from every refinery costs driving time on each trip; carryalls shorten it.
- Sandworms attack only ground units on non-rock tiles (sand, dunes, spice) in their own sand region. Harvesters are therefore exposed while they work; units on rock are safe from worms.
- Sandworms respawn, and a killed sandworm leaves spice.

**Production.**
- A producer builds one item at a time from its queue. It pays progressively while building, so a producer stalls when credits run out. Starport items are the exception: they are paid in full when queued.
- Speed is the producer's health share, capped by its speed limit; `build_speed` shows the factor. Power has no effect on speed. A damaged factory or yard builds slower until repaired.
- An item takes its `base_seconds` divided by the producer's `build_speed`.
- Upgrading a producer unlocks more items. For example, the Construction Yard needs upgrade level 1 for the 2x2 slab and level 2 for Rocket Turrets. The generated pages give every upgrade requirement.
- Research is unavailable here: the Research Lab is disabled in these rules, so `research` always fails.
- Palace troopers count toward your unit cap. `at_unit_cap` is authoritative.

**Starport (CHOAM).**
- Every 60 s each price is re-rolled to between 40% and 160% of the normal price, capped at 999.
- Stock is limited: every 30 s one random item gains one unit of stock, up to 10.
- You pay in full when you queue. Nothing ships until you `dispatch`.
- After dispatch the shipment cannot be cancelled, and it lands 30 s later.

**Power.** In this vanilla ruleset power gates nothing: production speed ignores it, and turrets fire without it. A shortage still costs you building health:
- Every 15 s, each of your buildings whose health is above max health x produced / required loses 1 hit point. That floor is never below half of max health.
- Windtrap output scales with the Windtrap's own health, so damaged Windtraps deepen a shortage.
- The loss is slow: at 1 hit point per 15 s a full-health Heavy Factory (200 hit points) takes 25 minutes to reach its half-health floor, and `repair` restores it. Windtraps add no production speed.

**Concrete.** Concrete is required here.
- Each footprint tile that is not on a slab (or road) takes max health / (2 x tiles) off a building when it is placed. A building with no slab at all therefore starts at half health. Walls, Construction Yards and Parks are exempt.
- A building on an incomplete foundation also decays afterwards: 1 hit point per 180 s for Atreides, while it is above half health.
- A half-health factory builds at half speed until repaired. The engine's own repair starts only below half health, so order `repair` yourself.
- Slabs are Construction Yard items. The 1x1 slab is always offered; the 2x2 slab needs yard upgrade level 1.
- Every slab costs yard time that could build a structure. The trade-off is yard time against a repair bill and slower producers.
- When `match.concrete_first` is true, the Construction Yard's Concrete first switch is on: each building you `plan` gets the slabs its footprint still lacks planned first, ahead of it in the same yard's queue and paid like any plan. The receipt's `concrete_plan_ids` lists them, and each of their queue entries carries `concrete_for`, the `shared_sequence` of its building. The building is placed at full health once they are laid; a finished building whose concrete another yard still lays shows `awaiting_concrete`. Do not plan slabs under it yourself. Cancelling or moving the building cancels or re-plans its concrete, and `move_plan` and `reorder_plans` name buildings and ordinary plans only.

**Repairs.**
- `repair` needs a damaged building that is not already repairing, and credits above zero.
- Repair restores health gradually and charges as it goes, stopping if credits run out. The charge per hit point follows the building's price divided by its max health. A full repair from zero costs at most about 40% of the price, and the engine's rounding makes it less.
- The house auto-repair toggle is off. Only your `repair` and the engine's half-health repair (section 1) start building repairs.
- Units are repaired at a Repair Yard, where QuantBot sends damaged vehicles (section 1).

**Your Palace.**
- It calls Fremen: 15 rolls, each with a 5 in 6 chance, spawn Fremen troopers around one random free spot on the map.
- The troopers are in hunt mode and attack enemy targets. Neither you nor QuantBot's army logic commands them.
- They are your units and count toward your unit cap. The call stops when you reach the cap.
- QuantBot fires it whenever it is ready. More than one Palace is allowed.

**Building roles.** Prerequisites and numbers are in the generated pages.
- Construction Yard: places every building, slab and turret on a valid site in range. Sites in enemy Rocket Turret coverage are refused.
- Windtrap: power.
- Refinery: spice unloading, storage and a free harvester. It must touch sand; a site near spice shortens every trip.
- Silo: storage only.
- Radar: a prerequisite for Heavy and High Tech Factories, the Repair Yard and turrets.
- Light Factory: light vehicles.
- Heavy Factory: harvesters, MCVs and the main tanks.
- High Tech Factory: carryalls and Ornithopters.
- Barracks: your infantry; Atreides cannot build the WOR.
- Repair Yard: unit repair, and the key to QuantBot's own waves.
- Starport: CHOAM imports.
- House IX: unlocks your Sonic Tank and Ornithopter.
- Palace: the Fremen call.
- Rocket Turret: defence that fires without power.

**How native QuantBot builds when it holds this whole seat.** In the benchmark game, QuantBot's own build code held this seat and won. These are its rules, read from its source: one working recipe, not an optimal target.
- Each producer keeps one item queued at a time. Its build pass runs every 0.8 s, so a factory waits at most that long for its next item. You act only at turns, so queue enough to last until your next turn.
- Construction Yards: it aims for clamp(max(min(credits / 4,000, 1 + harvesters / 8), 1 + credits / 10,000), 1, 8) yards, which is 8 while it holds 70,000 credits or more. Its Heavy Factories build MCVs toward that number while it holds at least 1,900 credits; the MCV needs Heavy Factory upgrade 1. It drives each MCV to a site it picks and deploys it there.
- Heavy Factories: 1 + spendable credits / 4,000 (spendable = credits less the unpaid cost of queued orders), or two more than it has while three in four are busy and it holds 8,000 spendable credits or more; held to max(harvesters / 3, 1 + (spendable credits - 10,000) / 4,000), at most 24. While it holds 20,000 credits or more, the first two per yard come before other buildings. Each is upgraded to level 3 before it builds combat units.
- Economy: about three harvesters per refinery, and another refinery whenever refineries x 3.5 is below harvesters. Its refineries go next to spice, and each new refinery brings one harvester. Its harvesters return early when threatened, are sent to fresh fields when theirs runs dry, and are freed when stuck.
- Repair Yards: one early, then one per 25 combat units.
- Upgrades: Construction Yard to 1 at once and to 2 for Rocket Turrets; Light Factory to 1; High Tech Factory to 1 for Ornithopters.
- Starting units by value before House IX: Siege Tank 31%, Launcher 20%, Quad 20%, Trike 15%, Tank 14%. With House IX and High Tech Factory level 1: Sonic Tank 22%, Siege Tank 20%, Launcher, Quad and Ornithopter 13% each, Trike 10%, Tank 9%. It then moves value toward the types whose kills and damage outweigh their losses and toward counters of the strongest enemy army; the benchmark page gives what it actually built. Launchers get at least 20% while enemy aircraft are visible.
- Later: a Starport, House IX, a Palace once it holds 5,000 credits, and Rocket Turrets up to 1 + producers / 3.
- It lays slabs under each building, repairs every damaged yard and producer at once, and keeps few Windtraps.

## 5. Turn discipline

The game is paused while you work. Each turn covers the window named in your instructions and at the top of the turn report (30 game seconds by default); after you end it the game runs that window and you get the next turn. Nothing you leave undecided happens in between, except the standing orders you set and the automatic behaviour in section 1.

1. Read the turn report: outcome, alerts, events, standing-order receipts and your last notes. Look up only what you need: `status`, `producers`, `sites`, `harvesters`, `spice`, `buildings`, `enemy`, `army`, `map`, `forecast`.
2. Keep every producer and yard busy within your funds. An idle lane is lost time, and income above storage capacity is lost money. A factory builds only what is queued, so give each one enough work for the whole window: queue items now, and put follow-up items in `standing` orders, which are issued one at a time whenever that producer falls idle during the window. `forecast` shows when each producer runs out and what money is left.
3. While income covers less than your factories would spend, money and not queue depth sets what they build, and more factories add nothing. Harvesters raise income only while the spice fields and refineries take them.
4. Route harvesters: send idle or stuck harvesters to spice (`spice` lists 8x8 areas by distance, each with a spice tile to send them to and the enemy near it), move them off fields an enemy covers, and keep refineries near the fields in use.
5. MCVs: pick a site with `sites` (the MCV's id) and `deploy` there. Read the `mcv_deploy` event next turn.
6. Repair producers whose `build_speed` is below 1 when they are not under fire. A power shortage only wears health down slowly: repair it rather than build Windtraps for speed.
7. A big army holding on `repair_prerequisite` means you need a Repair Yard. Order `attack` only when a viable wave (4+ free units, 2000+ value) exists, and check `last_result` next turn instead of repeating the order.
8. Selling is impossible and slabs cost yard time. Commit credits only to buildings you need.
9. Fix every rejected order in the same turn: read its reason, look up what it needs and send a corrected one.
10. End the turn with `end_turn` and short notes: your plan, what you expect by next turn, and what to check then.
