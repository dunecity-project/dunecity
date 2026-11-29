# Formation movement (player and AI)

A group ordered to one point arrives together and spread out in a chosen shape. Without
formations the group moves in single file and piles onto one tile. Branch `feat/formations`
built the Box; branch `feat/formation-shapes` (save 9859, protocol 73) adds the shapes, the
sonic-lane rule, hunting in formation and the panel buttons described first below; branch
`feat/formation-form-up` (save 9861, protocol 75) makes those buttons form the selection up
where it stands.

## Carryall manoeuvres, second set: more Carryalls, squad retreat, raids, defence (2026-11-23; the harvester raid is a default in vanilla Construction Yard starts)

Stefan: "try building more carryalls, try defining when a squad is outnumbers and should retreat and retreat
them, they can either retreat using their own movement or get a carryall if available. also try doing targetted
carryall drops onto enemy harvesters or to undefended parts of the base permimeter of an enemy. also use them to
rush to the defence of a base under attack or to the defence of harvesters under attack", then "also try different
maps. try vanilla maps as well, custom games, etc." **Result: one behaviour earned a default, the Carryall
harvester raid, in the games it won in (vanilla Custom games from a Construction Yard start, Hard and Brutal).
Everything else stays off.** The section below this one is the first set (rear and flank drops, retreat lift,
rescue, ferry); its vanilla results are in the tables here.

### The switches (`[Force Concentration]`, `src/players/QuantBotAirlift.cpp`, state saved from 9896)

| Key | Default | What it does |
|---|---|---|
| `AirliftHarvesterDrop` | **on**, scoped | Every minute at most, two to `AirliftRaidGroup` (4) free, whole vehicles standing within 30 tiles of the base centre are flown beside the nearest enemy harvester that no observed enemy weapon covers (the tactical danger map is 0 on it) and attack it. A raider whose target is gone takes the next uncovered harvester within 20 tiles; after three minutes, or below 40% health, or with nothing left, it goes home, by Carryall when one is free. Scope of the default (`QuantBot::airliftHarvesterDropActive`): Custom game, Hard or Brutal, no city simulation, the house started without a Refinery (a Construction Yard or MCV start), not allied with a human. |
| `AirliftHarvesterDropEverywhere` | off | Test-only: the raid in every Custom game, as rounds 4 to 9 measured it. |
| `AirliftPerimeterDrop` | off | The same raid onto the dearest enemy building that no enemy weapon covers. |
| `SquadRetreat` | off | The posture machine's local withdrawal as a config switch (the test-only fall-back `Y`): a wave outmatched where it stands, 1.3x for 9 s or 2.0x at once (`[Army Recovery] LocalWithdrawBps`, `LocalSevereBps`, `LocalPersistMs`), goes back to the protected rally and relaunches when ready. |
| `SquadRetreatAirlift` | off | Any withdrawing unit 20 tiles or more from its rally takes a free Carryall instead of driving (`withdrawUnit`). |
| `AirliftBaseDefence`, `AirliftHarvesterDefence` | off | A whole defender the scramble picks, 20 tiles or more from the attacker of a building or harvester, is flown to four tiles short of the attacker and gets its ordinary defence order on landing. |
| `AirliftReserve` | 0 | The newest N Carryalls are the army's: the engine's harvester, repair and stall lifts skip them (`GroundUnit::findFreeCarrier`, `RepairYard`), two always stay with the economy. |
| `AirliftCarryalls` | 0 | Up to 12 Carryalls beyond the transport target, bought at the High-Tech Factory from leftover cash after Ornithopters and upgrades. Until 9e03f4262 it raised the transport target itself; see "More Carryalls" below. |

### Settings (all on AWS, `tests/ai/vanilla-match.py`, candidate against `default` in the same games)

| Name | Games played as |
|---|---|
| `dcffa` | His game: 4-player DuneCity free-for-all, generated 160x160 map, Fortress starts, his options, Brutal, 45 min; two candidate and two control houses, all six assignments per seed |
| `vanfort` | The same in the vanilla mod (`rs160-vanilla`) |
| `sizes` | The same on `rs128-dunecity`, `rs192-dunecity` and `rs160-dune2r` |
| `v1v1`, `v1v1b` | Vanilla 1v1 from Construction Yard starts as the Custom Game lobby starts them: Habbanya-Penny, Ergun-Sahij, Sihaya-Chvrches, Tuono-Orac; Hard (`v1v1`) and Brutal (`v1v1b`); 60 min; every seed with the two labels swapped |
| `vffa` | Vanilla 4-player free-for-all from Construction Yard starts: Ergsun-Odenkirk, Sihaya-Bowie; Hard; 60 min |

Score is placement (`tests/ai/match_score.py`); a cell is the candidate's paired score difference with its 95%
bootstrap interval; bold is an interval that excludes 0. A 1v1 difference runs from -2 to +2.

### Round 4 (source 167f740d1): the second set as first built

The arms with "air", the raids and the defence arms also set `AirliftCarryalls=4` and `AirliftReserve=4`;
`fleet6` and `fleet10` are extra Carryalls alone; `reserve` is 4 + 4 with no manoeuvre.

| Arm | dcffa (96) | vanfort (48) | sizes (72) | v1v1 (48) | vffa (48) |
|---|---|---|---|---|---|
| fleet6 | -0.141 (-0.30..+0.03) | -0.014 (-0.25..+0.21) | -0.059 (-0.24..+0.13) | **-1.333 (-1.71..-0.92)** | **-0.366 (-0.58..-0.14)** |
| fleet10 | -0.142 (-0.29..+0.01) | -0.042 (-0.26..+0.18) | -0.028 (-0.21..+0.15) | **-1.750 (-2.00..-1.50)** | **-0.417 (-0.66..-0.19)** |
| reserve | -0.086 (-0.24..+0.07) | -0.097 (-0.33..+0.15) | -0.010 (-0.19..+0.18) | **-1.375 (-1.71..-0.96)** | **-0.396 (-0.60..-0.18)** |
| squad-retreat (ground, 1.3x) | +0.007 (-0.15..+0.17) | +0.104 (-0.15..+0.35) | +0.009 (-0.18..+0.20) | +0.125 (-0.42..+0.71) | -0.006 (-0.26..+0.23) |
| squad-retreat-200 (ground, 2.0x) | +0.058 (-0.09..+0.22) | +0.056 (-0.19..+0.29) | +0.008 (-0.17..+0.20) | +0.167 (-0.38..+0.75) | +0.096 (-0.15..+0.34) |
| squad-retreat-air | -0.075 (-0.24..+0.09) | -0.069 (-0.31..+0.18) | -0.029 (-0.19..+0.14) | **-1.417 (-1.75..-1.00)** | **-0.374 (-0.59..-0.18)** |
| squad-retreat-200-air | -0.080 (-0.24..+0.08) | -0.069 (-0.32..+0.18) | -0.015 (-0.19..+0.18) | **-1.333 (-1.71..-0.92)** | **-0.332 (-0.57..-0.09)** |
| harvester raid | -0.066 (-0.23..+0.09) | **-0.266 (-0.49..-0.02)** | -0.085 (-0.27..+0.10) | +0.083 (-0.50..+0.62) | -0.118 (-0.37..+0.15) |
| perimeter raid | **-0.234 (-0.39..-0.08)** | **-0.403 (-0.61..-0.18)** | **-0.250 (-0.42..-0.08)** | -0.208 (-0.75..+0.33) | **-0.570 (-0.78..-0.35)** |
| base defence | -0.141 (-0.29..+0.01) | -0.056 (-0.29..+0.18) | -0.054 (-0.24..+0.13) | **-1.208 (-1.62..-0.75)** | **-0.541 (-0.73..-0.36)** |
| harvester defence | -0.073 (-0.24..+0.09) | -0.083 (-0.32..+0.14) | -0.109 (-0.29..+0.08) | **-1.542 (-1.83..-1.21)** | **-0.460 (-0.67..-0.27)** |
| both defences | -0.138 (-0.29..+0.02) | -0.056 (-0.29..+0.18) | -0.073 (-0.24..+0.10) | **-1.333 (-1.71..-0.92)** | **-0.477 (-0.66..-0.28)** |

The first set on the vanilla settings (round 5, same source; these arms set `AirliftCarryalls=3`):

| Arm | v1v1 (48) | vffa (48) | vanfort (48) |
|---|---|---|---|
| rear drop | **-0.583 (-1.08..-0.04)** | -0.076 (-0.30..+0.15) | -0.035 (-0.27..+0.20) |
| flank drop | **-1.083 (-1.50..-0.58)** | **-0.271 (-0.50..-0.04)** | -0.125 (-0.38..+0.11) |
| retreat lift | -0.375 (-0.88..+0.17) | -0.233 (-0.48..+0.00) | +0.007 (-0.24..+0.26) |
| rescue below 25% | **-0.667 (-1.17..-0.12)** | -0.085 (-0.31..+0.14) | -0.031 (-0.28..+0.21) |
| ferry | -0.375 (-0.92..+0.17) | -0.168 (-0.41..+0.08) | -0.056 (-0.31..+0.21) |
| three more Carryalls alone | -0.542 (-1.04..+0.00) | -0.049 (-0.30..+0.22) | -0.032 (-0.28..+0.21) |

**More Carryalls, as first built, were the largest effect in the whole study, and it was a loss.** In vanilla 1v1
from a Construction Yard, 3, 6 and 10 extra Carryalls scored -0.54, -1.33 and -1.75. `AirliftCarryalls` was added
to the transport target, and that target is a capacity requirement that outranks army and economy spending
(`QuantBotBuild.cpp`, the "transport" capital candidate). Every arm that carried the setting inherited the loss,
which is why the round-5 numbers of the first set on `v1v1` say little about the manoeuvres themselves. From
Fortress starts, where the house is rich from the first minute, the same setting cost -0.01 to -0.14. Fixed in
9e03f4262: the extra aircraft are a leftover purchase at the High-Tech Factory only.

### Round 7 (source 9e03f4262): the fix, and the raid and defence without extra fleet or reserve

`plain` arms set only the manoeuvre's own switch. `fleet6` is the fixed leftover purchase. The other arms still
reserve four Carryalls.

| Arm | v1v1 (96) | v1v1b (48) | vffa (96) | dcffa (96) | vanfort (48) |
|---|---|---|---|---|---|
| fleet6, leftover purchase | +0.125 (-0.27..+0.50) | +0.042 (-0.54..+0.58) | +0.048 (-0.12..+0.21) | -0.032 (-0.19..+0.13) | -0.028 (-0.26..+0.22) |
| harvester raid, plain | +0.208 (-0.17..+0.62) | **+0.667 (+0.17..+1.17)** | +0.006 (-0.17..+0.18) | -0.063 (-0.22..+0.10) | -0.076 (-0.31..+0.17) |
| harvester raid, 4 + reserve 4 | +0.062 (-0.33..+0.46) | +0.000 (-0.58..+0.58) | **-0.201 (-0.36..-0.02)** | -0.115 (-0.26..+0.03) | -0.069 (-0.32..+0.17) |
| squad-retreat (ground, 1.3x) | +0.083 (-0.29..+0.46) | -0.167 (-0.71..+0.38) | +0.153 (-0.02..+0.32) | +0.065 (-0.10..+0.23) | -0.011 (-0.26..+0.23) |
| squad-retreat-200 (ground) | -0.042 (-0.44..+0.33) | -0.250 (-0.79..+0.29) | +0.039 (-0.13..+0.21) | +0.021 (-0.13..+0.18) | -0.042 (-0.28..+0.21) |
| squad-retreat-air, reserve 4 | **-0.521 (-0.88..-0.15)** | **-1.083 (-1.50..-0.58)** | **-0.379 (-0.53..-0.22)** | -0.077 (-0.21..+0.06) | -0.069 (-0.31..+0.18) |
| both defences, plain | -0.104 (-0.48..+0.27) | -0.333 (-0.83..+0.25) | **-0.276 (-0.43..-0.12)** | -0.037 (-0.18..+0.10) | -0.050 (-0.29..+0.19) |
| both defences, reserve 4 | **-0.812 (-1.17..-0.44)** | **-1.000 (-1.42..-0.50)** | **-0.460 (-0.60..-0.29)** | **-0.180 (-0.32..-0.03)** | -0.049 (-0.29..+0.19) |

### Rounds 8 and 9: the harvester raid replicated, and the rest of the default rule

Round 7 was 40 comparisons, so its one win could be chance. Round 8 replayed that comparison alone on fresh seeds
(8301 to 8324), 192 games each:

| Arm | v1v1b Brutal | v1v1 Hard | vffa Hard |
|---|---|---|---|
| harvester raid, plain | **+0.458 (+0.19..+0.73)** | **+0.542 (+0.27..+0.81)** | +0.035 (-0.08..+0.16) |
| squad-retreat (ground, 1.3x) | +0.115 (-0.17..+0.40) | +0.042 (-0.24..+0.29) | +0.091 (-0.04..+0.21) |

Round 9, Fortress 1v1 duels (`tests/ai/formation-duel.py`, sizes 128, 160, 192, all three house pairs):

| Check | Games | Difference (95%) | Verdict |
|---|---|---|---|
| raid v default, Hard | 144 | -0.194 (-0.47..+0.10) | level |
| raid v default, Brutal | 144 | -0.181 (-0.50..+0.12) | level |
| raid `/weak` v none, paired with default `/weak` v none | 108 | +0.312 (+0.19..+0.44) | beats |

In the winning games a raiding house flew 18 to 19 raids and 64 to 67 units a game, lost 0.5 to 0.6 of them in
the air and about 10 waiting for a Carryall, and built about 4 more Carryalls than its opponent (21.7 v 17.1 on
Brutal, 16.5 v 12.8 on Hard) with no setting asking for them; probably the raids keep its Carryalls busy and the
transport target's queue rule orders more, which was not checked.

### Decisions

- **Harvester raid: default on, in the scope it won in.** The rule is met: the interval is above 0 (Hard and
  Brutal, replicated), it is not worse on Brutal, on Fortress (level) or `/weak` (better). Its Fortress estimates
  are all negative, though (-0.19, -0.18 in duels, -0.08 and -0.06 in the vanilla and DuneCity free-for-alls), so
  the default does not reach Fortress starts: it needs a house that started without a Refinery. City games from a
  Construction Yard start were not played (the harness plays bundled maps in the vanilla mod only), so city games
  do not get it either. Easy and Medium were not played and do not get it.
- **Squad retreat on the ground: off.** Seventeen of its twenty-three estimates are positive and none is conclusive
  (best: +0.153 (-0.02..+0.32) and +0.091 (-0.04..+0.21) on `vffa`). If there is an effect it is below +0.1.
- **Retreat by Carryall, defenders flown in: off.** Without the reserve they are level to negative (defence
  plain loses on `vffa`); with it they lose.
- **Carryall reserve: off.** It takes transport from the harvesters: every reserve arm loses on the vanilla
  Construction Yard maps.
- **More Carryalls: off.** Bought from leftover cash they change nothing measurable (+0.13, +0.04, +0.05, -0.03,
  -0.03).
- **Perimeter raid: off.** It loses in four of five settings, and the candidate house kills less (68,003 v
  83,179 on `dcffa`).
- **First set on vanilla maps: off**, as in the DuneCity free-for-all; flank and rear drops lose there too.

Limits: bot against bot only. The scoped default was confirmed against an explicit off in round 10 (below in
`HANDOVER.md`). The manoeuvres still have no fixture probe; their evidence is the per-house counts in the match
tables (`tests/ai/airlift-report.py`), the config unit test and the gates. Evidence:
`~/Documents/projects/outputs/carryall-manoeuvres-20261123/` (`r4` to `r10`; `tables-*.md` and `matrix-*.md` are
the tables above with every count; `make-tables.py`, `make-matrix.py` and `submit-r*.sh` regenerate them). The
first `r4`/`r5` submissions of `van1v1` and `vanffa` named two maps by file name instead of the harness's short
name and were refused for those maps; `v1v1` and `vffa` are the complete reruns and the only ones quoted.

## Mass Carryall manoeuvres (2026-11-23; five switches, all default off; save 9894)

Stefan: "get the ai to test different mass carry all drop movements - to retreat or to attack. could be behind
enemy or to the side flanking or a rescue etc. also would make carryalls more valuable to have". **Result: none of
them beats the control in his game, three variants of the drops lose, so every switch stays off.** QuantBot's
Carryalls do what they did before: harvesters, repair trips, stalled units.

### What QuantBot did with Carryalls before

It never ordered one. Every combat lift came from the engine: a unit sent to a Repair Yard asks for a Carryall
(`GroundUnit::doRepair`), a unit that fails three paths or stands still for 30 s asks for one (`UnitBase::
finishPathRequest`, `tryLongStallCarryallRescue`), and a repaired unit is flown back (`RepairYard`). The fleet target
is sized for harvesters and Repair Yards (`QuantBotBuildPolicy::carryallTarget`). In the games below a control house
that survives 45 minutes builds 16 to 21 Carryalls and loses 11 to 13 of them.

### The switches (`[Force Concentration]`, Custom games only, `src/players/QuantBotAirlift.cpp`)

A Carryall carries one unit, so everything is flown in sorties: each pass orders one unit per free Carryall, and a
unit is only ordered while a Carryall is free to book (one without a booking would drive to the drop point alone).
A lift is the engine's own Carryall request, the code a player's drop order runs. Units under a lift order are held
like a split group (`forceHeld`): no rally or regroup orders. The state is saved (`QuantBot::saveAirlift`, 9894) and
each switch is in the multiplayer config hash when on.

| Key | What it does |
|---|---|
| `AirliftRearDrop` | Within 90 s of a wave's launch, the dearest whole vehicles of the wave (at most half, at most `AirliftGroup`, default 6) are flown to the nearest standable ground out of observed enemy reach on the far side of the enemy base centre, 8 to 32 tiles out. They wait there until all are down (or 45 s after the first) and the ground wave is within 18 tiles of the base (at most 150 s), then hunt towards the base centre. |
| `AirliftFlankDrop` | The same, square to the approach, on whichever side has ground nearer the base. Both on: they take turns. |
| `AirliftRetreatLift` | While the wave is outmatched where it stands (the posture machine's sustained local verdict, read before the default-off withdrawal switch masks it), wave members under enemy fire are flown to the protected rally, dearest first, and leave the wave. |
| `AirliftRescue` | A vehicle under enemy fire, 15 tiles or more from home, is flown to the rally when it is below `AirliftRescueHealth` percent (default 50) without a repair trip, or (`AirliftRescueCutOff`, default on) has no friendly fighter within 6 tiles. Two orders a pass. |
| `AirliftFerry` | A whole wave member 25 tiles or more farther from the enemy base than the wave's nearest third, and not under fire, is flown to safe ground beside that third and hunts on. |
| `AirliftCarryalls` | 0 to 6 Carryalls on top of the transport target (default 0). |

Only whole units are flown to attack: a Carryall that picks up a damaged unit without a target takes it to a Repair
Yard instead (`Carryall::pickupTarget`). For a retreat or rescue that is the wanted result.

### Measurement

`tests/ai/vanilla-match.py --ffa default@airlift-<arm>,default --control default`: Stefan's 4-player DuneCity
free-for-all (generated 160x160 map, Fortress starts with 20,000-credit armies and 40,000-credit cities, his game
options, four QuantBot Brutal, 45 game minutes), two houses with the manoeuvre and two control houses in every game,
all six assignments of 16 seeds (9101 to 9116): 96 games an arm, 1,440 games, on AWS. Score is placement
(`tests/ai/match_score.py`); the difference is the candidate houses' mean score minus the control houses' in the
same game, with its 95% bootstrap interval. Overlays are `tests/ai/play-styles/airlift-*.ini`; the arms without
"no fleet" also set `AirliftCarryalls=3` (`-big`: 6, and `AirliftGroup=12`). Round 1 is source 64104487a (a drop
needed two free Carryalls and took at most a third of the wave), round 2 is 485291f04 (one free Carryall, at most
half), round 3 is aa0dd1b7e. "Fired" is the share of candidate house-games in which it happened at least once; the
counts are per candidate house-game. "Lost in the air" died with their Carryall; "lost waiting" died after the order
and before the Carryall came. Carryalls built and lost are candidate / control and include the fleet of a house
that was eliminated.

| Round | Arm | Games | Fired | Times | Units lifted | Lost in the air | Lost waiting | Carryalls built | Carryalls lost | Score difference (95%) | Games timed out | Verdict |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | rear | 96 | 39% | 0.9 | 5.0 | 0.02 | 0.0 | 8.6 / 7.8 | 7.9 / 7.8 | -0.037 (-0.20..+0.14) | 22% | level |
| 1 | flank | 96 | 41% | 1.3 | 7.2 | 0.03 | 0.0 | 8.7 / 8.0 | 8.2 / 7.8 | -0.017 (-0.20..+0.16) | 15% | level |
| 1 | retreat | 96 | 19% | 0.2 | 0.8 | 0.00 | 0.0 | 9.0 / 8.1 | 8.4 / 7.8 | -0.020 (-0.20..+0.16) | 14% | level |
| 1 | retreat, no fleet | 96 | 18% | 0.2 | 0.9 | 0.00 | 0.0 | 7.4 / 7.6 | 7.3 / 7.7 | +0.014 (-0.15..+0.17) | 4% | level |
| 1 | rescue | 96 | 94% | 172.1 | 119.7 | 0.26 | 43.7 | 9.6 / 8.7 | 9.4 / 7.9 | -0.150 (-0.31..+0.01) | 17% | level |
| 1 | rescue, no fleet | 96 | 96% | 157.6 | 106.5 | 0.20 | 41.8 | 8.3 / 9.0 | 8.9 / 8.3 | -0.135 (-0.29..+0.01) | 20% | level |
| 1 | three more Carryalls, no manoeuvre | 96 | - | - | - | - | - | 8.8 / 8.0 | 8.1 / 7.8 | +0.002 (-0.17..+0.18) | 12% | level |
| 2 | rear | 96 | 64% | 1.4 | 7.9 | 0.03 | 0.0 | 11.2 / 11.0 | 10.6 / 9.5 | -0.072 (-0.23..+0.09) | 32% | level |
| 2 | flank | 96 | 71% | 1.8 | 9.9 | 0.03 | 0.0 | 10.5 / 11.5 | 10.5 / 10.2 | -0.211 (-0.36..-0.06) | 34% | **loses** |
| 2 | rear, 12 units | 96 | 64% | 1.4 | 13.2 | 0.01 | 0.0 | 11.6 / 10.5 | 10.6 / 9.8 | -0.174 (-0.34..-0.01) | 25% | **loses** |
| 2 | flank, 12 units | 96 | 69% | 1.6 | 15.9 | 0.06 | 0.0 | 11.9 / 11.7 | 10.8 / 10.4 | -0.220 (-0.36..-0.07) | 30% | **loses** |
| 2 | rescue below 25% health only | 96 | 97% | 109.3 | 39.5 | 0.05 | 69.5 | 11.7 / 10.2 | 10.7 / 10.1 | -0.013 (-0.15..+0.14) | 16% | level |
| 2 | rescue of cut-off units only | 96 | 97% | 106.7 | 79.9 | 0.33 | 11.4 | 12.6 / 10.2 | 11.8 / 9.7 | -0.083 (-0.24..+0.08) | 25% | level |
| 3 | ferry | 96 | 47% | 31.2 | 31.0 | 0.01 | 0.0 | 12.8 / 10.8 | 10.7 / 10.3 | -0.057 (-0.23..+0.11) | 26% | level |
| 3 | ferry, no fleet | 96 | 48% | 23.0 | 22.8 | 0.03 | 0.0 | 10.3 / 9.8 | 9.9 / 9.4 | +0.013 (-0.14..+0.18) | 20% | level |

Houses alive at a time-out, candidate / control, were within four points of each other in every arm (`report.txt`
in each round's folder has the column).

### Why each stays off

- **Rear and flank drops lose, and lose more the more they carry.** Flying is safe (0.01 to 0.06 units lost in the
  air per house-game) and the group lands where it is sent. But the units it takes are the dearest of the wave, and
  they fight apart from it: in round 2 a candidate house killed 9,000 to 16,000 credits less than a control house
  (flank 73,946 v 87,004). In round 1 a drop fired in 40% of house-games with 5 to 7 units and was level; the
  round 2 rear drop with 8 units is still level (-0.07); with 10 to 16 units in 64 to 71% of house-games it loses. This agrees with the split and flank waves S and T
  ("Concentrating force", above): one concentrated wave is better.
- **A rear drop often has nowhere to land.** These bases sit on the map's rim. In round 2, where one free
  Carryall was enough, "no ground" was the commonest refusal of a rear drop (41 to 58 attempts a house-game); in
  round 1 it was "no two free Carryalls" (47).
- **The retreat lift hardly happens.** The local-defeat verdict held for 9 passes a house-game and in 7 of them no
  Carryall was free; 0.8 units a house-game were flown out. Its score is the control's.
- **The rescue fires constantly and does not pay.** 107 to 172 lifts a house-game. With the 50% threshold the
  house fights less (kill value 56,699 v 62,922, loss value 54,782 v 63,634) and scores -0.15, its interval
  touching 0. Below 25% health most die before the Carryall comes (69.5 of 109). Neither narrower variant is
  better than the control.
- **The ferry is safe and makes no difference.** 23 to 31 units a house-game flown up to the wave's front, 0.01
  to 0.03 of them lost in the air, score level.
- **More Carryalls do not pay.** `AirliftCarryalls=3` alone built 0.8 more Carryalls a house-game (2.3 more for a
  house that survives), scored +0.002 (-0.17..+0.18), and in the manoeuvre arms the extra aircraft were lost at
  about the rate they were built.

Limits: one setting (his 4-player DuneCity free-for-all, Fortress, Brutal). Vanilla Construction Yard starts, 1v1
and Hard were not played in these three rounds (they were later: round 5 in the section above), and since nothing passed the first half of the default rule the Fortress, Brutal and
`/weak` "not worse" runs were not needed. With 96 games an interval is about +-0.17 wide, so an effect smaller than
that would not show. The manoeuvres have no fixture probe of their own; the evidence that they do what the table
says is the per-house counts above (`tests/ai/airlift-report.py`), the config unit test (`[ai][config][airlift]`)
and the gates. Evidence: `~/Documents/projects/outputs/carryall-manoeuvres-20261123/` (`dc-ffa`, `dc-ffa-r2`,
`dc-ffa-r3`: per-arm `games.csv`, `houses.csv`, `summary.txt`; `report.txt` and `airlift-report.txt` per round;
`smoke1` to `smoke3` are the local four- and eight-game batches that showed the first version of the drops almost
never found two free Carryalls).

## Scenario tests: vanilla Construction Yard starts and troop-formation benchmarks (branch `test/formation-scenarios`)

Stefan: "think of some more tests we can do on troop formations and run them. also make sure you are
playing some vanilla games from a construction yard start". Code: 1.0.844 (BWFCQ default, protocol
79). Data: `docs/formation-results/scenarios/<experiment>/`. In git: `games.csv` per experiment,
`houses.csv` for vanilla-match runs, `waves-by-shape.csv` for duels (`formation-duel.py --export`),
`bench/bench.csv` and the bench's printed tables in `bench/report.md`; the raw `samples.csv` and
`waves.csv` (23 MB) stay out of git. Scores are from the first label's side; 95% intervals are bootstrap
(2,000 resamples of games, fixed seed); time-outs go to the side 1,000+ credits ahead on killed value.
**Scoring note:** every score in this file uses the legacy rule (1 win, 0 loss, adjudicated time-outs,
interval above 0.5). The harnesses now score by placement: +1 first ... -1 last, time-outs a negative
draw (-0.25 in a 1v1), default rule = paired difference against the control above 0
(`docs/ai-play-styles.md` section 7). `--scoring legacy` reprints the numbers below. Section 7.3 there
re-scores rounds 4 and 5 and the FFA: round 5's UVX `/weak` gain (+0.120 below) is +0.06 (-0.09..+0.20)
under the placement score, so it no longer passes the rule.

### Harnesses

- `tests/ai/vanilla-match.py` (new; probe `tests/ai/vanilla-match.inc`, `run-campaign-balance.py
  --match-sides`): a bundled `data/maps/multiplayer` map started as the lobby starts it - the map's own
  MCV/Construction Yard, starting units and credits (2,000 on most maps, 1,500 on 32x32/64x64), its tech
  level, the lobby's default game options (harvester limit unlimited; the probe keeps fog off) - every
  house on its own team. Labels as in `formation-duel.py` (`none` = rules before protocol 78,
  `none+BWFCQ` = the 1.0.844 default) or `ai` (AI Player of the difficulty). The engine assigns starts
  from the match seed, so every 1v1 seed is played twice with the labels swapped between the same two
  houses. `--pairs x:y` (1v1, `--all-houses`), `--ffa x,y` (4P: Harkonnen, Atreides, Ordos, Sardaukar, all
  six 2+2 partitions per seed). Writes `games.csv`, `houses.csv` (place, elimination time, force
  counters), `samples.csv` (every house every game minute: credits, army, harvesters, structures,
  factories, kill/loss value), `waves.csv`; `--report` prints the tables below. 80 game minutes per game.
- `tests/units/run-formation-bench.py` (new; `tests/units/formation-bench.inc`): two fixed armies on a
  generated 96x48 map (open sand, a canyon - a 2-tile mountain wall with a 5-tile gap - or staggered 2x2
  mountain pillars), no bases or AI. Army A (Atreides) gets the real player attack-move
  (`Game::issuePositionOrder`) in a shape or with formations off, or engine Hunt (`hunt`, how AI waves move);
  army B (Ordos) area-guards (`hold`) or attack-moves at A at once (`attack`). 12 trials per cell with
  seeded, jittered starts that are the same for every shape (paired). Measures value lost each side,
  survivors, contact and resolve time, A's members firing within 10 s of A's first shot, the spread of A
  crossing the map's middle line, seconds per member standing blocked before contact (not forming up, no
  target; meaningless for `hunt`, whose units always hold a target), and for the air bench (three
  Ornithopters hunting A) the 'thopters shot down and A's anti-air members that fired at them.
  `--trace-s N` logs every member of A every N s.
- `formation-duel.py` gained label flag `E` (below; `I` since the 1.0.846 merge, where `E` stays round 5's
  remembered-army estimate - this section's labels and data record it as `E`); `run-campaign-balance.py` no longer fails when the
  worktree's git directory is unreadable (provenance only).

### A. Vanilla games from a Construction Yard start

**1v1, BWFCQ v previous rules** (maps Habbanya-Penny 128x128, Ergun-Sahij 128x64, Tuono-Soolin 51x128,
Sihaya-Pip 128x31, X-Factor 32x32; seeds 8101-9212 Hard, 8101-8606 Brutal; all three house pairs):

| Pairing | Games | Score | 95% CI | Elim. W-L / time-outs | Win / loss min (median) |
|---|---|---|---|---|---|
| BWFCQ v none, Hard | 360 | **0.562** | 0.51-0.61 | 201-155 / 4 | 40.3 / 41.7 |
| BWFCQ v none, Brutal | 180 | **0.600** | 0.53-0.67 | 107-71 / 2 | 39.8 / 40.2 |
| Hard per map: Penny 0.528, Ergun-Sahij 0.500, Soolin 0.549, Pip 0.667 (0.56-0.78), X-Factor 0.569 | 72 each | | | | |

Start and house decide most CY games: of 180 Hard seed/house pairs 122 split 1-1 (each label won with the
same start); of the decided pairs BWFCQ swept 39, the old rules 15 (Brutal 20 v 3). Economy is the same
until the first fights (Hard, mean per live house, credits / army / harvesters): minute 10 736 / 4,348 /
9.1 v 686 / 4,385 / 9.2; minute 20 6,770 / 18,759 / 34.6 v 7,025 / 20,363 / 35.3; minute 30 16,767 /
26,782 / 51 v 15,687 / 26,931 / 53. BWFCQ's first wave goes 2.3 minutes earlier (15.5 v 17.8 min) with
fewer members; games end at a median 40 minutes, almost none times out at 80.

**Small and long thin maps** (64x64 Face Off, Great Divide, Broken Mountains; 128x31 Habbanya-Sammy,
Sihaya-Lauper, Tuono-Restal, Tuono-Servalan; Hard, 36 games each): overall **0.494** (0.43-0.56, 252
games); Great Divide 0.611, Servalan 0.583, Restal 0.556, Face Off 0.528, Broken Mountains 0.458, Sammy
0.417, **Sihaya-Lauper 0.306 (0.17-0.44)** - the one map where BWFCQ clearly loses (none swept 8 house/seed
pairs, BWFCQ 1). Traced (seed 8101, AI log): each BWFCQ house sent its first wave at 9.1-9.6 minutes with
12-15 units (4.5-5.2k), lost it in the enemy base, sent one more and then defended for the rest of the
game (69 and 207 base scrambles), its army held at 5-9k while the old rules' first wave went at 13 minutes
with 30-35 units and the army grew to 20k. On every CY map BWFCQ's first wave is earlier and smaller and
trades worse in its first minute (kill / loss: Lauper 282 / 1,621, survivors 1.7 of 18; old rules 2,385 /
1,656): the 60% readiness (Q) sends the opening wave into a base still building its defence.

**E, opening readiness (default since protocol 81, `[Force Concentration] OpeningReadiness`, label flag
`I` since the 1.0.846 merge - `E` in this section's tables and data):** a house that *started without an army able to
launch a wave* (initial military value below the house threshold at the configured readiness - every CY
start measured; not a Fortress start) holds its *first* ground wave for full (100%) readiness; from the
first wave on, 60% as before (`ForceConcentrationPolicy::openingReadiness`, `QuantBot::openingReadinessPercent`,
also used for the bundling readiness). Measured as first built (opening hold for every house, no start
condition) - identical to the start-gated rule on all 12 CY maps, whose starting armies (0-3,900) are all
below 60% of the threshold:

| Pairing (CY, 12 maps, Hard) | Games | Score | 95% CI | Elim. W-L / time-outs |
|---|---|---|---|---|
| BWFCQE v BWFCQ | 432 | **0.565** | 0.52-0.61 | 243-183 / 6 |
| BWFCQE v none | 432 | **0.573** | 0.53-0.62 | 244-178 / 10 |
| BWFCQE v BWFCQ, Lauper / Pip | 36 / 36 | 0.778 / 0.722 | 0.64-0.89 / 0.56-0.86 | |

The first wave goes at 16.3 minutes with 24 members and trades 3.90 in its first minute (BWFCQ 13.9 min,
2.95); army at minute 30 19.9k v 17.6k. Without the start condition E **loses Fortress duels** (BWFCQE v
BWFCQ, Fortress + 20k armies: Hard 108 0.352 (0.26-0.44), Brutal 36 0.278 (0.14-0.42); v none 0.769 against
BWFCQ's 0.870): on 160/192 maps the 21k starting army is below the full threshold (24k), so E delays the
opening strike - the tempo loss that sank L. Hence the start condition: with it a Fortress house (21k
start against a 60% strike of 12-14.4k) keeps BWFCQ exactly.

**The start-gated rule, built and measured (code of 37f195b2, march fix included):**

| Pairing | Games | Score | 95% CI | Elim. W-L / time-outs | Notes |
|---|---|---|---|---|---|
| Fortress duels, BWFCQE v BWFCQ, Hard (128/160/192, seeds 7101-7606) | 36 | 0.500 | 0.33-0.67 | 9-9 / 18 | `full_readiness` 0 on both sides; all 18 label-swapped pairs identical: E is inert |
| Fortress duels, BWFCQE v BWFCQ, Brutal (same maps and seeds, `fe1`) | 36 | 0.500 | 0.33-0.67 | 14-14 / 8 | 0.50 at every size: E is inert at Brutal too |
| CY set, BWFCQE v BWFCQ, Hard (5 maps, seeds 8101-8606, all house pairs) | 180 | **0.561** | 0.48-0.63 | 101-78 / 1 | Pip 0.722; first wave 18.8 v 15.4 min, trade 3.90 v 3.33 |
| CY set, BWFCQE v BWFCQ, Brutal | 180 | **0.572** | 0.49-0.64 | 103-77 / 0 | Pip 0.750, Soolin 0.611, Penny 0.444; first wave 20.3 v 15.9 min, trade 4.22 v 3.28 |
| CY set, Hard + Brutal | 360 | **0.567** | 0.52-0.61 | 204-155 / 1 | |

With the 432 games of the ungated rule on 12 CY maps (0.565, identical rule on CY starts) and Fortress duels
unchanged, E became the default: `QuantBotConfig::force.openingReadiness` (optional INI key
`[Force Concentration] OpeningReadiness`, code default on, hashed), in the configured force bits like F, C,
B and W; protocol 81, save unchanged (`customWave.launched` and the initial military value were saved already).

**4-player FFA** (Habbanya-Archer, Ergsun-Odenkirk, Sihaya-Bowie; Hard; seeds 8101-8404; two BWFCQ and two
old-rules houses, all six seatings; 72 games, 144 houses per label; place 1 = last standing, survivors at
80 minutes share the top places):

| Map | BWFCQ mean place / wins / eliminated | none mean place / wins / eliminated |
|---|---|---|
| Ergsun-Odenkirk | 2.38 / 16 / 30 | 2.62 / 6 / 38 |
| Sihaya-Bowie | 2.27 / 15 / 31 | 2.73 / 8 / 40 |
| Habbanya-Archer (mostly time-outs) | 2.49 / 1 / 8 | 2.51 / 2 / 9 |
| **All** | **2.38 / 32 / 69** | 2.62 / 16 / 87 |

Place score of BWFCQ (1 first, 0 last) 0.541 (0.50-0.58); 24 of 72 games had two or more houses alive at
80 minutes; decided games ended at a median 55.5 minutes. (Placement score: BWFCQ +0.006 v none -0.152,
difference +0.16 (-0.01..+0.33), level.)

**Against the classic AI Player (Hard)**, same five 1v1 maps, 180 games each: BWFCQ **0.983** (0.96-1.00,
177-3, wins at a median 19.4 min), old rules 0.989 (178-2, 22.6 min). All five losses are on 32x32
X-Factor (an early rush). The new default does not lose to the classic AI and wins faster.

### B. Troop formations

**Micro-benchmark (player shapes, `bench/report.md` has every cell).** Net value = B lost - A lost per
trial; "v off" the paired difference against formations off with its 95% interval.

| Open sand, A attack-moves | B holds: best shape, net v off | B attacks back: best shape, net v off |
|---|---|---|
| tanks 10 v 10 | Pincer/Echelon/Column +525 to +550 (all >0) | Box +1,725 (+1,100 to +2,325); every shape +1,200-1,725; Hunt +1,075 |
| mixed 10 v 10 | Column +1,975, all shapes +1,800-1,975; Hunt +1,125 | Pincer +1,750, all +1,175-1,750 |
| sonic mix v mixed | Pincer/Staggered +338 | Column +1,262 (+600 to +1,988) |
| light (quads/trikes) v tanks | Pincer +279, Echelon +242; Box -300 | Box/Column ~+300 |
| tanks v light | Box +2,196 (A wins 12/12 v off 2/12) | all +60 to +350 (A loses either way) |
| big 22 v 22 | Pincer +2,112, Box only +300 (A wins 6/12) | Pincer +4,062 (+1,975 to +6,275) |

- Meeting the enemy in formation pays most when the enemy comes at you unformed: every shape beats off and
  Hunt by 1-4k in "B attacks back". Members firing within 10 s of contact: 70-100% in formation against
  20-60% off; the price is later contact (form-up and the slowest member's pace).
- Against a holding enemy the shapes still trade better (trade 5-9 v 2-3) but **big formations were slow**:
  22-unit Box/Pincer/Column on open sand made contact after 137-214 s against 49 s off, and through the
  canyon gap Box and Pincer never reached B in 300 s (0/12), Column 6/12, Staggered 8/12, Echelon 1/12
  (off 12/12). Obstacles: Box 0/12, Staggered 12/12. Fixed in protocol 81 ("Bug" below).
- Per army: Pincer for big mixed armies and for light units; Column or Box for mixed armies; Box for heavy
  against light; with sonic tanks Pincer (keeps the lanes clear); through a canyon 10-unit groups do best
  in Column/Staggered (light v hold: Column/Staggered 12/12, Box 7/12, Pincer 6/12).
- **Air** (4 tanks, 3 launchers, 4 rocket troopers marching 85 tiles under three hunting 'thopters): Box
  shot down most (1,450 of 1,800, 0.58 left, net v off +912 (+75 to +1,904)), Pincer +646, Staggered +438;
  Column worst (-442); Hunt is no defence (350 shot down). A formation keeps the launchers and troopers
  within reach of each other (6.5-7 of the 7 fire at air in every shape). Tanks alone cannot hurt 'thopters
  (0-200 of 1,800 in any shape).

**Bug: a large formation's march jammed (fixed, protocol 81).** The bench has a march measure since:
`formed_s` (the end of the form-up) and `march_tps` (A's mean x progress from then to contact) against
`pace_tps` (the slowest member's speed on sand, 0.62 tiles/s for the big army's siege tanks). Traces
(`--trace-s 1`, now with each member's next step, path length and pending path request) found two jams,
not a slow pace - the open-sand march itself runs at about the pace once the members are in place:

1. *Order inversion in a file.* A member that fell behind its place (`March::Recover`) whose next step was
   a mate keeping the pace (a launcher in the tank row ahead of it) waited behind it (`marchesWith`) for
   the whole march: it could never close the gap, so the group held for it every few seconds (big Column on
   open sand: 7 tiles spread, 0.25 tiles/s). Now a recovering member routes round a mate keeping the pace
   (`marchesWith` is false for that pair, so the route planner goes round it too); it still queues behind a
   mate that is recovering itself.
2. *Holders blocking a chokepoint.* Members through the canyon gap held there for the ones still behind
   them, and those could not get through the gap the holders stood in - a permanent deadlock (Pincer 0/12).
   Now a holding member with a next step counts as a marching mate (planned through, waited behind), and
   `FormationOrders::update()` makes a holder whose tile is the next step of a waiting mate keep the pace
   for that cycle, along a file of holders.

The first fix written alone (2 without 1) made open-sand Box/Column/Pincer slower (laggards then waited
behind the very holders); 1 alone left the canyon deadlock (Pincer 0/12). Both together, bench re-run
(`--terrains open canyon obstacles --comps big mixed tanks`, every shape, 12 paired trials;
`bench/march-before.csv` on 1.0.844 movement, `bench/march-after.csv` on protocol 81), big army, B holds:

| Terrain | Shape | March / pace (median) | Reached B | Contact s (median) | Contact change, paired (95% CI) | A wins |
|---|---|---|---|---|---|---|
| open | Box | 52% → 66% | 12/12 → 12/12 | 214 → 175 | -42 (-70 to -17) | 6 → 11 |
| open | Pincer | 81% → 83% | 12/12 → 12/12 | 137 → 135 | -5 (-12 to +1) | 12 → 12 |
| open | Column | 60% → 81% | 12/12 → 11/12 | 170 → 140 | -13 (-33 to +10) | 10 → 11 |
| open | Staggered | 91% → 91% | 12/12 → 12/12 | 111 → 111 | -2 (-7 to +1) | 12 → 12 |
| open | Echelon | 79% → 85% | 12/12 → 12/12 | 142 → 125 | -23 (-41 to -9) | 11 → 12 |
| canyon | Box | 22% → 48% | 4/12 → 10/12 | 228 → 201 | -61 (-91 to -24) | 0 → 6 |
| canyon | Pincer | 18% → 46% | 0/12 → 11/12 | none → 205 | -84 (-98 to -66) | 0 → 3 |
| canyon | Column | 50% → 63% | 9/12 → 12/12 | 181 → 168 | -50 (-83 to -22) | 6 → 12 |
| canyon | Staggered | 57% → 64% | 8/12 → 11/12 | 151 → 145 | -41 (-80 to -9) | 8 → 11 |
| canyon | Echelon | 31% → 47% | 8/12 → 8/12 | 221 → 195 | -24 (-51 to +9) | 1 → 5 |
| obstacles | Box | 11% → 38% | 5/12 → 9/12 | 251 → 256 | -17 (-37 to +1) | 0 → 0 |
| obstacles | Pincer | 50% → 53% | 10/12 → 11/12 | 186 → 185 | -11 (-48 to +22) | 10 → 10 |
| obstacles | Column | 47% → 45% | 9/12 → 10/12 | 201 → 207 | +5 (-22 to +31) | 4 → 3 |
| obstacles | Staggered | 67% → 73% | 12/12 → 12/12 | 143 → 132 | -7 (-16 to +2) | 12 → 12 |
| obstacles | Echelon | 47% → 48% | 11/12 → 10/12 | 205 → 193 | +0 (-29 to +28) | 5 → 8 |

(Contact: no contact counts as 300 s. Off marches at 107-113% of the pace - its faster members do not wait.)
All cells pooled, paired contact change: big/hold -25.0 s (-32.8 to -17.2), march +10% of pace (+7 to
+13); big/attack -0.2 s; mixed/hold +1.7 s (-0.2 to +3.7); mixed/attack 0.0; tanks/hold -1.6 s (-6.6 to
+2.8); tanks/attack +0.1 - the 10-unit armies are unchanged (the bench is chaotic per trial: running a
different shape list changes a trial's outcome, so single cells move by a few seconds either way). Open
sand traces of the fixed Box march at 94% of the pace once formed. What remains: (a) a big group's form-up
takes 30-65 s (Box 57 s: the last members thread into a packed 4x6 block), against 49 s to contact for
formations off; (b) through the canyon gap and the pillars the formation re-forms behind every obstacle
(Hold waits for members 3+ tiles behind), 38-73% of the pace. Neither is a jam; both follow from the
one-speed rules. Formations off are untouched. Player formation movement changes (and AI waves only with a
configured `WaveFormation` shape): protocol 81, save unchanged.

**Approach shapes after bundling** (Fortress duels as round 4, Hard, 108 games each, all house pairs):

| Pairing | Games | Score | 95% CI | Elim. W-L / time-outs | Wave kill / loss 60 s | Wave survival |
|---|---|---|---|---|---|---|
| Staggered+BWFCQ v BWFCQ | 108 | **0.796** | 0.72-0.87 | 69-10 / 29 | 3.07 v 1.46 | 62% v 33% |
| Column+BWFCQ v BWFCQ | 108 | **0.741** | 0.66-0.82 | 61-14 / 33 | 2.86 v 1.69 | 58% v 36% |
| Box+BWFCQ v BWFCQ | 108 | **0.731** | 0.65-0.81 | 63-9 / 36 | 2.98 v 1.49 | 60% v 35% |

Every shape lost to plain Hunt before bundling; launched from the bundle (one body, short approach) a
formation approach that breaks on contact beats BWFCQ clearly in Fortress duels: waves arrive 50-57% in
formation and trade twice as well.

**Re-measured on the fixed march (code 37f195b2; Fortress on the MacBook Pro runner, CY on the mini and
the MacBook Air runner, digest parity with the mini checked):**

| Pairing v BWFCQ | Fortress Hard (108) | Fortress Brutal (36) | CY Hard (180) | CY Brutal |
|---|---|---|---|---|
| Staggered+BWFCQ | **0.861** (0.80-0.93), 72-6 / 30 | **0.861** (0.72-0.97), 29-1 / 6 | 0.511 (0.44-0.59), 90-87 / 3 | **0.428** (0.36-0.49), 180 games, 77-103 |
| Column+BWFCQ | **0.741** (0.65-0.81), 60-12 / 36 | **0.806** (0.67-0.92), 24-3 / 9 | 0.506 (0.43-0.58), 89-88 / 3 | 0.472 (0.40-0.54), 180 games, 84-95 / 1 |

(CY Brutal: all 360 games - seeds 8101-8303 from the Air, 8404-8606 from the mini; the last 60 of
`ac1-brutal-mini` finished during the 1.0.846 merge with the probe built before it, all rows complete, no
failed games.) **Decision: no approach default.** The rule was
"the best shape becomes the QuantBot default only if it beats BWFCQ with its 95% interval above 0.5 on
Fortress Hard and is not worse on CY and Brutal". Staggered, the best on Fortress, is clearly worse on
Construction Yard starts at Brutal (structures lost 29.4 v destroyed 22.8 per game): with a Fortress army
the shaped approach wins the big opening battles, from a CY start the slower, formed-up approach of small
early Brutal waves loses. Column is level on CY and not clearly worse at Brutal but is not the best shape;
WaveFormation stays None. A QuantBot-only `[Force Concentration] ApproachFormation` (shape for waves
launched from the bundle, AI Player and campaign AI unaffected - they read WaveFormation too) was written
and passed its probe, then dropped with this result. Worth trying next: the approach shape only from the
second wave on, or only when the wave's value exceeds the opening army (Fortress-like fights).

**Small map 64 (Random Skirmish Fortress duels)**: BWFCQ v none 36 games 0.583 (0.42-0.74), 20-14 / 2 - not
distinguishable. Long thin maps (128x31 CY above): Pip 0.667, Servalan 0.583, Restal 0.556, Sammy 0.417,
Lauper 0.306 - the bundle point a quarter of the way along a 128-tile strip is no problem in itself; the
losses there come from the early 60% waves (E fixes Lauper: 0.778).

### C. The 1.0.846 merge: opening readiness (I) with the round 5 defence (UVX)

`test/formation-scenarios` merged `integrate/feature-batch` (1.0.845: UVX default, footprint rule, save
9864; then the Windows crossplay fixes). The merged default is BWFCQ + UVX + I (opening readiness, label
flag `I` - `E` stays round 5's estimate). Protocol 81, save 9864. Checks on the mini, merged code, Hard
(data `docs/formation-results/scenarios/merge-846/`; time-outs adjudicated as elsewhere):

| Check | Games | Score | 95% CI | Reference |
|---|---|---|---|---|
| Fortress duels, BWFCQUVXI v none (`m846h`, all house pairs) | 108 | **0.889** | 0.82-0.94 | 1.0.845 BWFCQUVX v none 0.926 (0.87-0.97); `full_readiness` 0 in all 108: I inert with a Fortress army |
| `/weak` duels, BWFCQUVXI/weak v none (`m846w`) | 108 | **0.417** | 0.33-0.51 | 1.0.845 0.426 (0.33-0.52); merged code with I off (`m846w0`) 0.343 (0.25-0.44) |
| CY start, 12 maps, seeds 8101-8303, all house pairs, BWFCQUVXI v BWFCQUVX (`m846cy`) | 216 | **0.519** | 0.45-0.59 | pre-merge BWFCQE v BWFCQ (`op1`) on the same 216 games 0.583 (time-outs 1/2); Lauper 0.778, Pip 0.722 |
| CY control, BWFCQI v BWFCQ (`m846cyc`, 72 of those games) | 72 | 0.597 | 0.49-0.71 | `op1` on the same games 0.653 (time-outs 1/2) |

Neither side broke: the defence keeps its `/weak` and Fortress results, and I still holds the first wave on
CY starts (first wave 17.2 v 14.3 min) and still wins against plain BWFCQ. Against a UVX opponent its edge
looks smaller (0.519 v 0.583 on the same games, within noise): while the remembered enemy army outnumbers
it a UVX house no longer sends small waves into the enemy base, part of what I fixed. With a halved
(`/weak`) Fortress army I applies too (the start is below a 60% wave: `full_readiness` in all 36 first
games) and is neutral to slightly positive there.


## Concentrating force on attack and defence (branch `feat/ai-blob-waves`)

Stefan: "keep working on formations. we need to optimise how the ai concentrates forces on attack and
defense". Everything before this (shapes, fighting in formation, Blob waves and their variants) lost to
None on Hard; the open problem was that after contact the members engage one at a time (9-11% within
10 s). This round looks beyond formations: how strong bots and players win army fights.

### Research: how bots and doctrine concentrate force

- **Lanchester's square law** (F. W. Lanchester, *Aircraft in Warfare*, 1916, ch. V "The Principle of
  Concentration. The N-Square Law", [archive.org](https://archive.org/details/aircraftinwarfar00lancrich)):
  with aimed fire, strength grows with the square of the numbers. Blue 1,000 meeting Red's 500 + 500 one
  after the other loses about 134 in the first fight and 293 in all; met together, the two Reds are a
  match. Stanescu, Barriga & Buro, "Using Lanchester Attrition Laws for Combat Prediction in StarCraft"
  (AIIDE 2015, [PDF](https://cdn.aaai.org/ojs/12780/12780-52-16297-1-2-20201228.pdf)) fit an exponent of
  1.56 for StarCraft battles and note that focus fire is the same law at the micro level: killing a unit
  sooner removes its gun sooner. *For QuantBot:* a wave that arrives in pieces fights several small
  battles it loses; both arriving together and focus fire should pay.
- **UAlbertaBot** (StarCraft BW, [CombatCommander.cpp](https://github.com/davechurchill/ualbertabot/blob/master/UAlbertaBot/Source/CombatCommander.cpp),
  [Squad.cpp](https://github.com/davechurchill/ualbertabot/blob/master/UAlbertaBot/Source/Squad.cpp)):
  every combat unit is in one main attack squad; each 10 frames it simulates the local fight (SparCraft,
  300 px around the unit nearest the target) and regroups on a predicted loss, at the squad unit nearest
  the target that is not within 400 px of an enemy (a forward point, not home), with 100 frames of
  hysteresis. Defence: 2 defenders per enemy unit, nearest first. Targeting: threats before buildings.
  Its simulation scripts are NOK-AV: Churchill, Saffidine & Buro, "Fast Heuristic Search for RTS Game
  Combat Scenarios" (AIIDE 2012, [PDF](https://cdn.aaai.org/ojs/12527/12527-52-16049-1-2-20201228.pdf)):
  attack the enemy with the highest damage per hit point and never one already assigned lethal damage -
  "the only script ... that exhibits true collaborative behaviour" and the best tested.
- **Steamhammer** ([Squad.cpp](https://github.com/kant2002/steamhammer/blob/master/Steamhammer/Source/Squad.cpp),
  [CombatCommander.cpp](https://github.com/kant2002/steamhammer/blob/master/Steamhammer/Source/CombatCommander.cpp)):
  the squad is split into clusters; a cluster not near the enemy joins the nearest cluster closer to the
  goal, only the lead cluster advances; attack/retreat by simulation smoothed with an exponential average
  (0.15, attack at 0.5); never retreat near its own firing defences or base. Defence is sized by weighted
  enemy strength (2 per medium, 4 per heavy unit), starts at 19 tiles and ends at 29.
- **PurpleWave** ([JudgmentModifiers.scala](https://github.com/dgant/PurpleWave/blob/master/src/Information/Battles/Types/JudgmentModifiers.scala)):
  reluctant to leave a fight it has entered, patient before starting one ("patience will tend to let us
  gather more force"), fights harder near home; engages in arcs facing the threat.
- **sharpy-sc2** ([default_micro_methods.py](https://github.com/DrInfy/sharpy-sc2/blob/develop/sharpy/combat/default_micro_methods.py),
  [zone_attack.py](https://github.com/DrInfy/sharpy-sc2/blob/develop/sharpy/plans/tactics/zone_attack.py),
  [zone_defense.py](https://github.com/DrInfy/sharpy-sc2/blob/develop/sharpy/plans/tactics/zone_defense.py)):
  attacks at 1.2x the known enemy power; only a group holding 75% of the army's power attacks, the others
  join it; retreats when the local enemy x0.8 matches it within 18 tiles; defence sends 1.5x the attackers'
  power, nearest first; focus fire scores damaged high-value targets, +3 for the current target, x0.1 when
  lethal damage is already assigned.
- **OpenRA squad AI** (also the Dune 2000 mod; [SquadManagerBotModule.cs](https://github.com/OpenRA/OpenRA/blob/bleed/OpenRA.Mods.Common/Traits/BotModules/SquadManagerBotModule.cs),
  [GroundStates.cs](https://github.com/OpenRA/OpenRA/blob/bleed/OpenRA.Mods.Common/Traits/BotModules/Squads/States/GroundStates.cs),
  [AttackOrFleeFuzzy.cs](https://github.com/OpenRA/OpenRA/blob/bleed/OpenRA.Mods.Common/Traits/BotModules/Squads/AttackOrFleeFuzzy.cs)):
  all idle units go once there are `SquadSize` (d2k 6/8/10) + random 0-30; the leader waits until every
  unit is within units/3 cells; attack or flee by fuzzy rules on relative health, power and speed; never
  flees with an own building within 10 cells. Defence: every idle base unit that can reach the attacker
  joins one protection squad, and squads within 15 cells retarget onto it.
- **Age of Empires II** ([strategic numbers](https://airef.github.io/strategic-numbers/sn-details.html)):
  attack groups gather to a gather point before tasking (`sn-attack-group-gather-spacing` 4,
  `sn-group-form-distance` 20); 75% of soldiers attack; outside the town 50% of the units within 25 tiles
  answer an attack. No primary source for AoE IV's AI was found.
- **Command & Conquer: Red Alert** ([TEAM.CPP](https://github.com/electronicarts/CnC_Remastered_Collection/blob/master/REDALERT/TEAM.CPP),
  [HOUSE.CPP](https://github.com/electronicarts/CnC_Remastered_Collection/blob/master/REDALERT/HOUSE.CPP)):
  scripted teams hold until laggers more than 2 cells away catch up, start only at full strength and
  regroup at a safe repair building at a third of their strength - but the skirmish attack is the
  counter-example, each armed unit hunting on its own with 75% probability (a trickle).
- **Spring / BAR (CircuitAI)** ([MilitaryManager.cpp](https://github.com/rlcevg/CircuitAI/blob/barbarian/src/circuit/module/MilitaryManager.cpp),
  [DefendTask.cpp](https://github.com/rlcevg/CircuitAI/blob/barbarian/src/circuit/task/fighter/DefendTask.cpp)):
  new attackers wait in a defend task until their power reaches the strongest enemy group's; defence near
  the base accepts up to 4x the threat. No primary source for Total War's battle AI was found.
- **Doctrine.** US Army FM 3-90 ([ch. 2](https://www.globalsecurity.org/military/library/policy/army/fm/3-90/ch2.htm)):
  "piecemeal commitment subjects the smaller committed forces to defeat in detail"; the defender masses
  the effects of its combat power and counterattacks with its reserve ([ch. 8](https://www.globalsecurity.org/military/library/policy/army/fm/3-90/ch8.htm)).
  ADP 3-0 ([PDF](https://irp.fas.org/doddir/army/adp3_0.pdf)): interior lines let a central reserve reach
  any threatened point sooner than the attacker can switch.

### What QuantBot does today (code read)

- **Attack.** Every 90 s (`AttackTimerMs`) `attack()` checks the house's military value against
  `AttackThresholdPercent` of the military limit (Custom Hard: the global 0.40; Brutal: its own 0.25) and
  the outnumbered dispatch gate (hold while the observed enemy front is 1.5x ours, unless 80% of the limit
  is healthy and deployable). `launchGroundHunt()` then sends the whole available ground army - every
  fighter not repairing, defending or escorting - once it is worth the difficulty's threshold (Hard 0.30,
  Brutal 0.25 of the limit) and a viable main wave (6 units, 3,000 credits). `AttackForceMilitaryValueRatio`
  (Hard 0.5, Brutal 0.6) is the share of the ground army an Easy/Medium Custom wave commits; the Hard/Brutal
  whole-army dispatch does not use it. Each member gets engine Hunt: it walks at its own speed to the
  nearest visible enemy anywhere and shoots the nearest target (no focus fire).
- **Defence.** A hit on one of our buildings (or an attacker in range of one, re-checked every unit pass)
  calls `scrambleWholeArmyToDefend` (Custom Hard/Brutal, since 1.0.832): the threat is the attacker plus the
  visible enemy fighters within 8 tiles of the building; the nearest free troops - wave members hunting
  elsewhere included - within a band of 12 tiles + 1 per 500 credits of threat (at most 40) are sent until,
  with the troops already fighting there, they are worth 1.25x the threat; each hunts its way to the
  building's nearest point at its own speed. Workers and other contacts get the district response
  (`scrambleUnitsAndDefend`: the same 1.25x, debounced per 8x8-tile district for 2 s). The army posture
  recalls the tracked wave to the protected shelter on strategic attrition, a core attack or a local
  1.3x disadvantage for 9 s, and colony guards hold threatened colonies while recovery is active.

### Candidates (test-only switches)

`QuantBot::forceVariantOverride` (duel label flags in upper case) and two more Blob bits
(`blobVariantOverride`, lower case); none is set by the game, saved or hashed. Rules as pure functions in
`include/players/ForceConcentrationPolicy.h` (`ForceConcentrationPolicyTestCase.cpp`), the code in
`src/players/QuantBotForce.cpp`, `scrambleWholeArmyToDefend` and `QuantBotBlob.cpp`.

| Flag | Candidate (task item) | Rule as built |
|---|---|---|
| `F` | focus fire (c) | Every unit pass each hunting ground fighter (wave member or base defender) takes the best enemy in its weapon range: fighters, then turrets, then workers, then buildings (walls never), fewest hit points first, lowest id; it leaves a target it can still shoot only for a better class or 75% of its hit points. |
| `N` | focus fire, attack value without overkill (c) | NOK-AV: the target with the most damage per hit point (weapon damage / reload x1000, cross-multiplied), fighters first; a target already assigned a lethal volley by the units shooting it is skipped; units in object-id order; switch only out of reach, when overkilled, for a better class or a third more value. |
| `C` | coordinated engage after contact (b) | A wave member that is not fighting walks (hunt-toward) to the nearest fight of its army within 24 tiles - a hunter of ours shooting an armed enemy in its reach - unless its own target is no further than the fight + 4 tiles. |
| `P` | pool defenders by strength (h) | The threat counts enemy fighters within 12 tiles of the attacked building (not 8); the defence sends 2x it (not 1.25x), nearest first, from up to 40 tiles whatever the threat. |
| `H` | recall raiders on a real base attack (i) | When the troops within the band cannot reach the requirement, the nearest troops beyond it - the raiding army - come home for it; a raid the troops nearby can answer recalls nobody. |
| `M` | gather defenders outside the fight (h) | Defenders sent from more than 14 tiles muster 8 tiles from the building on their side of it, out of enemy reach, and engage together at 75% there, on contact, or after 15 s. |
| `L` / `Q` | larger, rarer / smaller, more frequent waves (f) | Wave readiness (and the house attack threshold) at 150% / 60%. |
| `s` (Blob) | consolidate near the enemy (a) | No gather at home: the blob marches in one leg to a staging point 12 tiles short of its objective, outside observed enemy reach; only an armed enemy in reach releases it on the way; at the staging point it waits for the rest (quorum, or the slowest member's travel time, at most 120 s) and then attacks all at once. |
| `e` (Blob, with `s`) | engage only with local superiority (d) | At the staging point the party attacks only if its power is 1.5x the visible enemy fighters and turrets within 12 tiles of the objective; else it holds up to 60 s, and waves launched meanwhile join it. |
| `/weak` (label) | defence scenario | Half of that side's starting army is removed (every second ground fighter by id) before the first cycle. |

### Results (duel harness, None as control)

Hard 1v1, Random Skirmish mirrored maps 128/160/192, Fortress + 20,000-credit armies, seeds 7101 7202
7303 7404 7505 7606, one house pair per seed, both sides: 36 games per pairing, 40 game minutes,
time-outs adjudicated on a 1,000-credit unit trade. Raw data `docs/formation-results/force/games.csv`,
`waves-by-shape.csv`; printed reports `report-p2.md`, `report-p1.md`. Reproduce:
`formation-duel.py --results <dir> --tag p2 --pairs "none+F:none,..." --sizes 128 160 192 --seeds 7101 7202 7303 7404 7505 7606 --report`.

**Tag `p2`** (code: this branch after merging `fix/ai-regression-all-vs-atreides` a70f8666 - house
withdrawals off by default, front battery 8-12 - and `perf/headless-sim`; the None baseline changed
with that merge, so only `p2` decides). Wave columns are the candidate's waves; None's waves in the same
games engaged 7-9% within 10 s and traded 3.0-4.2 killed/lost in the first minute.

| Candidate v None (Hard) | Games | Score | 95% CI | Elim. W-L / time-outs | Contact s | Engaged ≤10 s | Killed / lost 60 s | Structures lost / destroyed per game | Home kill / loss | Win min |
|---|---|---|---|---|---|---|---|---|---|---|
| F focus fire | 36 | 0.583 | 0.42-0.75 | 18-7 / 11 | 40 | 8% | 2.96 | 51.8 / 65.8 | 0.36 | 31.6 |
| N attack value, no overkill | 36 | 0.472 | 0.31-0.64 | 11-7 / 18 | 33 | 8% | 3.76 | 45.3 / 41.8 | 0.51 | 28.2 |
| C converge after contact | 36 | 0.500 | 0.33-0.67 | 9-12 / 15 | 34 | 9% | 3.29 | 53.7 / 37.5 | 0.48 | 31.8 |
| FC | 36 | **0.611** | 0.44-0.78 | 12-8 / 16 | 35 | 9% | 4.58 | 33.6 / 45.2 | 0.36 | 31.4 |
| NC | 36 | 0.528 | 0.36-0.69 | 12-6 / 18 | 39 | 8% | 3.11 | 43.1 / 40.8 | 0.39 | 31.1 |
| P pool defenders 2x | 36 | 0.528 | 0.36-0.69 | 11-8 / 17 | 36 | 8% | 3.68 | 41.9 / 48.2 | 0.44 | 34.6 |
| H recall raiders | 36 | 0.528 | 0.36-0.69 | 10-9 / 17 | 37 | 8% | 3.53 | 42.5 / 45.2 | 0.41 | 34.0 |
| PH | 36 | 0.528 | 0.36-0.69 | 11-10 / 15 | 36 | 8% | 3.68 | 41.8 / 48.1 | 0.44 | 34.6 |
| M muster defenders | 36 | 0.500 | 0.33-0.67 | 10-10 / 16 | - | - | - | 44.9 / 44.9 | 0.42 | 34.0 |
| Q smaller waves (60%) | 36 | 0.556 | 0.39-0.72 | 17-8 / 11 | - | - | - | 28.7 / 60.8 | 0.38 | 32.4 |
| none/retreat (attack, fall back, reform) | 36 | 0.486 | 0.32-0.65 | 9-11 / 16 | - | - | - | 44.9 / 41.7 | 0.44 | 36.1 |
| blob+s staged near the enemy | 36 | 0.500 | 0.33-0.67 | 10-10 / 16 | - | - | - | 52.6 / 44.0 | 0.39 | 34.0 |
| blob+se staged, superiority | 36 | 0.500 | 0.33-0.67 | 10-10 / 16 | - | - | - | 53.1 / 44.1 | 0.40 | 34.3 |

("-": in `report-p2.md`.) How often the rules fired per game: F 1,433 target switches, N 961, C ~5,000
converge orders, P 45 pooled defenders, H 11 recalled raiders, M 4.2 musters, staged parties 0.7-0.9
(contact with an armed enemy releases almost every staged blob before it reaches its staging point;
the superiority hold fired 0.2 times a game).

**Tag `p1`** (pre-merge baseline, withdrawals still on; stopped after 20-23 games per pairing when the
regression fix landed): L (waves at 150% readiness) 0.000 in 8 games (0-3 eliminations, 5 time-outs,
-50,924 value per game) - the only clear result, so it was dropped; every other candidate 0.40-0.68 with
intervals across 0.5 (Q 0.682, H 0.591, F 0.565, blob+vs 0.400). Not used for the decision.

**What the games show.** Nothing separates from None in 36 games. Focus fire with convergence (FC) is
the best point estimate (0.611, first-minute trade 4.58 against None's 3.44 in the same games, 34 of our
structures lost per game against 45 destroyed), and focus fire alone wins the most eliminations (18-7),
but both intervals reach below 0.5. Convergence alone does not change how members engage (9% within 10 s
against 8%): the members it redirects are those not yet fighting, and they still arrive at their own
speed. The defence rules fire (P sends 45 defenders a game, H recalls 11 raiders) but do not move the
home trade (0.41-0.44 against 0.36-0.51 for the others). Staging near the enemy almost never stages.

**Decision: no change to the QuantBot default; `WaveFormation` stays None and every candidate stays a
test-only switch** (`forceVariantOverride`, Blob bits `s`/`e`), because no candidate's 95% interval is
above 0.5 on Hard. Protocol 77 / save 9862 unchanged by this round (no production AI decision changed).

**Not done in this round (request budget):** the 108-game confirmation and the Brutal 36 of FC and F
(the next step: `--pairs "none+FC:none,none+F:none" --all-houses` and `--difficulty brutal`), the
`/weak` defence scenario (built and smoke-tested, not run), and Stefan's three new ideas from the parent
(squad-centre bundling of idle troops as before 1.0.602, why big waves lose, a two-angle split attack).
On L, the only evidence is `p1`: fewer attacks in 40 minutes and -50,924 value per game; its cause was
not traced in replays.

(The `p2` decision above is superseded by round 3 below.)

### Round 3: confirmation, Stefan's ideas, defence, and the new default (protocol 78)

Same harness and maps (Hard unless stated, sizes 128/160/192, seeds 7101-7606; "108 games" =
`--all-houses`, every seed with all three house pairs). Raw data and printed reports:
`docs/formation-results/force/round3/` (`games.csv`, `waves-by-shape.csv`, `report-*.md`). Tags: `p3`
confirmation, `p4` Stefan's ideas, `p5` combinations, `h1` head-to-head against FCQ, `b1`/`b2` Brutal,
`d1` defence. Code: this branch with the new test-only flags (unflagged games bit-identical to before,
checked with the probe digest).

New test-only flags (`QuantBot::forceVariantOverride`, rules in `ForceConcentrationPolicy.h`, code in
`QuantBotForce.cpp`, `bundleUnit` called from the unit pass, the gate in `launchGroundHunt`):

| Flag | Idea | Rule as built |
|---|---|---|
| `B` | squad bundling (Stefan) | The idle reserve (ground fighters not hunting, defending, repairing, escorting or human-controlled) gathers at a forward rally a quarter of the way from the house's assembly point to the observed enemy base (the pre-1.0.602 75%/25% rally, observed bases only), re-chosen every 30 s or when it becomes unsafe; at most 12 orders per pass, units already inside the radius or walking are left alone. Bundled units keep no role, so base defence takes them as before. |
| `O` (with B) | old squad centre | The closer of that rally and the army's centre of mass (every ground fighter, hunters included) - the v1.0.520 `moveToOptimalSquadPosition` rule. |
| `W` (with B) | launch from the bundle | A ready wave launches only once 70% of its value stands in the bundle; re-checked every 5 s, at most 60 s late. |
| `S` | two-angle attack | The wave splits in two value halves (by which release point each member is nearer) that walk in Area Guard to release points 14 tiles from the objective at +-45 degrees off the approach (90 degrees apart); both then hunt towards the objective at once when 75% of each group has arrived, when 25% of one group is already fighting (the other hunts towards that fight), or after 120 s. |
| `T` | main force + flank | As S with 70% head-on and 30% from 90 degrees (the nearer side). |

Results (score from the first side; engaged = members engaging within 10 s of contact; trade = value
killed / lost in the first minute after contact; contact = median seconds from launch):

| Candidate v None | Games | Score | 95% CI | Elim. W-L / time-outs | Engaged ≤10 s | Trade 60 s | Contact s | Verdict |
|---|---|---|---|---|---|---|---|---|
| F | 108 | 0.588 | 0.49-0.68 | 45-24 / 39 | 8% | 3.63 | 39 | not distinguishable |
| FC | 108 | 0.546 | 0.45-0.63 | 33-31 / 44 | 9% | 4.30 | 40 | not distinguishable |
| Q (60% waves) | 108 | 0.611 | 0.52-0.69 | 54-22 / 32 | 9% | 3.74 | 58 | beats None |
| **FCQ** | **108** | **0.750** | **0.67-0.83** | 62-12 / 34 | 9% | 4.13 | 56 | **beats None** |
| FCQ, Brutal | 36 | 0.833 | 0.69-0.94 | 23-3 / 10 | | | | beats None |
| Q, Brutal | 36 | 0.667 | 0.50-0.81 | 17-8 / 11 | | | | not distinguishable |
| B | 36 | 0.611 | 0.44-0.78 | 17-9 / 10 | 11% | 3.90 | 21 | not distinguishable |
| O | 36 | 0.750 | 0.61-0.89 | 18-3 / 15 | 10% | 4.51 | 21 | beats None |
| BW | 36 | 0.722 | 0.58-0.86 | 18-4 / 14 | 10% | 4.16 | 19 | beats None |
| BFC | 36 | 0.681 | 0.53-0.82 | 17-5 / 14 | 11% | 4.32 | 20 | beats None |
| BWFC | 36 | 0.722 | 0.56-0.86 | 21-3 / 12 | 12% | 4.75 | 21 | beats None |
| L (150% waves) | 36 | 0.431 | 0.28-0.58 | 5-16 / 15 | 7% | 4.44 | 22 | not distinguishable |
| LBW | 36 | 0.569 | 0.40-0.72 | 11-10 / 15 | 9% | 4.85 | 13 | not distinguishable |
| LFC | 36 | 0.306 | 0.17-0.47 | 4-16 / 16 | 7% | 3.74 | 26 | loses to None |
| S | 36 | 0.556 | 0.39-0.72 | 13-11 / 12 | 8% | 3.19 | 34 | not distinguishable |
| T | 36 | 0.444 | 0.28-0.61 | 9-13 / 14 | 9% | 2.95 | 29 | not distinguishable |
| SFC | 36 | 0.528 | 0.36-0.69 | 12-10 / 14 | 8% | 3.42 | 31 | not distinguishable |
| TFC | 36 | 0.611 | 0.44-0.75 | 16-7 / 13 | 9% | 3.43 | 35 | not distinguishable |
| OFCQ | 36 | 0.806 | 0.67-0.92 | 26-2 / 8 | 11% | 3.98 | 35 | beats None |
| OWFCQ | 36 | 0.694 | 0.53-0.83 | 22-3 / 11 | 9% | 3.83 | 30 | beats None |
| SFCQ | 36 | 0.639 | 0.47-0.81 | 21-6 / 9 | 9% | 3.34 | 47 | not distinguishable |
| **BWFCQ** | **108** | **0.852** | **0.78-0.92** | 74-3 / 31 | 11% | 4.40 | 33 | **beats None** |
| BWFCQ, Brutal | 36 | 0.944 | 0.86-1.00 | 29-0 / 7 | | | | beats None |
| OFCQ v FCQ | 36 | 0.583 | 0.42-0.75 | 18-10 / 8 | 11% | 2.51 | 32 | not distinguishable |
| **BWFCQ v FCQ** | **108** | **0.750** | **0.67-0.82** | 64-14 / 30 | 14% | 3.11 | 27 | **beats FCQ** |

(None's own waves in these games: engaged 8-10% within 10 s, first-minute trade 1.7-3.6, contact 23-40 s.)

**Why big waves (L) lose.** Not piecemeal arrival - L's waves are the most cohesive (67% survive, 4.4
trade). L scales the house attack threshold with the wave: on 128 maps Hard needs 30,000 of military
value (150% of 20,000) where the starting army is ~21,000, so L skips the opening strike, the enemy's
starting army hits L's base first, and L's army - bled by defending (traced game 128/7101: 21,350 at
1.3 min, 6,900 at 9 min, at most 29,570) - stays below 30,000 for 20 minutes; it attacked once in 33
minutes and lost (the None mirror attacked at 1.3 min with 72 units). Over the 36 `p4` games L launched
3.4 waves a game against None's 7.5, its first at a median 19.9 minutes (None 10.7), and lost 55
structures a game (None 28). Tempo, not cohesion: the enemy keeps the initiative while L waits.
Bundling helps big waves (LBW 0.569, its own structure losses 35) but they still trail; focus fire
does not (LFC 0.306).

**Split attacks (S, T).** Rarely reach their release points: in a traced game both splits were released
early because one group met the enemy army on the way (25% fighting), so the other group arrived
later - the piecemeal fight they were meant to avoid. Contact comes later (34-47 s), the first-minute
trade is worse (2.95-3.43 against 3.6-4.5 for one body), and no split variant separates from None;
splitting FCQ costs it (SFCQ 0.639 v FCQ 0.750). One concentrated wave is better.

**Squad bundling (B/O/W).** Stefan's idea works: the reserve standing a quarter of the way forward
shortens the next wave's walk (contact 19-21 s against 33-56 s) and waves leave as one body (W: 46-58
members a wave). B alone is not distinguishable (0.611), O and BW beat None in 36 games, and bundling
on top of FCQ is the best rule measured: BWFCQ 0.852 in 108 Hard games, 0.944 in 36 Brutal, and 0.750
(0.67-0.82) head-to-head against FCQ in 108 games. Engaged within 10 s rose only to 11-14%; what
bundling buys is a shorter, single approach, not simultaneous engagement.

**Defence (`/weak`, the side starts with half its army, against plain None; per game, first side):**

| Candidate (weak side) | Score | 95% CI | Structures lost | Structures destroyed | Home kill / loss | Wins |
|---|---|---|---|---|---|---|
| None | 0.333 | 0.19-0.50 | 53.2 | 25.1 | 0.49 | 4 |
| P | 0.333 | 0.19-0.50 | 53.4 | 25.4 | 0.52 | 4 |
| H | 0.333 | 0.19-0.50 | 53.5 | 25.4 | 0.48 | 4 |
| PH | 0.333 | 0.19-0.50 | 53.6 | 25.5 | 0.53 | 4 |
| M | 0.333 | 0.19-0.50 | 53.7 | 24.9 | 0.51 | 4 |
| B | 0.361 | 0.22-0.53 | 51.9 | 40.9 | 0.32 | 8 |
| O | 0.389 | 0.22-0.56 | 52.9 | 24.7 | 0.51 | 3 |
| FC | 0.361 | 0.22-0.53 | 51.5 | 13.5 | 0.48 | 2 |
| FCQ | 0.250 | 0.11-0.39 | 60.8 | 24.3 | 0.50 | 3 |
| BWFCQ | 0.333 | 0.19-0.50 | 55.0 | 40.7 | 0.50 | 6 |

36 games each. The weak base survived (not eliminated) in 18 games with None, P, PH and FC, 17 with H,
M, O and BWFCQ, 20 with B, 18 with FCQ - no rule separates: the defence rules (P, H, M) do not
change the outcome of a half-army start, and none of the attack rules makes defence better. FCQ is the
one to watch: as the weak side it scores 0.250 (8 points under None, intervals overlap) and loses 61
structures a game - most likely (not traced) because its smaller, earlier waves leave the already
outnumbered base emptier.

**Decision (applied): the QuantBot default is FCQ** - focus fire, converging on fights and waves at 60%
readiness, new optional `[Force Concentration]` keys in QuantBot Config (`FocusFire`, `Converge`,
`WaveReadinessPercent`; code defaults true, true, 60; hashed). It meets the rule: 108 Hard games
0.750 (0.67-0.83), Brutal 0.833 (0.69-0.94), `quantbot_all_against_atreides` 6/6 (31.9 27.8 31.4 31.4
33.9 27.9 minutes against 34.0 31.9 32.2 31.7 32.8 32.8 before). `WaveFormation` stays None. No saved
state (focus fire and converging are stateless per pass); protocol 78, save 9862. The duel harness sets
the override for every label, so `none` in the duels stays the previous rules.

**Next: BWFCQ.** It is better (above) but bundling has state between passes (the bundle point, its
30 s clock and the gate's wait), so as a default it needs those in the save (9863, gated), a real-engine
probe for bundling and the gate, and the all-against-Atreides match - not done in this round (request
budget). Its defence result is no worse than None's (0.333). Test-only until then. (Done in round 4.)

### Round 4: BWFCQ made shippable and the default, launcher kiting, defence (protocol 79, save 9863)

Same harness, maps and seeds as round 3. Data and printed reports: `docs/formation-results/force/round4/`
(`games.csv`, `waves-by-shape.csv`, `report-r4h.md` Hard, `report-r4b.md` Brutal, `report-r4d.md`
defence, `report-r4hd.md` Hard with D; 468 games).

**Launcher kiting with the force rules on.** `quantbot_launcher_kiting` had set the force override to 0
because focus fire gives a hunting launcher an unforced attack order. The real conflict: focus fire and
converging run in `concentrateForces()` before the unit pass, so a launcher with an enemy already in its
close band got an attack (or hunt-toward) order that cleared its path and destination, and the escape
then had to re-order it in the same pass (or, with the path queue stressed, the attack order stood and the
launcher fought at point-blank range). Fix: `closeThreatWhileHunting()` (the escape's own threat search,
bounded tile box, nearest then lowest id) is split out of `escapeCloseThreatWhileHunting()`, and
`concentrateForces()` skips every hunter it returns a threat for - the pass belongs to the escape. A
launcher standing off again is an ordinary hunter and takes the focus target. The probe now runs with
the production rules and checks: an escaping launcher gets the forced step and no focus-fire order (the
focus counter does not move), and standing off it takes the damaged tank in range rather than the
healthy one and its rockets land on it (2 shots, hit within 750 cycles, Hard and Brutal); a tank beside a
non-launcher hunter may be given as an unforced attack (focus fire) but nothing is kited. The fixture
fixes the launcher's facing at the start of the escape section for both difficulties (a 180-degree turn
costs two of its eight passes).

**2026-11-04 launcher spacing accepted ON (unreleased).** Hashed and INI-round-tripped
`[Force Concentration] LauncherKiteExtraDistance=2` increases only Launcher/EliteLauncher
spacing: the per-order movement cap is **2 → 4 tiles**, while the Hunt stand-off is
`enemy weapon range + 2 → +4`, still capped at the launcher's own firing range.
`=0` is the exact previous spacing policy; `=1` is also supported, and INI input is
bounded to 0..2. The too-close trigger, deterministic fixed-point direction, Hunt
restoration, service/human authority and non-launcher kiting are unchanged. No saved
AI state or protocol change is needed. The real-engine launcher probe now pairs
both launcher types on Hard/Brutal against a genuinely approaching tank, completes
the escape through pathfinding and requires an extra two tiles plus a landed rocket.
`launcher-kite-off` / `launcher-kite-on` isolate the candidate for same-build audits.
The final default is **2 (ON)** by the integrator's pooled-outcome decision below.

Real-engine receipt `20261104T220858-launcher-kite-clean-pair-d117fc`, source
`9e106339`, passed both CTests on the Pro (DuneCity98.0s, Tornie97.5s).
Each arm starts with the same tank actually approaching to the unchanged five-tile
close-band edge. A passive allied scout supplies equal vision beyond launcher sight;
the real pathfinding move finishes before measuring the gap. Actors are fully
unregistered between arms, not left as dead tile occupants. EliteLaunchers run with
their legal Tornie content, never fabricated DuneCity products.

| Content / unit | Difficulty | Final gap OFF → ON (tiles) | Rocket damage OFF → ON | ON cycles until hit after move |
|---|---|---:|---:|---:|
| DuneCity Launcher | Hard | 6 → 8 | 9 → 7 | 34 |
| DuneCity Launcher | Brutal | 6 → 8 | 7 → 7 | 18 |
| Tornie Launcher | Hard | 6 → 8 | 9 → 7 | 40 |
| Tornie Launcher | Brutal | 6 → 8 | 4 → 4 | 91 |
| Tornie EliteLauncher | Hard | 6 → 8 | 23 → 7 | 86 |
| Tornie EliteLauncher | Brutal | 6 → 8 | 5 → 7 | 75 |

The ordinary close-band/force-focus/human/service/other-unit regressions also pass.
At production source `7495ec73`, all eight mandatory unit/AI/performance gates passed:
unit suite (1,271 passed/3 skipped,13,338,419 assertions), vanilla and Dune2R AAA,
scenario smoke, FFA dispatch, custom attack, army recovery and performance. Mini ran
seven gates; Pro ran performance. The extra strategy probe failed its Infantry versus
Learned production comparison; QuantTroopers owns the separately identified standing-
troop-cap interaction. That extra failure is not represented as passing.

**Paired audit:** source `7495ec73`,128×128, Medium base/small army, no prebuilt city,
None/Medium spice,1v1/2v2,Hard/Brutal,20-minute cap. First seeds9101/148680876 and
independent confirmation12345/76543 give32games/96house histories per arm. Inputs pair
exactly; each arm ran17games on mini,13on Windows PC,2on Pro. Air was held by Stefan's
own running game. Actual launcher kiting occurred in27/32games in both arms
(1,563 OFF /1,343 ON recorded launcher events; one untyped ON kite excluded).

| Pooled metric | OFF | ON |
|---|---:|---:|
| Economy-stall houses / exposed | 11/95 | 13/95 |
| Bankrupt/empty-queue houses | 32/96 | 32/96 |
| Nonempty dispatches per house | 0.8333 | 0.8646 |
| Winning houses | 6 | 12 |
| Mean final kill value | 5,624.9 | 5,407.4 |
| Hard mean final kill value | 4,601.0 | 4,751.9 |
| Brutal mean final kill value | 6,648.8 | 6,062.9 |
| Mean game duration (minutes) | 18.40 | 17.74 |

The initial48-house cohort had two extra stalls and bankrupt histories; the second
cohort had equal stalls and two fewer bankrupt histories. The integrator explicitly
accepted ON after pooling: wins doubled, bankruptcy stayed flat and dispatches rose,
so the result is not consistently worse overall. **Brutal final kill value declined
in both cohorts** (6,646.3→6,217.5 and6,651.3→5,908.3); shorter games partly confound
raw totals, not proof that the decline is harmless. No statistical improvement claim.
Evidence: `outputs/launcher-kite-20261104/{off,on}/`, `pooled-acceptance.json` and
`fixture-pairs.json`; queue receipts retain the exact source and per-host logs.


**Bundling made shippable.** Optional `[Force Concentration]` keys `Bundle` and `LaunchFromBundle`
(code defaults true, hashed; `forceBits()` adds B and W from them). Changes against the round-3 test-only
rule:
- Saved (SAVEGAMEVERSION 9863, appended to the QuantBot block after the hunt parties): `bundlePoint` (x,y),
  `bundleCentre` (x,y; the O variant's centre of mass), `bundleCycle` (the 30 s re-choice clock) and
  `bundleGateSince` (the launch gate's first hold). A 9862 save loads with no bundle (chosen afresh at the
  first unit pass, the gate starts a new wait). Load rejects a point off the map.
- Order-independent and bounded: the unit pass only posts a reserve unit (guard point, Area Guard) and
  collects the ones that must walk; after the pass at most 12 get a move, farthest from the bundle first,
  lowest id on ties (`ForceConcentrationPolicy::bundleOrderFirst`), into slots reserved for the whole
  batch. Point search: a ring of at most 17x17 tiles every 30 s (or when the point becomes unsafe).
- Bundling never takes a tracked wave member, a defender, colony guard, escort, repair or human unit, and
  stands aside (as does the launch gate) while a withdrawal or recovery holds reinforcements at home;
  bundled units keep no role, so base defence takes them like any other unit.
- The gate only waits when a bundle exists, and a wave that stops being ready drops its wait.

Probe `quantbot_force_concentration` section 6 (real engine, 16 idle tanks): one pass gives exactly 12
bundle orders to the 12 farthest, the same units for a reversed unit list; the bundle point keeps inside
30 s and is re-chosen after it; a ready wave scattered at home is held (re-check in 5 s) and launches
after 60 s; save/load while the gate waits and mid-gather restores all four fields and re-saves the same
bytes (661), a 9862 load has no bundle; all 16 gather within 36 game s; an attack on a wind trap next to
the bundle pulls 2 defenders out of it (Hunt, kept on the next pass); the 14 left launch from the bundle
(no hold).

**Bundling waits for house readiness.** With bundling as first built, `quantbot_no_spice_income_low-cash`
failed: both Brutal QuantBots built 3 lots instead of 4 in 12 minutes (with `Bundle=false` it passed),
because the starting army walked to the forward bundle in the opening. Bundling therefore applies only
while the house could attack (`bundleArmyReady()`: military value at least the house attack threshold
at the configured readiness, the figure `attack()` uses - shared as `houseAttackThreshold()`); below it
the reserve keeps to the home rally. `quantbot_whole_army_dispatch`, `quantbot_army_recovery` and
`quantbot_blob_waves` spawn ready waves where they test them, so they pin FCQ (override F|C|Q); the gate
is covered by `quantbot_force_concentration`.

**Results (BWFCQ = the new default; `none` = the rules before protocol 78).** Final code (tags `r4f`,
`r4fb`); `r4h`/`r4b` are the same rule before the readiness condition:

| Pairing | Games | Score | 95% CI | Elim. W-L / time-outs | Verdict |
|---|---|---|---|---|---|
| BWFCQ v none, Hard (final) | 108 | **0.870** | 0.81-0.93 | 81-3 / 24 | beats none |
| BWFCQ v FCQ, Hard (final) | 108 | **0.676** | 0.58-0.76 | 57-15 / 36 | beats FCQ |
| BWFCQ v none, Brutal (final) | 36 | **0.931** | 0.85-1.00 | 28-0 / 8 | beats none |
| BWFCQ v none, Hard (r4h) | 108 | 0.880 | 0.82-0.94 | 82-3 / 23 | beats none |
| BWFCQ v FCQ, Hard (r4h) | 108 | 0.713 | 0.63-0.80 | 59-17 / 32 | beats FCQ |
| BWFCQ v none, Brutal (r4b) | 36 | 0.917 | 0.81-1.00 | 31-0 / 5 | beats none |
| BWFCQD v none, Hard (r4hd) | 108 | 0.889 | 0.82-0.94 | 81-3 / 24 | beats none |

`quantbot_all_against_atreides` with the final default: 6/6, 30.8 31.7 33.4 30.3 34.4 31.7 minutes (seeds
1756374161 906213928 41562270 1841712204 1430976924 1804669015; FCQ: 31.9 27.8 31.4 31.4 33.9 27.9).

**Defence (`/weak`): why FCQ did worst.** Traced with the AI log (160/7202 Atreides and 192/7404
Harkonnen as the weak side against None, where round 3's FCQ lost 153 and 130 structures and None 1
and 10; reproduced: FCQ 95 and 167, None 1 and 0). Not an empty base: there was no base scramble at all
before minute 34. The cause is the 60% readiness while outnumbered. The weak FCQ house launched 8-9 waves
of 13-20k (first at 9.4-10.8 min) into an enemy army of 31-70k, lost each in the field, and its army
fell from 42-54k (minute 18-24) to 3-5k by minute 34; only then did the enemy waves take the base (1 and
0 structures lost before minute 34, 94 and 167 in the last six minutes). The None weak house waited for full
readiness, sent 5-10 waves of 22-38k, kept an army of 44-46k to the end and lost 0-1 structures. The
outnumbered dispatch gate fired 5 times around minute 9.7 (own 14.2M against 22.9M observed) and then
stopped deferring once the enemy army was out of view.

Candidate D (test-only, duel flag `D`, `kForceStrengthReadiness`): while the visible enemy mobile ground
army (health-weighted value) is worth 125% of ours or more, a wave waits for full (100%) readiness instead
of the configured 60% (`launchReadinessPercent()`, one unit-list pass per attack check; stateless).

| Weak side v none (36 games each, tag `r4d`, before the readiness condition) | Score | 95% CI | Structures lost | Structures destroyed | Home kill / loss | Wins |
|---|---|---|---|---|---|---|
| BWFCQ | 0.333 | 0.19-0.50 | 55.2 | 27.4 | 0.61 | 5 |
| BWFCQD | 0.389 | 0.22-0.56 | 53.9 | 38.0 | 0.41 | 5 |
| FCQD | 0.361 | 0.19-0.53 | 52.5 | 19.2 | 0.48 | 2 |

(Round 3, older code: None 0.333 / 53.2 lost, FCQ 0.250 / 60.8.) D points the right way (FCQD loses 52.5
structures against FCQ's 60.8 in round 3; BWFCQD 0.389 against BWFCQ 0.333) and costs nothing on attack
(Hard 0.889 v 0.880), but no difference separates in 36 games, so **D is not kept as a default** (stays
a test-only flag); the next step is a 72-108-game `/weak` run of BWFCQD v BWFCQ.

**Decision (applied): the QuantBot default is BWFCQ** (`Bundle=true`, `LaunchFromBundle=true` on top of
FCQ). Protocol 79 (bundling, the gate and the launcher fix change AI orders), save 9863.

### Round 5: defence while outnumbered - hold the perimeter, perimeter turrets, sized defence (protocol 80, save 9864)

Same harness, maps and seeds (Hard unless stated; `/weak` = that side starts with half its army; "108" =
`--all-houses`). Data: `docs/formation-results/force/round5/` (`games.csv` 1,620 games, `waves-by-shape.csv`,
`report-*.md` per tag, `candidates.md`). Tags: `c1` confirmation of D, `p5`/`p6` 36-game pilots, `c2` the
108-game confirmation, `c3h` Hard head-to-head, `c3b` Brutal. The harness now records each side's army
value at minutes 10/20/30 (`army10..30_a/b`, shown as "army k") and the new counters; its run directories
are flat (a label with a slash nested one game's directory inside another's, whose clean-up deleted it
mid-game - 33 `c1` games were lost to that and replayed). Unflagged games are bit-identical to the
pre-round code (40 of 40 `c1` games replayed in `c2` gave the same result).

**Why the weak side loses (traced).** Against the old rules (192/7101, 128/7101): the weak army is not
lost to its own waves but in front of its base - the forward bundle (25% towards the enemy) and the
harvest-field defence meet the enemy's waves out of turret cover. The district (worker) response sends
the nearest 1.25x of the enemy *visible so far* each hit (2, 1, 2, 3, 1, 4, 4, 1, then 20, 18, 28
units), so a wave arriving in pieces is answered in pieces. Against BWFCQ the strong side's 60% wave
leaves at 1.7 minutes with 73 units and takes the half-army base in about 8 minutes on every map - no
rule changed that (0.04 for every variant).

New test-only flags (rules in `ForceConcentrationPolicy.h`, code in `QuantBotForce.cpp`, the scrambles,
`attack()`, `launchGroundHunt()`, build rule 8d, `findPerimeterTurretLocation()`):

| Flag | Idea | Rule as built |
|---|---|---|
| (all) | enemy estimate | Every enemy mobile ground fighter seen is remembered at its health-weighted value; the dead are dropped, the unseen after 5 minutes. "Outnumbered" = that memory is worth 125% of our ground army. |
| `E` | D on the memory | D (full readiness while outnumbered) measured on the memory instead of what is visible now. |
| `G` | fight at home (b) | While outnumbered no wave leaves (attack check deferred, re-checked in 15 s) and the reserve holds the protected rally under turret cover; the next check after a won defence launches as usual. |
| `V` | hold the perimeter (Stefan) | As G, but the reserve holds the enemy-facing base perimeter: from the base centre along the observed front direction, the outermost own building within 24 tiles, plus 3 tiles (a standable tile within 6). In the city simulation too, with the footprint rule ("Planned sites and the army" below). |
| `U` | perimeter turrets (Stefan) | While outnumbered, one rocket turret per build pass on the perimeter band (4 tiles inside to 2 beyond the outermost building, 12 tiles either side of the front line; the battery's spacing and corridor rules), one per 1,000 credits of the enemy's lead, at most 8 there, only above the economy reserve + 250 + 500 for units; a wind trap first when turrets need power. Nothing once not outnumbered. |
| `A` + `/k<pct>` | strength-aware waves (a) | A ready wave leaves only when its value is k% of the memory (k 80/100/120); else it keeps bundling. |
| `R` | home reserve (c) | While the memory exceeds our army, the share it exceeds it by (at most half) stays home, nearest the protected rally first. |
| `X` | sized defence (d) | Base and worker defence count the enemy within 12 tiles, send 1.5x it from up to 40 tiles with the bundle first; defenders of a building from beyond 14 tiles muster and engage together; a worker raid that everything in reach cannot match gets nobody. |
| `Y` | fall back (e) | The recovery's local withdrawal (a wave locally outmatched 1.3x for its persistence time comes back to the protected rally and relaunches), which is off with withdrawals, alone. |

Results (`/weak` side v the old rules unless stated; paired = per-game score difference against BWFCQ in
the same setups, 95% bootstrap; structures lost, home trade = enemy value killed / own value lost within 12
tiles of own buildings, army = own / enemy mean army value in thousands at minutes 10/20/30):

| Candidate | Games | Score | 95% CI | Paired v BWFCQ | Structures lost | Home kill / loss | Army k own | Army k enemy |
|---|---|---|---|---|---|---|---|---|
| BWFCQ (baseline) | 108 | 0.306 | 0.22-0.39 | - | 61.0 | 0.52 | 14/26/29 | 22/38/42 |
| BWFCQ+D | 108 | 0.310 | 0.23-0.40 | +0.005 (-0.07..+0.08) | 55.8 | 0.48 | 14/28/32 | 22/37/42 |
| BWFCQ+DE | 36 | 0.264 | 0.14-0.40 | +0.014 (-0.10..+0.13) | 61.4 | 0.46 | 14/28/29 | 22/36/45 |
| BWFCQ+EG | 36 | 0.222 | 0.08-0.36 | -0.028 | 71.1 | 0.55 | 13/27/25 | 23/39/48 |
| BWFCQ+A (k100) | 36 | 0.042 | 0.00-0.11 | -0.208 (-0.35..-0.08) | 75.1 | 0.53 | 14/29/26 | 22/39/51 |
| BWFCQ+A k80 | 36 | 0.222 | 0.08-0.36 | -0.028 | 63.2 | 0.54 | 14/28/27 | 22/38/49 |
| BWFCQ+A k120 | 36 | 0.083 | 0.00-0.19 | -0.167 | 74.9 | 0.50 | 14/30/25 | 22/39/52 |
| BWFCQ+R | 36 | 0.194 | 0.08-0.33 | -0.056 | 73.4 | 0.48 | 14/26/24 | 22/38/48 |
| BWFCQ+Y | 36 | 0.278 | 0.14-0.42 | +0.028 | 68.9 | 0.56 | 14/25/26 | 22/38/47 |
| BWFCQ+X | 36 | 0.333 | 0.19-0.47 | +0.083 (-0.06..+0.22) | 53.6 | 0.58 | 14/25/32 | 22/36/38 |
| BWFCQ+EGX | 36 | 0.250 | 0.11-0.39 | 0.000 | 60.7 | 0.69 | 13/29/34 | 22/38/46 |
| BWFCQ+U | 36 | 0.278 | 0.14-0.42 | +0.028 | 69.2 | 0.58 | 14/24/26 | 22/38/45 |
| BWFCQ+V | 36 | 0.361 | 0.22-0.53 | +0.111 (-0.03..+0.25) | 55.8 | 0.43 | 14/28/30 | 23/38/41 |
| BWFCQ+UV | 36 | 0.361 | 0.22-0.53 | +0.111 | 52.7 | 0.42 | 14/28/31 | 23/38/43 |
| BWFCQ+UX | 36 | 0.361 | 0.19-0.53 | +0.111 | 47.9 | 0.56 | 14/25/34 | 22/36/38 |
| BWFCQ+UVX (pilot) | 36 | 0.417 | 0.25-0.58 | +0.167 (+0.03..+0.31) | 50.8 | 0.43 | 14/29/36 | 23/37/38 |
| **BWFCQ+UVX** | **108** | **0.426** | **0.33-0.52** | **+0.120 (+0.03..+0.21)**, 21 better / 8 worse | 53.0 | 0.45 | 14/29/35 | 23/37/38 |
| BWFCQ /weak v BWFCQ | 108 | 0.037 | 0.01-0.07 | - | 67.3 | 0.49 | 1/2/2 | 17/20/22 |
| BWFCQ+D /weak v BWFCQ | 108 | 0.037 | 0.01-0.07 | - | 67.2 | 0.49 | 1/2/3 | 17/20/21 |
| BWFCQ+UVX /weak v BWFCQ | 108 | 0.046 | 0.01-0.09 | +0.009 (-0.03..+0.06) | 67.3 | 0.48 | 1/2/4 | 18/21/22 |

(36-game pilots are the one-house-pair-per-seed subset; BWFCQ's score on that subset is 0.250.)
Turrets per game (`/weak` v old rules): UVX ordered 0.9 perimeter turrets (225 credits), built 11.8 rocket
turrets in all and lost 8.5 (BWFCQ: 11.2 built, 10.2 lost); U alone 1.9 perimeter orders. The weak house is
rarely above the reserve, so perimeter turrets come late (first at minute ~21 in the traced game).

**What the games show.** Waiting is not defence: A, R and G hold the army back, launch a few waves late and
lose on value as the enemy's economy runs away (the L lesson of round 3). Holding the *perimeter* instead
of the inner shelter (V) keeps the army between the enemy and the base and lets it fight under its own
turrets; sized defence (X) stops feeding the harvest-field defence piecemeal. Together (UVX) the weak side
loses 53 structures a game instead of 61, its army reaches 35k by minute 30 instead of 29k (the enemy's
falls from 42k to 38k), and it scores 0.426 against 0.306 - the paired difference is above zero (+0.03 to
+0.21). The interval of the score itself still reaches below 0.5. Against a BWFCQ attacker nothing helps:
its 60% wave at minute 1.7 takes a half-army base in 8 minutes.

**Attack check (UVX = the new default; `none` = the rules before protocol 78):**

| Pairing | Games | Score | 95% CI | Elim. W-L / time-outs | BWFCQ for comparison |
|---|---|---|---|---|---|
| UVX v none, Hard | 108 | 0.926 | 0.87-0.97 | 85-2 / 21 | 0.870 (round 4; BWFCQD 0.870 here) |
| UVX v none, Brutal | 36 | 0.944 | 0.86-1.00 | 28-1 / 7 | 0.931 |
| UVX v BWFCQ, Hard | 108 | 0.528 | 0.44-0.62 | 38-35 / 35 | - |

`quantbot_all_against_atreides` with UVX: 6/6, 29.3 33.0 33.9 33.5 30.7 30.3 minutes (BWFCQ: 30.8 31.7 33.4
30.3 34.4 31.7). `quantbot_no_spice_income_low-cash` (city simulation) failed with all three on (house 0
built no Industrial zone); it passed with V off, with X off, and with V excluded from the city simulation,
which is what the first commit shipped. The cause was traced afterwards ("Planned sites and the army"
below): the holding army stood on base rock that the AI's site search counted as occupied. With the
footprint rule the hold applies in the city simulation as well.

**Decision (applied; under the placement score of `docs/ai-play-styles.md` section 7 the `/weak` gain is
not significant, +0.06 (-0.09..+0.20), so this decision would not pass the current rule): the QuantBot default is BWFCQ + UVX** - new optional `[Force Concentration]` keys
`PerimeterHold`, `PerimeterTurrets`, `SizedDefence` (code defaults true, hashed; `forceBits()` adds V, U,
X). Saved under SAVEGAMEVERSION 9864 (1.0.844 is installed and writes 9863, so the new state is its own
gate): the remembered enemy army (id, value, cycle; id order) and the musters (building, point, clock,
members), written after the 9863 bundle; a 9863 save loads with neither. The perimeter and the
outnumbered verdict are derived once per cycle and not saved. Protocol 80. D, E, G, A, R and Y stay
test-only. Probe `quantbot_force_concentration` section 7: memory (seen, kept out of sight, dead dropped,
forgotten after 5 min), outnumbered 9 v 2 tanks garrisons with the perimeter turret goal of the policy,
the perimeter lies beyond every own building towards the observed enemy base and is the house anchor
(in the city simulation too), the turret site is on the band and legal (none when the
band has no legal ground), the attack check is held, save/load of the memory and a muster re-saves the
same bytes, a 9863 save in the 1.0.844 layout (the same block without the 9864 trailer) loads with its
bundle and no memory and re-saves as 9864, a 9862 load has neither, a worker raid of 4 tanks against 2
is declined and one of 1 tank gets 1.5x (2 tanks). Section 8 checks the footprint rule.

### Planned sites and the army: the footprint rule (protocol 80, no save change)

Stefan: "fix the dune mod issue - when the ai places buildings in the queue to be built then the ai
units need to move off those tiles". A general rule for every QuantBot in every mode, not a city-mode
exception:

- **Own units are traffic to the site search.** `QuantBot::placeableAmongOwnUnits` is the engine's
  `Map::okayToPlaceStructure` with units ignored, plus the footprint itself: no mountain, no structure,
  no unit of another house, and no own unit that cannot leave (`ownUnitCannotLeave`: unresponsive, or
  ordered off with a forced move yet standing with no path coming). It replaces the unit-blocking check
  in `findPlaceLocation`, `findPlaceLocationSimple`, the turret, perimeter-turret, city service and city
  turret searches, the foundation planner's paveable-tile test and the finished building's own checks
  (planned site, planned slab). A *substitute* prepared footprint is still only taken when it is free
  now: the planned site is the one that waits.
- **Planned sites are kept clear.** Every unit pass, `keepPlannedSitesClear()` walks every yard's
  reservation (`reservedStructures`, yard id order) and asks own units standing idle or holding on the
  footprint off it through `ConstructionYard::moveOwnUnitsOffPlot(idleOnly)` - the pre-placement
  queue's rule for the player's planned plots (`Player::doMoveOwnUnitsOffPlot`): a forced move to the
  nearest free tile beside the footprint (`Map::findDeploySpot` from the unit, seeded from the cycle,
  bounded); units walking through are left alone.
- **A finished building waits for its own units.** If own units stand on the site when the building is
  ready, they are asked off and the site and reservation are kept (front of the yard's place list); it
  is placed on plan once they have left. A unit that was ordered off and cannot leave makes the site
  illegal, so the next pass plans another one - the wait is bounded.
- **Slots skip planned sites** (`onPlannedSite`, every yard's reservation): the perimeter point, the
  bundle point, `huntPartySlot` (bundle walkers, musters, hunt parties), `withdrawUnit` (recalls, colony
  guards), the assembly slots, the recall formation slots and the home regroup.

**Cause of the low-cash failure (hold on in the city simulation, seed 148680876, traced).** House 0's
troops held base rock while it planned. `Map::okayToPlaceStructure` counts units, so at cycle 25 the
production-room survey (`findPlaceLocation(HeavyFactory)`) found no factory site
(`base_production_room_blocked` 1, against 0 with the hold off); at cycle 4,925, still blocked with
`free_base_rock` 36 (61 once the troops moved), `city_vehicle_production_bootstrap` spent 400 of 423
credits on a Radar, and the house sat on 16-113 credits for 3.3 minutes and never funded its
Industrial zone. The first slab site already differed at 0.3 minutes because the windtrap's preferred
footprint had troops on it. With only the site search fixed a second house stalled 2,500 cycles on
`foundation_incomplete` (the foundation planner called unit-occupied tiles unpaveable); fixed too.
The 127 v 51 base scrambles are the army fighting at the edge, not a cash sink.

**Measured** (final code, `run-no-spice-city-progress.py` criteria on 8 seeds each: 148680876, 11, 22,
33, 44, 55, 66, 77; "gate" = the same code with the hold excluded from the city simulation):

| Map | Arm | Runs passing | Houses meeting the R/I opening | City net income | Zones built | Houses alive |
|---|---|---|---|---|---|---|
| 64x64 3 vs 1, no spice, low cash | hold | 8/8 | 32/32 | 210,261 | 253 | 25/32 |
| 64x64 3 vs 1, no spice, low cash | gate | 7/8 | 31/32 | 212,625 | 316 | 29/32 |
| 192x192 DuneCity, no spice | hold | 8/8 | 32/32 | 192,522 | 544 | 32/32 |
| 192x192 DuneCity, no spice | gate | 8/8 | 32/32 | 192,453 | 543 | 32/32 |

City income is the same with the hold (net per surviving low-cash house 7,991 v 7,108); the low-cash
arm builds fewer lots mainly because more houses are eliminated in that Brutal 3 v 1 brawl (7 v 3;
zones per surviving house 8.8 v 9.9), a military outcome over 8 seeds rather than an economic stall.
**Decision (applied): no city-simulation gate; the hold applies everywhere.** Probe
`quantbot_force_concentration` section 8: our own tank on a wind trap site does not make it unplaceable
for the AI, another house's trooper does; holding/bundle slots around the site skip the footprint; an
idle tank on the planned site is sent beside it and leaves (173 cycles); the wind trap finished while
another tank stands on its site waits with its site and reservation kept, the tank is asked off, and the
wind trap is then placed exactly on the planned site.

### Free-for-all: the army deploys (branch `fix/ai-army-stuck-in-base`, protocol 84, save 9865 unchanged)

Stefan, watching a 4P DuneCity game of four QuantBot Brutal houses (1.0.847): "all the units are stuck
in the middle of the base ... the ai seems to be stuck in some suboptimal strategy. all the men sit in
the base". Every measurement behind rounds 3-5 was a 1v1 or all-against-Atreides (one alliance of
enemies); a QuantBot-vs-QuantBot free-for-all was never measured.

**Cause, from his save** (`wtf.dls`, minute 19.8, `4P - 160x160 - Random 1v3 FFA DuneCity T9 223538685`;
evidence in `~/Documents/projects/dunecity-results/army-stuck/wtf*`):
- The decision log has no `ground_hunt` at all: every one of the 276 attack checks of the four houses
  was deferred, 239 with reason `garrison` (the V perimeter hold) and 37 (Sardaukar) by the
  `outnumbered_front` gate. "Outnumbered" compared our army with the **sum** of every enemy fighter
  remembered: at minute 1.2-1.9 each house had ~20,000 against 60,652-61,493 (three equal starting
  armies = 300%), at minute 19 own 41,671-75,539 against 179,227-213,212. Against the strongest single
  enemy team instead (73,554-75,656) Harkonnen, Atreides and Fremen were not outnumbered (97-119%);
  only the weakest, Sardaukar (181%), was.
- Garrisoned, bundling stands aside and the reserve holds the perimeter point - "3 tiles beyond the
  outermost own building within 24 tiles of the base centre". A city spreads far beyond 24 tiles, so
  that point was 1-2 tiles from own buildings, in the house's own streets; the forward bundle points
  were 1-7 tiles from own buildings too. At minute 19, 89-95% of each house's army stood inside its
  base (within 4 tiles of an own building) and 0 in waves (`wtf-m19-overlay.png`,
  `wtf-harkonnen-rendered.png`). Stuck units (free, away from their destination, not moving between
  samples) were 0-17 per house (at most 10% of the army): congestion, not the cause.
- Not the cause: opening readiness I (Fortress starts: inert, no `wave_readiness` deferral) and the
  Swarm wave minimum (no wave ever launched).

**Fix (production, all QuantBots; protocol 84, no saved state change):**
- `QuantBot::enemyThreatEstimate()` replaces the summed `enemyArmyEstimate()`: the remembered army
  of the strongest single enemy team (sightings grouped by the fighter's current owner's team, ordered
  map). Used by the garrison/perimeter verdict (V, G, E), the perimeter turret goal (U), the reserve
  (R) and strength waves (A); the test-only D check (`outnumberedByObservedArmy`) likewise takes the
  strongest visible team. In a 1v1 and against one alliance (all-against-Atreides: the four AI Player
  houses are all Team2) it equals the old sum, so those games are unchanged by it.
- The forward bundle keeps its quarter-way point when that point is clear of our buildings and roads
  by the bundle's clearance (`bundleClearance(bundleRadius(reserve))`, 4-8 tiles); otherwise it walks
  on towards the enemy, at most to half way (`kBundleMaxForwardPercent`), to the first usable point with
  that clearance (`builtUpDistance`, rings outward). Telemetry `force_bundle_point` adds
  `forward_percent`, `clearance`, `built_up_tiles`.
- The perimeter point likewise keeps its place in a compact base and, when it lies among our buildings
  or roads, walks along the front (at most `kPerimeterMaxExtraTiles` 24) to a point
  `kPerimeterClearTiles` (3) clear of them.

**His save continued with the fix** (minute 19.8 to 40, `wtf-fix1/`): Fremen, Harkonnen and Atreides
launched 347-, 324- and 282-unit waves (74,300-82,400) within 1.3 minutes, then Harkonnen and Atreides
every 1.5-3 minutes with 98-185 units; Sardaukar, the weakest, held its perimeter, now outside its city
(`fix1-m25.png`, `fix-harkonnen-m25-rendered.png`). No house was eliminated in those 20 minutes.

**Harness.** `tests/ai/ffa-army.inc` logs `FFA_ARMY_SAMPLE` every game minute in every
elimination or vanilla match: raw army inside/outside its base and on roads, stored
points/counters, pure estimates and remembered enemy values. The default path never
evaluates policy to classify roles. `roles_measured=0` and negative role/free-reserve values
mean unmeasured, not zero; garrison/held-home verdicts are likewise unmeasured.
Perimeter/outnumbered caches are read only when already current. `BALANCE_FFA_DUMP`
map dumps are drawn by `tests/ai/ffa-map.py`; screenshots use stored bundle/rally
points. `vanilla-match.py` plays generated FFA maps `rs<size>-dunecity|vanilla`
(one Fortress start per house, 20,000-credit armies, 40,000 cities, Rock High,
Spice Medium, his game options), `--ffa x` (one label, one game per seed), `army.csv`
and an army-deployment report table. Missing policy measurements render as
`n/a (unmeasured)`. The mandatory army-deploys regression explicitly enables its
historical role/cache evaluation with `--army-deploys-regression-observer`; its
thresholds stay unchanged. That probe-only mode is deliberately non-pure and must
never be used for A/B or digest comparisons. A pure/unmeasured reserve sample
cannot pass its reserve clause.

**Regression test** `quantbot_ffa_army_deploys` (`tests/ai/run-ffa-army-deploys.py`, mandatory, AGENTS.md):
rs160-dunecity, four QuantBot Brutal; fails without a 30+ unit wave by minute 8 or with a house's idle
reserve 80%+ inside its base for more than 6 minutes in a row (both on seed 9101), or when none of seeds
9101, 9103 and 9105 (played three at a time) has a house eliminated by minute 35 (minute 30 until
2026-11-05). Since 2026-10-22 the elimination check spans three seeds: one seed finishing by minute 30
is chance (a 12-seed sweep: 6/12 v 5/12 before/after the city-airplane change, which moved 9101 itself
from 26.9 to none). TrooperSupport (2026-11-05) moved the first eliminations to 30.3 (9103) and 30.6
minutes (9105) with every deploy check passing; OFF/ON on 9105, Ordos dies at 21.2 OFF and holds with
WOR troopers ON (army 14,200 v 0 at minute 20), so the deadline moved to 35, which a stuck army (no
elimination in 45) still fails. Fixed code (60-minute calibration run, seed 9101): first wave at minute 1.3 (66 units by minute 8),
longest inside stretch 1 minute, eliminations at 22.3 and 27.4 minutes, ~10 minutes wall for 60
game minutes. Probe `quantbot_force_concentration` section 7 adds: two enemy houses' two tanks each on
different teams do not outnumber our two (sum 1,200 v strongest team 600), allied they do; city
streets around the perimeter point move it 7 tiles further out, and it returns without them.

**Still open (measured, not yet fixed).** In the calibration game the last two houses traded for 30
minutes without an end: the stronger sent a 75-148-unit wave every ~2.3 minutes, won each first minute
(kill 5,250-28,960 v loss 200-6,800) but lost 75-95% of each wave to the city's turrets and rebuilt
defence, and the game timed out at 60 minutes with two houses alive. Batches (fixed v 1.0.847, rs160
DuneCity and vanilla, seeds 9101-9808, 60 minutes; Fortress/`/weak` duels; CY 1v1) were still running
when this was written - see HANDOVER.

### Free-for-all: finishing the game (branch `fix/ai-army-stuck-in-base`, protocol 84, save 9865 unchanged)

Follow-up to the army fix, scored with the placement score (`tests/ai/match_score.py`: 1st +1 ... last
-1, time-out survivors share the top places minus 0.25; paired difference, 95% bootstrap). Evidence:
`~/Documents/projects/dunecity-results/army-stuck/` (`*-ablation*`, `late-*`).

**Round 5 defence ablation (V perimeter hold, U perimeter turrets, X sized defence).** Each style
switches rules off (`@nov @nou @nox @nouvx`). Difference = variant - default:

| Setting | Games/arm | no V | no U | no X | no UVX |
|---|---|---|---|---|---|
| `/weak` (half army) v none, paired with default `/weak` | 36 | +0.111 (-0.04..+0.27) | -0.021 (-0.06..+0.00) | **-0.222 (-0.45..-0.02) worse** | +0.132 (-0.03..+0.31) |
| 4P FFA rs160 DuneCity + vanilla, one house each | 24 (U: 24, two each) | +0.115 (-0.31..+0.48) | +0.000 (-0.35..+0.32) | +0.014 (-0.35..+0.39) | -0.038 (-0.52..+0.42) |
| Fortress 1v1 head-to-head (128/160/192) | 36 | -0.111 (-0.56..+0.33) | 0.000 (-0.50..+0.50) | -0.222 (-0.72..+0.28) | 0.000 (-0.50..+0.50) |
| CY 1v1 head-to-head (5 maps) | 60 | -0.033 (-0.53..+0.47) | -0.067 (-0.60..+0.47) | -0.133 (-0.60..+0.33) | +0.067 (-0.40..+0.60) |

Decision: **X stays** (measurably helpful: removing it loses in `/weak`), **U stays** (neutral
everywhere, never better without it, rarely builds). **V should go** by the rule (not helpful
anywhere, point estimates favour removing it in `/weak` and the FFA, and it was the rule that
garrisoned every FFA house). Its first removal (0fcfc612) was reverted because two mandatory tests
then failed; round 2 (below) found both tests pinned chance, fixed them, and **removed V**.

**CY 1v1, fix v 1.0.847** (default v none, 120 games each): 0.312 v 0.417, -0.104 (-0.26..+0.05)
level. In a 1v1 the threat estimate equals the old sum, so only the bundle walk-out can differ: a
decision log (ergun-sahij 8101) shows the bundle point moved from 25% to 22-34% of the way in 10 of 38
recomputations. 100 of 120 games diverged from the baseline (default wins 85 v 78; 14 flips to a loss,
9 to a win, 2 to a draw): consistent with chaotic divergence, not a measurable cost; nothing changed.

**Late-game candidates** (`[Force Concentration]`, code default off, hashed): T `TurretPriority`
(`@turretsfirst`), P `PressOn` (`@presson`), H `FinishWeakest` (`@finish`), K `FortifiedWaves`
(`@fortified`, waits for 60% of the military limit, at most `kFortifiedMaxHoldMs` 4 min), T+P (`@tp`),
all four (`@lateall`), and S `SonicClearLane` (`@sonic`: a hunting sonic tank whose wave - it runs
about nine tiles, past the target, and hurts every unit but sonic tanks - would pass over one of its
own team's units keeps or switches to the nearest enemy in reach with a clear lane;
`ForceConcentrationPolicy::inSonicPath`; 675 retargets per Atreides house per game). Head-to-head
4P FFA (rs160 DuneCity + vanilla, every label on every house), difference against default in the same
games:

| Candidate | Games | Score | Default | Difference (95% CI) |
|---|---|---|---|---|
| T | 32 | -0.003 | -0.060 | +0.057 (-0.36..+0.47) level |
| P | 32 | +0.065 | -0.060 | +0.125 (-0.33..+0.57) level |
| H | 32 | -0.104 | -0.060 | -0.044 (-0.43..+0.34) level |
| K | 48 | -0.059 | -0.090 | +0.031 (-0.28..+0.33) level |
| T+P | 48 | +0.089 | -0.090 | +0.179 (-0.10..+0.44) level |
| T+P+H+K | 48 | -0.220 | -0.090 | -0.130 (-0.43..+0.18) level |
| S (after V's removal) | 48 | -0.072 | -0.066 | -0.006 (-0.21..+0.21) level |

Draws, all four houses playing the candidate (rs160 DuneCity, 12 seeds, 60 minutes, same seeds):
default 5/12 time-outs (2.25 eliminated per game, first elimination median 28.8 min); T+P+H+K 8/12
(2.00, 33.2 min); T+P 7/12 (1.75, 32.8); P 7/12 (1.92, 32.9). Every candidate ends **fewer** games, so
none is accepted: all stay off (test-only styles). The military cap use (139k unspent in the diagnosed
game) was not changed: nothing measured supports it.

**Diagnosis that motivated them** (`diag-dunecity-9101`, decision log): the last two cities held 206
and 265 turrets at minute 60; the stronger house sat at its military limit with 139k unspent and sent
100-190-unit waves every ~2.5 min; ~20% of its losses after minute 20 were its own sonic tanks'
friendly fire; only ~40 defender turrets died in 40 minutes. Still open.

**Harness.** `houses.csv` gains `turret_targets press_on_orders finish_waves fortified_holds
sonic_retargets` (an older file is rewritten with the new columns on the next append).

### Free-for-all: finishing the game, round 2 (branch `fix/ai-late-game-2`, protocol 84, save 9865 unchanged)

Stefan: "the AIs have to attack. they can't just send a small raiding party out for eternity ... you
need to make a draw negative". Evidence: `~/Documents/projects/dunecity-results/late-game-2/`
(`v-*`, `v-probes`, `self-*`, `h2h-*`, `m-*` = on the code merged with `fix/ai-difficulty-ladder`
c766c262, `bisect-6p-*`, `diag-spend-*`, `ctest-*.log`, `matrix-*-report.md`). Scores as above.

**Perimeter hold V removed.** Why the two tests failed without it (decision logs and 6 x 2 seeded
calibration runs, `v-probes/`):
- `quantbot_strategy` ("Artillery: the lead slots got no larger share ... than in the Learned game")
  required every Fixed mix to beat the Learned game's lead-slot share by 500 bps in one 12-minute game.
  Over six seeds (486409243, 11, 22, 33, 44, 55) the margins were +88..+2974 (mean ~+1250); +500 failed
  3 of 36 checks with V and 5 of 36 without, spread over all six mixes: V changes the fight's
  trajectory, the mix does not change. The check now asserts a larger share (`kLeadMarginBps` 1;
  commit 49394f73 on its own, `fix/strategy-lead-check`).
- `quantbot_no_spice_income_low-cash` ("tax never became usable income") held every house to 100
  credits of tax, also one razed meanwhile. On the 64x64 3 vs 1 map the starting armies fight from
  minute 1; Harkonnen's first residential zone fell at minute 2.2 either way, its windtrap at 2.5
  without V (12 credits banked) and at 8.6 with V (1,482). Over eight seeds a razed house banked
  12-6,056 either way (median ~450 with V, ~270 without; below 100 once, the ctest seed without V);
  every surviving house banked 367-13,463. The economy is not
  what V protects - how long a doomed city stands is - so no part of V is kept: the tax check now
  applies to the houses still alive, like the R/I opening check.
- Clean cutover: `PerimeterHold` key, its hash entry and field, `kForcePerimeterHold`, the duel flag
  `V`, the perimeter anchor in `armyAssemblyAnchor()`, the force probe's garrison checks (the
  outnumbered reserve now forms up at the offensive staging point); styles `@nov`/`@nouvx` -> `@noux`.
  `garrisoned()` is the test-only G alone.

| V re-measured (no V - V, placement score) | Games | Difference (95% CI) |
|---|---|---|
| 4P FFA rs160 DuneCity + vanilla, head-to-head (`v-ffa`) | 48 | +0.019 (-0.21..+0.23) level |
| Fortress 1v1 head-to-head 128/160/192 (`v-duel`) | 48 | -0.083 (-0.46..+0.29) level |
| `/weak` v none, paired with V's `/weak` (`v-duel`) | 48 | +0.109 (-0.03..+0.26) level |
| CY 1v1 head-to-head, 5 maps (`v-cy`) | 50 | -0.040 (-0.60..+0.52) level |

**Diagnosis of the draws** (`diag-spend-9101`, `diag-spend-9808` decision logs, `houses.csv`):
- Vanilla 4P FFAs never time out (0/24 in every arm; first elimination ~6 min). The draws are
  DuneCity's: 11 of 24 on the merged default. Of those 11, four ended with 2 houses, four with 3,
  three with 4; in four the leader's army was 18-200x the next (a remnant of 60-260 structures - city
  zones, turrets, a factory - outlived the hour), the rest were 3-4 houses of 1.1-2.5x each other.
- The leader's waves are 35-50% of its army (every ~2.5 min, 40-67k of 100-133k) and its kills are
  spread over every enemy (seed 9808, minutes 30-60: units and structures of all three houses).
- Atreides sonic tanks: 417 of their 2,095 kills were Atreides units (20%).
- Spending at the cap works: with M the leader's army rose to 135-190k by minute 40-50 and killed 191
  of the next city's turrets in 20 minutes (9101, all three others eliminated by minute 50).

**Candidates** (`[Force Concentration]`, code default off, hashed, Custom Hard/Brutal - and Medium,
which `fix/ai-difficulty-ladder` put on the force rules):
- M `SpendAtCap` (`@spend`): banked credits above 10,000 raise the production budget past the limit,
  by at most the limit again (`QuantBotBuildPolicy::surplusMilitaryBudget`, shared with Medium's +50%;
  Medium keeps its own); above the limit only siege tanks, launchers and specials are bought.
- O `SiegeStandoff` (`@standoff`): wave launchers shell known turrets from beyond their reach (9 v 8,
  up to 4 tiles further); while 4+ such launchers are within 12 tiles, wave members about to enter a
  turret's reach guard a point 2 tiles outside it (at most 90 s; `siegeHeld`, not saved).
- Z `MassAssault` (`@assault`): against a fortified objective (8+ known turrets within 12 tiles) of
  the weakest known house (H's choice) a ready wave waits for 70% of the limit (at most 4 min since
  the last wave), then every member hunts to one point of that objective.
- Combinations: `@late2` (M+O+Z+S), `@spendfinish` (M+H), `@spendfs` (M+H+S); H and S from round 1.

| Candidate (head-to-head 4P FFA; self-play 24 seeds) | Code | Games | Difference v default (95% CI) | Self-play DuneCity time-outs | Vanilla |
|---|---|---|---|---|---|
| default | merged | - | - | 11/24 (46%), first elimination median 37.8 min | 0/24 |
| M spend | before merge | 48 | +0.019 (-0.20..+0.23) level | 12/24 (50%) | 0/24 |
| O standoff | before merge | 48 | -0.012 (-0.23..+0.19) level | 19/24 (79%) | 0/24 |
| Z assault | before merge | 48 | -0.226 (-0.45..+0.00) level, worse | 15/24 (62%) | 0/24 |
| M+O+Z+S | before merge | stopped | (25 games: -0.118) | (6/15) | - |
| M spend | merged | 48 (DuneCity) | +0.025 (-0.17..+0.24) level | 11/24 (46%) | = default (never fires) |
| H finish weakest | merged | 48 | -0.167 (-0.38..+0.05) level | 8/24 (33%), 20.0 min | 1/24 |
| M+H | merged | 48 (DuneCity) | -0.114 (-0.30..+0.08) level | 9/24 (38%), 20.0 min | - |

1v1 checks (merged code): M Fortress +0.000 (-0.42..+0.42), `/weak` -0.026 (-0.08..+0.00), CY +0.000
(-0.56..+0.56); H Fortress +0.167 (-0.29..+0.58), `/weak` -0.031 (-0.16..+0.09), CY -0.080
(-0.64..+0.48) - all level. M fires in 12 of 50 CY houses and 28 of 96 Fortress sides, never in the
vanilla FFAs (decided by minute ~14).

Decision: **nothing is accepted; every candidate stays off.** None both lowers the time-outs and
scores above 0 against the default: O and Z end fewer games, M ends as many (46% v 46%), H ends more
(33%) but an H house scores worse in mixed games (-0.167: it finishes the weakest for everyone, and
the others profit), M+H in between.

**6P DuneCity FFA** (scenario matrix cell `6p-ffa-small-smallarmy/dunecity`, QB/QH/QM/QE/AH/AM, 4
seeds, 60 min; decided games): before `fix/ai-difficulty-ladder` 3/4 (QH at 45-60 min), after it
0/4. The maps are unchanged (one generator attempt each). Bisection on the merged code: Medium's
+50% surplus off 0/4; Medium off the whole-army path (its old waves and no surplus) 1/4; the reachable
readiness and the opening cap off 0/4 - no single part of that branch accounts for it. In every
time-out Hard sits at its 63-70k cap beside a Medium of 7-47k. Defaults with M on: 2/4 (Hard reaches
109-140k); with H on 3/4, but H also runs for Medium and the FFA cells then rank QM (+0.45) above QH
(+0.30); M+H 2/4. Every other FFA cell is unchanged by M.

**Scenario matrix, full tier skirmish/cy/mp/aaa** (152 games each; undecided games): before
(8a8e4833, `scenario-matrix/army-stuck-before-c`) skirmish 10/52, cy 5/28, mp 8/54, aaa 0/18; after
(this branch with `fix/ai-difficulty-ladder`, defaults unchanged by round 2,
`scenario-matrix/late-game-2-after`) 6/52, 1/28, 8/54, 0/18, no crash. After's flags: 6P DuneCity FFA
0/4, 2v2 DuneCity QH mirror 0/4 (nobody eliminated), 3v3 medium-base Hard team 1/4 (before 0/4),
order QH > QB > QM > QE; before's idle Medium in the 7P FFA is gone.

**What to try next.** H shortens 4P DuneCity games (first elimination median 38 -> 20 min; time-outs
11 -> 8 of 24, not significant at this size) but
costs the house that uses it: try H only once the house leads (its army above the strongest enemy
team's), so the leader finishes the weakest instead of a mid-game house feeding the others; restrict
the force rules to Hard/Brutal again so M/H cannot lift Medium past Hard; M as the Hard/Brutal answer
to Medium's surplus if the ladder needs it (6P 0/4 -> 2/4, level everywhere else). Remnant cities
(zones and turrets) need a finishing target that persists per house until it is gone.

**Harness.** `houses.csv` gains `surplus_peak siege_orders siege_holds assault_holds assault_waves`.

### Free-for-all: finishing the game, 1.0.848 (branch `fix/848-ffa-stalemate`, protocol 87, save 9868)

The 1.0.848 trial (integrate/848-trial 3e67a4cb: this work + `feat/ai-ratio-tuning` 563517f9 + the
economy and map-sharing branches) failed `quantbot_ffa_army_deploys` (seed 9101, four Brutal, nobody
eliminated by minute 30: first elimination at 33.1) and the smoke cell
`skirmish/4p-ffa-medium-smallarmy/vanilla/90866` (time-out). Evidence:
`~/Documents/projects/dunecity-results/late-game-2/trial-*`.

- **Not a mix or threshold problem.** RatioTuning4's A/B on 3e67a4cb: 9101 fails with Medium on its
  old mix, with every house on the old `Fixed:Learned,Swarm`, and with the start bounds off; 90866
  ends in each of those variants, each with a different winner (one trajectory). The armies deploy
  (46-76% outside their bases, no reserve home more than a minute); they do not finish anyone. Over
  24 seeds of the test's own setup only 9/24 (c5ac60c0) and 8/24 (trial) eliminate anyone by minute
  30: seed 9101 passing was chance.
- **9101 trial decision log:** Atreides wears Sardaukar down and Ordos Harkonnen, each with waves of
  30-40% of its army at the nearest base; both weak houses have no army by minute 25-30 and their
  structures stand until 33-35. **90866:** spice runs out at minute 40; Brutal and Hard have spent
  their armies and Easy keeps 15,000 at home, sending its 2-9-unit share.

**Fix: FinishWhenLeading** (`[Force Concentration] FinishWhenLeading`, hashed, **on by default**;
`QuantBot::kForceFinishLeading`, bit 2097152 that V's removal freed): a whole-army house (Medium,
Hard, Brutal) whose team's ground army is worth more than the strongest enemy team's remembered army
(`finishLeading()`) sends its ground waves at the weakest known house - H's choice
(`finishTargetTeam`, `finishObjective`: remembered army plus 250 per known turret; its yard,
factories and refinery counted 20 tiles nearer) - instead of the nearest base. A house that does not
lead keeps the nearest objective, so H's cost (the mid-game house feeding the others, -0.167) is not
paid. In a 1v1 the weakest house is the only enemy; only the objective's production priority differs.

| FinishWhenLeading v trial default (3e67a4cb) | Games | Result |
|---|---|---|
| 4P DuneCity Brutal self-play, 24 seeds: time-outs | 24 each | 16 -> 13 of 24; eliminated per game 1.67 -> 1.96; first elimination median 37.6 -> 31.3 min; anyone by min 30: 8 -> 11 |
| 4P FFA head-to-head rs160 DuneCity | 48 | -0.013 (-0.19..+0.17) level |
| Fortress 1v1 / `/weak` (paired) / CY 1v1 | 48 / 48 / 50 | +0.000 (-0.42..+0.46) / +0.026 (+0.00..+0.08) / +0.040 (-0.52..+0.56), all level |
| Matrix FFA cells, undecided (skirmish 3-8P / cy 4P) | 28 / 8 each | 9 -> 5 / 2 -> 3; 6P DuneCity 3/4 -> 4/4 time-outs |
| Ladder, 72 games per pair (QB v QM, QH v QE, QM v QE) | 216 each | +0.15 -> +0.12 not shown, +0.81 -> +0.83 holds, +0.88 -> +0.85 holds |
| Seed 9101 / smoke 90866 | 1 each | eliminations 28.5 and 29.5 min, won at 57.9 / decided at 32.7 min |

**Decision and the rule.** The default rule asks for a head-to-head interval above 0; FinishWhenLeading
is level there (-0.013) and everywhere else, while it ends more 4P DuneCity games (16 -> 13 time-outs,
first elimination 6 minutes sooner) and makes both mandatory 1.0.848 tests pass. It goes on as the
1.0.848 release fix on that basis (Main, 2026-10-19: "a behaviour fix, not a looser threshold"); the
draw-rate gain is a direction over 24 seeds, not yet significant. Still open: the 6P DuneCity FFA cell
(0/4 decided), and 4P DuneCity self-play still times out in 13 of 24.

### Free-for-all: finishing the game, 1.0.852 investigation (branch `fix/ffa-finish`, protocol 97, save 9871)

Evidence: `~/Documents/projects/dunecity-results/ffa-finish/`. The reference is local 1.0.852,
6fd861ae, not the older 1.0.848 trajectory above. `base-*` has only observational harness changes;
`pal-*` adds the Palace/IX site gate alone; `c1-*` excludes zones from elimination; `c3-*` combines
that rule, zone target deprioritization and the site gate. These names describe experiments,
**not accepted defaults**. The final selection must follow the paired measurements below.

**What was diagnosed.** In the reference seed 9101 (`diag-c1-9101`, also reproduced in
`base-self4`), the winning army has not simply stayed home. New dispatches of 33–41k at minutes
41–58 join 14–52k of previously committed survivors: the new-wave percentage alone omits that
existing commitment. Its finishing teams progress from Sardaukar to Harkonnen to Ordos, rather
than changing away from the crippled house on each attack. At minute 60 its ground-army sample
has no stuck value, no defence assignment, 25,650 in waves and 32,660 free (only 6,400 inside its
base). These observations rule out the original all-army-at-home bug for this match; they do not
claim that every unit is attacking continuously.

The surviving cities in the first six reference games are not zones-only remnants: they retain
71–256 turrets, 25–80 other base structures and armies. In seed 9101 the losing Sardaukar house
has no army at minute 45 and is eliminated at 46.7; Harkonnen has 1,050 at minute 50 and is
eliminated at 52.7. Unit-v-unit combat remains substantial. Mapping the diagnostic's lethal-damage
attacker object IDs back to their built item types attributes 164 of Atreides' 487 hostile unit
deaths at minutes 30–40, and 151 of 285 at minutes 40–50, to known turrets; initial/unknown shooter
IDs remain unclassified. Turrets matter, but they are not the only source of attrition.

**An actual construction starvation bug.** The leading Atreides city stops completing structures
around minute 35 and stays at the same 299 zones, 119 turrets and 41 base structures through
minute 60, while holding about 48k credits at storage capacity. Its build diagnostics report a
funded heavy-factory backlog (six busy heavy factories, target 18). The later `palaceOverdue`
override replaces an earlier construction choice with a Palace **without checking for a site**.
Final placement rejects it (`no_site`), discarding that earlier choice again on the next pass.
The normal Palace selection and the analogous IX override have the same missing precondition.
The strategic cash reserve already rejects unsiteable projects; the final selection must do so too.

The site-gate fix checks `findPlaceLocation(...).isValid()` in all four IX/Palace selection rules,
including their overdue overrides. When no site exists, the previous choice survives and later
rules can still run. A future pass tries the strategic structure again using ordinary placement
invalidation; there is no extra retry timer or changed building price, target or military cap.
This is a planner correctness fix, not a new aggressive doctrine.

`[General Behavior] StrategicSiteGuards` in QuantBot Config is on by default, saved and hashed for
multiplayer. Turning it off restores the four old IX/Palace selection rules for same-build
comparisons; the pre-existing strategic cash-reserve checks are unchanged. The test-only
`strategic-sites-on` and `strategic-sites-off` styles differ only in that key.

**Zones and elimination are separate questions.** The shipped `House::isAlive` excludes walls and
non-combat transports/workers/ambient aircraft, but counts residential/commercial/industrial
structures. Roads and power lines are tile infrastructure, not a growing population of actual
buildings that independently keeps a house alive. Zones occupy real 2x2 structure footprints:
ordinary ground passability rejects their occupied tiles, just like other buildings. Their city
density/population growth is not resurrection of destroyed structure objects; replacement lots
are new construction orders. A targeting change that ignores zones is therefore not equivalent
to removing a cosmetic tile: it can change which obstacles the army clears and must earn its
own acceptance. Merely omitting zones from the defeat count has not established a draw-rate gain.

**Regression test and the old false-positive.** `quantbot_strategic_site_stall` continues the
preserved minute-35 seed-9101 save and restores its already-overdue Palace timer explicitly. To
make no-siting deterministic after a disk load rebuilds placement plans, bare rock/slab tiles on
every third row become sand. Roads, mountains, spice, existing buildings and city lots are left
untouched. The test verifies the actual no-Palace-site precondition rather than faking placement
cache answers, then bounds all-yard idling and storage-cap plateaus over six game minutes.
Normal disk saves rebuild these planning timers; only observer runtime checkpoints carry them.
The first continuation-only attempt passed with and without the fix and was discarded.

The matched fixture disables new Road, R/C/I zone and Rocket Turret orders in both arms while
preserving every existing road, city lot and turret, and the city's real population growth. Road
repairs and priority zoning bypass Palace arbitration; their incidental batches otherwise mask its
deadlock. Rocket Turret rules run ahead of the Palace: once 396bc43eb's Trooper capture reserve
changed the military picture, the legacy arm ordered four turrets between its idle spells and its
longest all-yard idle fell to two minutes (qualifier on 1920ecf8), so turrets are excluded for
the same reason. Overdue eligibility must be observed after real AI passes; the idle/cap bounds
and exact required legacy yard-starvation diagnostic are unchanged.
Idling is timed on every simulation tick, not rounded-down minute samples: a completion late in a
minute must not erase the following partial minute of a real over-two-minute all-yard stall.

The permanent driver now runs matched on/off styles in the same shared build. The guarded arm must
pass. The legacy arm must fail specifically with the yard-starvation diagnostic and report
`site_guards=0`; a precondition, compiler, crash or other failure cannot count as the negative control.
Only newly created run logs are eligible. Source `5e96cf13` passed this paired CTest in 42.29 s:

| Six-minute continuation | Guards on | Guards off |
|---|---:|---:|
| Completed structures | 13 | 1 |
| Longest all-yard idle plateau, minutes | 0 | 4 |
| Longest storage-cap plateau, minutes | 0 | 6 |

Evidence is under `build-int/strategic-site-stall/strategic-sites-{on,off}/continuation/`.
This proves the construction-starvation regression, not a cure for long FFA time-outs.

**Coverage distinction.** Existing `*-6p` arms are the mixed scenario-matrix cell
`6p-ffa-small-smallarmy` (QB/QH/QM/QE/AH/AM), not six identical bots. True six-player self-play now
uses the existing `vanilla-match.py --houses` list with `--ffa default`, for example
`--houses harkonnen atreides ordos sardaukar fremen mercenary --maps rs192-dunecity`.
Each house still has its own team; the four-house default and balanced head-to-head assignments
are unchanged. These genuine six-house and separate Fortress, `/weak`, CY and long-game
ladder checks have now completed; their receipts are below, not inferred from the mixed cell.

**Final-cycle scoring defect.** `FormationWaveMeasure::run` tests `game.finished` before its
callback. When `House::lose` decides a match in the last update, `VanillaMatch::tick` never observes
the final death. The 24-game 4P reference has nine winning games with a missing final-loser
`eliminated_s`; the Palace-only arm has eight. A **direct** `match_score.score_game` call treating
those raw blanks as survivors incorrectly labels every game as drawn. Raw `houses.csv` elimination
timestamps and `place` values are therefore defective. The existing standard `--report` path is
**not affected**: `vanilla-match.py::placings` already imputes missing nonwinner deaths at game
end before scoring. Prior standard FFA/RatioSM report estimates must not be declared invalid on
this evidence. The initial recovery calculation that bypassed `placings` was corrected.
The harness now calls an idempotent `recordEliminations` once after the loop as well as in each
tick, without running another game update or repeating sample/save hooks. An absent house is
unknown, not evidence of defeat; Natives are not entrants.

Original CSVs remain immutable. Recovered comparisons use each live `alive` flag and label an
`alive=0` house with a missing elimination time as **imputed final-tick death at the actual game
end**; this is a reconstruction, not an originally logged timestamp. Alive matrix houses use
`eliminated_s=-1`, which must not be interpreted as an elimination. The reconstruction changes
18 reference and 16 Palace-only house-score/drawn rows relative to a naive raw-data calculation,
not relative to the existing standard report. Palace-only remains level: recovered
4P mean-house paired score difference 0.000 (95% -0.0156..+0.0156), mixed 6P -0.0122
(-0.0330..+0.0052); time-outs are 15 -> 16 of 24 and 16 -> 17 of 24, respectively. A confirmed
planner correctness bug is not evidence that this fix cures FFA draw rates.

**Preserved verification.** Cluster ctest 20261024T122735-ctest-c4ed92 tested source 3b8fefec:
109/109 passed (mini 88, Pro 21). That receipt predates the new siting probe and six-house harness
extension. It is not a receipt for the final accepted behavior combination.

**Completed same-build site-guard acceptance (shared staging).** Genuine six-house self-play used
source `e1a44eb0`, all six playable houses as Brutal QuantBots on their own teams, rs192 DuneCity,
seeds 9101–9124 and the unchanged **120-game-minute** limit. Jobs
`20261024T201752-ffa6p-sites-on-ab3d19` / `20261024T201752-ffa6p-sites-off-e09f93`
completed all 24 games per arm. Both styles use the same lifecycle and differ only in
`StrategicSiteGuards`; no zone/elimination experiment is included.

| Genuine 6P measurement | Guards off | Guards on |
|---|---:|---:|
| Decided games | 4/24 | 3/24 |
| Games reaching the 120-minute limit | 20/24 | 21/24 |
| Eliminated houses | 91 | 90 |
| Mean per-game house placement score | -0.0851 | -0.0885 |
| Army value outside base in drawn-game samples from minute 105 onward | 53.2% | 51.8% |
| Drawn games with increasing kill value after minute 105 | 20/20 | 21/21 |

Paired per-game mean placement difference, on minus off: **-0.00347
[-0.01736, +0.00694]**, 24 paired seeds, level. This self-play score measures
decisiveness/draw penalties, not superiority against another controller. No armed house-minute
in the late draw window was classified as garrisoned (793 off / 819 on observations).
The draws remain real endgame/strategy limitations; these measurements do not show an
all-army-at-home freeze or justify changing the victory rule to force a winner.

All six house rows per game were checked, including raw timestamps for every defeated house:
no final-death fallback was needed. For example, on-rule seed 9101 records Mercenary's last defeat
at **5198.4 s**, the actual end time, with Fremen the sole survivor. This exercises the
post-loop `recordEliminations` fix in a naturally deciding six-house game.

The additional source-`09441f0b` acceptance jobs also completed:
`20261024T204426-sites-duel-645243`, `20261024T204427-sites-cy-8385ed`,
`20261024T204427-sites-ladder-on-ba8688` / `20261024T204427-sites-ladder-off-4bc400`.

| Check | Completed games | Reported score difference, on minus off [95% interval] |
|---|---:|---|
| Fortress head-to-head, 128/160/192, eight seeds, both assignments | 48 | +0.000 [-0.58, +0.54] |
| `/weak` versus `none`, matched against the guards-off `/weak` | 48 per arm | +0.000 [+0.00, +0.00] |
| CY starts, five maps, five seeds, both assignments | 50 | +0.000 [-0.48, +0.56] |
| Long-map Brutal versus Hard | 48 per arm | +0.00 [-0.05, +0.05] |
| Long-map Hard versus Medium | 48 per arm | -0.03 [-0.08, +0.00] |
| Long-map Medium versus Easy | 48 per arm | +0.00 [+0.00, +0.00] |

Fortress/CY use the canonical head-to-head own-minus-opponent score contrast; `/weak` and ladder
rows compare the same side in matched on/off setups. `/weak` is a test style, not a difficulty.
The three long-map difficulty orders remain positive in both arms; guards-on stronger-side
intervals are Brutal/Hard +0.51 [+0.23, +0.76], Hard/Medium +0.61 [+0.43, +0.80],
Medium/Easy +0.93 [+0.83, +1.00]. These are six seeds per long-map cell, not the separate
eighteen-seed full-tier release comparison. Level differences do not prove noninferiority.

Exact reports and derived activity/raw-elimination receipts are in
`ffa-finish/sites-acceptance/{duel,cy,ladder}-completed-report.txt`,
`ladder-{on,off}-completed-report.txt`, `six-player-completed-summary.json` and
`six-player-late-activity.json`; original CSVs and failed-attempt logs remain preserved.
The combined current game source subsequently passed 118/118 CTests at `e286003d100a`,
including the permanent positive/negative siting regression. Keep the site guards as a
construction-correctness fix, **not a claimed FFA draw-rate cure**. `FinishWhenLeading`
stays on; the unaccepted zone experiments remain excluded.

### Turret clusters and the held mass (`TurretClusters`, `MassHold`, 2026-11-21, default off)

**Trigger.** Stefan's MacBook Air save `nobuildup` (1.0.874, game minute 319, a 4P no-spice city
free-for-all on a symmetric 128x128 Random Skirmish map, Fortress bases, City 40,000, all four
houses QuantBot Brutal; his own house was already out). "The two weaker AIs are sending one unit in
at a time and killing them instead of building a big mass for a counter offensive with momentum."
Then: "for defence the AI should just build more rocket turret clusters and then build up, test it out."

**What the save shows (10-minute headless continuation, AI decision log).** Sardaukar has a 38,000
army and sends waves of 44-124 units. Harkonnen (2,800 army, ~270 credits) and Neutral (1,500,
~400 credits) launch no wave at all (`attack_deferred: outnumbered_front`, correctly), but every
Trooper they can afford goes straight into the base defence: `base_scramble` sends exactly one unit
60 (Harkonnen) and 47 (Neutral) times in ten minutes, against threats of 1,000-5,000 credits;
1-member musters are released after their 15 s timeout 30 and 31 times; an emergency response sent
one unit against a 6,529-credit threat. The sized defence (X) refuses an unwinnable answer for a
worker raid, not for an attacked building, and `SimpleArmyPolicy::reinforcements` / `sizedPool` send
whatever is in reach when it falls short. Turrets are not what is missing: at minute 349 Harkonnen
owns 313 rocket turrets, Sardaukar 211, Neutral 70 (city protection builds them; Harkonnen builds
~30 and loses 22-33 every 30 minutes). The perimeter-turret rule (U) never fired: it needs the
turret's price plus 750 credits, and every credit became a Trooper first.

**The switches** (`[Force Concentration]`, hashed only when on; code in `QuantBotForce.cpp`,
`QuantBotPlacement.cpp::findClusterTurretLocation`, `QuantBotBuildYard.cpp::chooseYardTurretCluster`,
the two defence paths in `QuantBotArmy.cpp`; constants in `ForceConcentrationPolicy.h`):

- `TurretClusters`: while outnumbered by the enemy estimate (125%), every core building (yard,
  heavy/light factory, barracks/WOR, refinery, port, high-tech, repair yard, in that order) is filled
  up to 8 turrets within 5 tiles, at most 40 in all. Each pass with a turret wanted and a legal site,
  every non-yard producer protects the turret's price (units wait) and the yard saves for it ahead
  of optional growth (`save_turret_cluster`, `turret_cluster`; power first for a Rocket Turret).
  Rocket Turrets when a yard can build them; while none can, the yard upgrade that unlocks them if
  the yard is allowed it now, else Gun Turrets. Sites: next to the cluster's turrets first, then
  facing the observed front, then close to the core. `turret_cluster_plan` traces the goal, the
  count and why nothing was ordered. History: v1 (one turret per 1,000 credits of the enemy lead,
  4 per core within 4 tiles, max 16) and v2 (per 1,000 credits of the whole estimate, 8 per core,
  max 40) never placed a turret in fresh games - a Fortress start rings each core with 12 Gun
  Turrets, and Rocket Turrets need a level-2 yard that the tech level does not allow in the first
  hour of this lobby (in a 60-minute trace the weak seat built no rocket turret by any rule).
- `MassHold`: our live turrets within 10 tiles of an attacked building (Rocket Turrets while powered)
  count towards its defence. When they and the troops already fighting cover the sized answer
  (1.5x the threat) nobody new goes (`defence_turret_covered`); when they plus every free troop
  within 40 tiles cannot even match the threat, nobody new goes either, and those troops gather at
  the home rally in Area Guard (`defence_mass_hold`; hunters are never recalled). Otherwise the
  sized answer is sent with the turrets counted. The emergency response path (assets not handled
  by the base scramble) applies the same two tests. Since 2026-11-22 only in city skirmish games
  (city simulation on, custom game); see "Default-change checks" below for why.

**Save continuation (30 game minutes, minute 319-349, every QuantBot on the arm's style; source
`82572fa41`, TurretClusters v1).** One
deterministic replay per arm, so a demonstration, not a statistic:

| Arm | Single-unit sends Harkonnen / Neutral | Harkonnen army 349 (units) / killed / lost | Neutral army 349 | Sardaukar army 349 / killed | Harkonnen waves |
|---|---|---|---|---|---|
| off | 139 / 144 | 2,500 (12) / 150,810 / 59,810 | 1,900 | 32,650 / 87,250 | none |
| TurretClusters (v1) | 118 / 155 | 2,350 (12) / 170,120 / 57,540 | 1,550 | 28,800 / 87,220 | none |
| MassHold | 1 / 29 | 3,650 (24) / 191,750 / 50,790 | 6,600 (33) | 32,950 / 56,660 | 9 (16-39 units) |
| both (v1 clusters) | 7 / 30 | 2,550 (18) / 209,200 / 53,280 | 690 | 28,150 / 50,410 | 5 (22-38 units) |

MassHold ends the trickle; the held Troopers become waves of 16-39 units (Harkonnen) and Neutral
ends with 33 units instead of 8. TurretClusters v1 found Harkonnen's cores already covered (313
turrets) and Neutral's core built up too densely for a legal site most of the time (770 of 903
searches found none); it ordered one turret.

**Fresh games: seat-only screen** (`tests/ai/scenario-matrix.py --cells 4p-ffa-fortress-nospice-city40k
--seat-style STYLE`, Stefan's lobby, 24 seeds, 120 minutes, AWS, source `14096ba62`; the candidate
is the first seat, rotated over Harkonnen/Atreides/Ordos/Sardaukar; results and `analyse.py` in
`~/Documents/projects/outputs/ai-nobuildup-20261121/v3/{control,turret-clusters,mass-hold,turret-mass}`).
Control replays to the same 24 digests at `82572fa41`, `c56b636f8` and `14096ba62` (the switches
are inert when off). 23 of 24 games time out at 120 minutes, so placement barely moves (seat score
+0.03 [+0.00, +0.09] for every arm: the one game in which the seat was eliminated in control); the
comparison is on the seat's own state, paired by game (95% bootstrap; bold = interval excludes 0):

| Metric (candidate seat) | control | TurretClusters | MassHold | both |
|---|---|---|---|---|
| mean army over the game | 9.8k | **-2.7k [-3.8, -1.7]** | -0.0k [-0.8, +0.7] | **-3.0k [-4.0, -2.0]** |
| share of all armies at 120 | 24.7% | -4.9 [-9.5, +0.3] | +1.9 [-2.6, +6.5] | **-7.0 [-10.2, -3.5]** |
| structures at the end | 270 | **+89.5 [+63.6, +120.8]** | **-8.4 [-16.5, -0.7]** | **+85.5 [+61.0, +117.5]** |
| enemy value killed | 212k | **-39.7k [-55.7, -24.4]** | -2.4k [-8.5, +3.3] | **-39.8k [-55.4, -25.4]** |
| own value lost | 212k | **-43.0k [-56.1, -29.1]** | -1.4k [-8.0, +4.1] | **-42.7k [-55.8, -28.8]** |
| kill - loss | +0.1k | +3.3k [-5.6, +12.6] | -1.0k [-8.0, +5.6] | +2.9k [-5.7, +11.6] |
| seat eliminated (of 24) | 1 | 0 | 1 | 0 |
| seat weakest in control (6 games): army share at 120 | 15.3% | +3.2 [-4.9, +13.4] | +5.5 [-1.1, +13.4] | +1.2 [-3.7, +7.5] |
| seat weakest in control: structures at the end | 224 | **+121 [+52, +215]** | -15.5 [-38.0, +5.8] | **+122 [+52, +217]** |

TurretClusters turns the seat into a turtle: about 90 more structures (the turrets), never
eliminated, a 28% smaller army and much less fighting either way - it does not build the army up.
MassHold keeps the army (a weak seat ends with a larger share, its sorties are slightly larger,
+1.6 [-0.2, +3.5] units at the peak away from base) but loses 8 more buildings a game: the
buildings its units no longer feed piecemeal are left to the turrets.

**Save continuation with the final code** (`14096ba62`, both switches): Harkonnen launches 7 waves of
29-51 units, Neutral kills 93k (off 76k) and keeps 312 buildings (off 286), Sardaukar kills 51k
(off 87k); Harkonnen keeps 551 buildings (off 594). TurretClusters placed 10-11 Rocket Turrets for
Neutral; Harkonnen's cores were already full (`goal_met`).

**240 minutes** (opt-in cell `4p-ffa-fortress-nospice-city40k-long`, 48 seeds, source `02841808d`,
results `~/Documents/projects/outputs/ai-nobuildup-20261121/long/`, `END_MINUTE=240 python3 long/analyse.py`).
These games do not finish either: 1 of 192 decided, 6 of 192 houses eliminated in control (3 of them
the seat), 5 / 2 / 1 with MassHold / TurretClusters / both.

| Metric (candidate seat, 48 games) | control | MassHold | TurretClusters | both |
|---|---|---|---|---|
| placement score | -0.28 | +0.02 [-0.03, +0.08] | +0.01 [-0.03, +0.06] | +0.01 [-0.03, +0.06] |
| seat eliminated | 3 | 2 | 1 | 1 |
| mean army | 9.8k | **-0.7k [-1.2, -0.2]** | **-2.7k [-3.6, -1.8]** | **-2.9k [-3.7, -2.0]** |
| share of all armies at 240 | 25.3% | -1.2 [-3.3, +0.9] | **-4.0 [-6.5, -0.9]** | **-4.4 [-6.5, -2.0]** |
| structures at the end | 262 | +2.2 [-6.4, +14.7] | **+85.5 [+71.2, +102.5]** | **+85.9 [+70.0, +105.0]** |
| kill - loss | -4.6k | -0.4k [-11.1, +10.0] | +12.8k [-0.8, +25.9] | **+15.8k [+4.4, +26.9]** |
| seat weakest in control (9 games): placement score | -0.50 | +0.19 [+0.00, +0.46] | +0.17 [+0.00, +0.42] | +0.17 [+0.00, +0.42] |
| seat weakest: kill - loss | -13.3k | -1.3k [-17.3, +14.4] | **+27.7k [+1.7, +54.0]** | **+23.3k [+5.8, +41.6]** |

**A range of maps** (Stefan: "try different maps, try a range of maps"; source `b5ab5a018`, 704 games
on AWS, results and `analyse.py` in `~/Documents/projects/outputs/ai-nobuildup-20261121/maps/`). The
candidate is the Brutal first seat with the switch; control plays the same game ids natively.
- `cv`: the 13 handmade control maps (Bottle Neck, Sihaya-Pip, Kleiner Lvl, Tuono-Blake, Mountain
  Pass, Wormhole, Habbanya-Froiud, Fortress, Fertile Basin, Enclaves, Alkozeltser 4, 4P DuneCity,
  Sardaukar Outpost), QB against QH/QM/QE/AH/AM, `--tier controls --control-diagnostics
  --control-seeds 10801 11810 12819 13828`.
- `cd`: the same maps in the DuneCity mod (`--control-mod dunecity`; the 4P DuneCity map plays the
  same four games in both sets).
- `mx`: Brutal v Hard on the four long ladder maps (128/160, vanilla/DuneCity, both starts) and the
  Random Skirmish 2/4/5/6/8-player and CY cells with a Brutal first seat (`--seeds-per-cell 6`).

Most of these games are decided (136 of 176 in control), so placement now separates the arms
(paired by game, 95% bootstrap):

| Set (games) | control seat score | MassHold | TurretClusters | both |
|---|---|---|---|---|
| `cv` handmade, vanilla (52) | +0.199 | -0.032 [-0.121, +0.055] | -0.057 [-0.298, +0.183] | -0.041 [-0.290, +0.209] |
| `cd` handmade, DuneCity (52) | +0.259 | +0.051 [-0.046, +0.159] | **-0.311 [-0.503, -0.124]** | **-0.372 [-0.579, -0.178]** |
| `mx` ladder, skirmish, CY (72) | +0.391 | +0.059 [-0.044, +0.178] | **-0.175 [-0.346, -0.014]** | **-0.174 [-0.350, -0.011]** |
| all (176) | +0.295 | +0.030 [-0.029, +0.093] | **-0.180 [-0.295, -0.067]** | **-0.193 [-0.313, -0.077]** |
| seat won / eliminated / time-outs | 81 / 60 / 40 | 87 / 57 / 38 | 61 / 76 / 46 | 61 / 77 / 51 |

**MassHold, four times the games** (same source `b5ab5a018` and result folders; 20 control seeds
`10801 + 1009 i` on each handmade set and 18 ladder seeds per cell, the games already played
skipped): 688 games per arm, 509 decided in control.

| Set (games) | control seat score | MassHold |
|---|---|---|
| `cv` handmade, vanilla (260) | +0.139 | -0.014 [-0.051, +0.023] |
| `cd` handmade, DuneCity (260) | +0.273 | +0.014 [-0.034, +0.062] |
| `mx` ladder, skirmish, CY (168) | +0.493 | +0.049 [-0.027, +0.127] |
| all (688) | +0.276 | +0.012 [-0.017, +0.042] |
| all without the 4P DuneCity map's duplicate games (668) | | +0.009 [-0.021, +0.040]; 2,000 resamples [-0.023, +0.041] |

Seat won / eliminated / time-outs: control 315 / 225 / 179, MassHold 323 / 224 / 168. 552 of the 668
games end with the same place, 58 better and 58 worse.

**Decision.** TurretClusters is rejected: where games are decided it loses (-0.18 placement over 176
games, 20 fewer wins, 16 more eliminations; worst in the DuneCity mod and on the long ladder maps).
Turtling keeps a house alive in a game nobody finishes, and costs it the games that do finish. It
stays a default-off switch, kept as negative evidence. MassHold is level (section 7.2): it removes
the trickle seen in the save and does not change how often the AI wins or loses, on any of the three
map sets. It stays default off; a default change for the behaviour alone would be a choice the
placement rule does not make, and would still need the Fortress/Brutal/`/weak` checks and the four
mandatory AI gates.

### Counter-punch, leader raids and ganging up (`CounterPunch`, `LeaderRaid`, `GangUpLeader`, 2026-11-21, default off)

Stefan: the held mass should become "a counter offensive with momentum"; "try different maps, not
just that map". A weak house cannot beat the leader's army head-on, so these three choose the
moment or the target (code: `QuantBot::directedWave()` in `QuantBotForce.cpp`, hooks in `attack()` and
`launchGroundHunt()`; constants in `ForceConcentrationPolicy.h`; derived each attack check from live
state and the saved wave/defence state, nothing new saved; `directed_wave` trace):

- `CounterPunch`: a ground defence at home in the last 90 s, no visible hostile ground fighter within
  14 tiles of our buildings, no tracked wave still hunting and none launched in the last 3 minutes:
  the available army leaves at once (army threshold, wave readiness, bundle and outnumbered gates
  skipped) for the house with the most visible ground value within 48 tiles of our base.
- `LeaderRaid`: 60% of the largest enemy army stands beyond 32 tiles of its base and our ground army
  is 1.5x its guard (its ground units and turrets within 24 tiles of its base centre): the army goes
  for the leader's production and economy, past the same gates.
- `GangUpLeader`: free-for-all, one enemy house has at least every other enemy's visible ground value
  combined and 1.5x ours: ordinary waves target it (no gate skipped).

A local check (8 games each, one Hard house against three Brutal) fired the counter-punch in 4 games,
the raid in 5 and the gang-up in 2, always for the candidate seat only.

**Screen** (source `98600ecb8`, AWS, seat-only, results and `analyse.py` / `confirm.py` in
`~/Documents/projects/outputs/ai-nobuildup-20261121/momentum/`): the `cv`/`cd`/`mx` sets above plus
new opt-in weak-seat cells (`skirmish/weak-1v1-qh-v-qb-rs128`, both starts, and
`skirmish/weak-4p-ffa-qh-v-3qb`, vanilla and DuneCity; the candidate is the Hard seat). Control and
MassHold reproduce the earlier `b5ab5a018` screen exactly. 224 games per arm, 181 decided in control:

| Set (games) | MassHold | CounterPunch | LeaderRaid | GangUpLeader | all four |
|---|---|---|---|---|---|
| `cv` handmade, vanilla (52) | -0.032 | +0.043 | -0.013 | -0.034 | -0.059 |
| `cd` handmade, DuneCity (52) | +0.051 | +0.045 | -0.040 | -0.040 | -0.025 |
| `mx` ladder, skirmish, CY (72) | +0.059 | **+0.142 [+0.031, +0.270]** | +0.047 | +0.002 | +0.019 |
| weak seat (48) | +0.040 | -0.017 | +0.010 | +0.007 | -0.092 |
| all (224) | +0.032 [-0.016, +0.084] | **+0.062 [+0.004, +0.122]** | +0.005 [-0.063, +0.074] | -0.015 [-0.044, +0.015] | -0.033 [-0.107, +0.040] |
| seat won / eliminated (control 86 / 100) | 93 / 97 | 95 / 97 | 88 / 100 | 86 / 103 | 86 / 103 |

**CounterPunch confirmation** on fresh games (16 new control seeds per handmade set, 12 more per
ladder cell; ids of the screen excluded; the 4P DuneCity map's `cd` duplicates dropped):

| Set | fresh games | CounterPunch | pooled with the screen |
|---|---|---|---|
| `cv` | 208 | -0.024 [-0.088, +0.040] | -0.010 [-0.070, +0.050] (260) |
| `cd` | 192 | -0.011 [-0.061, +0.038] | -0.006 [-0.051, +0.038] (240) |
| `mx` | 96 | +0.062 [-0.047, +0.180] | +0.096 [+0.016, +0.182] (168) |
| all | 496 | **-0.002 [-0.041, +0.037]**; 54 better / 55 worse / 387 same | +0.018 [-0.017, +0.053] (668) |

**Decision.** All three stay default off. CounterPunch's screen result (one of five arms clearing 0)
did not replicate on fresh games; overall it is level, with only a hint on the Brutal v Hard ladder
and skirmish set (pooled +0.096 includes the selecting games). LeaderRaid, GangUpLeader and the
combination are level; nothing helps the weak seat (a Hard house against Brutal ones loses about as
often). Across MassHold, TurretClusters and these three, changing when and where an outmatched
army fights does not change who wins; the gap is the army and economy itself.

### Economy: nuclear consolidation and palace districts (`NuclearConsolidation`, `PalaceDistricts`, 2026-11-21, default off)

Stefan: "needs to be economy and turtly and holding back forces ... palaces are an effective way to
boost value. you can delete buildings to make room to add them into residential / commercial areas.
furthermore you can delete windtraps and have nuclear to free up space." City simulation only.

Facts behind it (`config/ObjectData`, `CityEffects.h`, `docs/city-economy-balance.md`): a Wind Trap is
2x2, 300 credits, 100 power; a Nuclear Plant 3x3, 2,000 credits, 2,000 power (tech 6); a Palace 3x3,
2,000 credits (tech 8), pays R+C tax like a high zone and adds +40 land value within 8 tiles, and city
tax scales with the house's average land value. In the `nobuildup` save the weak houses own 38 and 25
Wind Traps, 4 and 2 reactors and no Palace (the leader 124 Wind Traps, 2 Palaces).

- `NuclearConsolidation`: from 10 Wind Traps a Nuclear Plant is the house's economy project (funded
  ahead of units) while the Wind Traps cannot be retired; once a reactor stands, all new city power
  capacity is a reactor (a yard that cannot build one defers to one that can unless power is short);
  Wind Traps are demolished, most lots around them first, while the rest covers demand, the city power
  reserve, the turret power buffer, the committed demand and one more Wind Trap - always keeping 2: a
  Wind Trap is the prerequisite of the reactor and of almost every other building (factories,
  refinery, radar, turrets, Police Station, Stadium, Airport). Since protocol 142 (Stefan,
  2026-11-27: "if it has space it should keep the windtraps, not blow them up") a Wind Trap is
  retired only while the base is low on building room: built out (fewer than 4 free 2x2 footprints,
  or no site for a production building) or fewer than 48 free rock tiles in build range
  (`ForceConcentrationPolicy::windTrapRetirementRoomLow`). Before it, a Construction Yard start on
  the 4P 160x160 DuneCity map retired 30 a game, every one with at least 202 free rock tiles; HANDOVER
  2026-11-27 has the measurement.
- `PalaceDistricts`: one Palace per 30 R+C lots (1-4; 1 with Only One Palace) is the project,
  funded ahead of units, sited where most R+C lots no palace reaches yet stand within 8 tiles (at least
  12); own lots of density at most 1 in its footprint are demolished through redevelopment.

Bugs found by the check games before the screen (all fixed, `333f5b420`..`1afd9ca57`): the city
generator choice turned the reactor order into a Wind Trap; yard selection dropped every chosen site
except Rocket Turrets and Police Stations (so Palace district sites, and the Gun Turret cluster sites
of `TurretClusters`, were re-sited by the ordinary search - the earlier TurretClusters screens placed
Gun Turrets by the city turret search, Rocket Turrets in clusters); retiring the last Wind Traps made
reactors unbuildable, so 33-53 new Wind Traps a game were built and retired again.

**Screen** (source `1afd9ca57`, AWS, seat-only; DuneCity maps: the 13 handmade maps in the DuneCity
mod, the DuneCity Brutal v Hard ladder maps, 2P and 6P Random Skirmish and the CY duel, the DuneCity
weak-seat cells, and Stefan's lobby at 120 minutes; results `~/Documents/projects/outputs/
ai-nobuildup-20261121/economy/`, `analyse.py`, `econ_metrics.py`, `confirm.py`), 136 games per arm:

| Set (games) | Nuclear | Palace | both | both + MassHold | both + MassHold + TurretClusters |
|---|---|---|---|---|---|
| handmade, DuneCity (52) | -0.006 | +0.017 | +0.036 | -0.039 | **-0.296** |
| DuneCity ladder, skirmish, CY (36) | **+0.212** | **+0.106** | **+0.281** | **+0.281** | +0.022 |
| weak seat (24) | **+0.264** | +0.014 | **+0.233** | **+0.299** | -0.031 |
| Stefan's lobby (24; tech 5, no reactor or palace in 120 min) | 0 | 0 | 0 | +0.028 | +0.056 |
| all (136) | **+0.100 [+0.018, +0.191]** | +0.037 | **+0.129 [+0.043, +0.223]** | **+0.117 [+0.024, +0.216]** | -0.103 |
| seat won / eliminated (control 45 / 43) | 54 / 34 | 48 / 39 | 58 / 34 | 58 / 36 | 38 / 52 |

**Confirmation** on fresh games (16 new handmade seeds, 12 more per DuneCity ladder map, the weak-seat
cells raised to 16 seeds; source `59a11e2a1`; screen ids excluded), 280 games per arm:

| Set | both | both + MassHold |
|---|---|---|
| handmade, DuneCity (208) | -0.003 [-0.067, +0.060] | +0.021 [-0.056, +0.098] |
| DuneCity ladder, skirmish (48) | +0.042 [-0.083, +0.172] | +0.099 [-0.078, +0.281] |
| weak seat (24) | +0.170 [-0.170, +0.524] | +0.201 [-0.087, +0.531] |
| all fresh (280) | +0.020 [-0.041, +0.080] | +0.050 [-0.021, +0.120] |
| seat won / eliminated (control 126 / 79) | 128 / 77 | 139 / 71 |
| pooled with the screen (392) | +0.059 [+0.006, +0.113] | +0.075 [+0.016, +0.135] |

The economy itself grows on fresh games (handmade DuneCity maps, 208 games, both / both + MassHold):
population at minute 60 **+4,174 / +6,171** (+8% / +12%), tax at minute 60 **+1,664 / +2,080**
(+14% / +18%), mean army **+1.6k / +2.0k** (+9% / +11%), all intervals above 0.

**Targeted confirmation** (pre-registered: economy + MassHold against control, fresh games only, on
the weak seat and generated DuneCity maps where the effect showed; source `c80e83a01`; the weak-seat
cells raised to 48 seeds, new 160x160 DuneCity weak-seat cells, 30 more seeds per DuneCity ladder map;
`economy/target.py`), 288 games per arm:

| Set | fresh games | economy + MassHold | better / worse / same | seat won / eliminated (control) |
|---|---|---|---|---|
| weak seat, 128x128 (1v1 both starts, 4P FFA) | 96 | +0.104 [-0.018, +0.234] | 12 / 6 / 78 | 29 / 61 (23 / 67) |
| weak seat, 160x160 | 72 | +0.132 [-0.002, +0.271] | 11 / 5 / 56 | 25 / 43 (21 / 45) |
| Brutal v Hard ladder, DuneCity 128/160 | 120 | +0.044 [-0.023, +0.117] | 5 / 2 / 113 | 94 / 25 (91 / 27) |
| all | 288 | **+0.086 [+0.025, +0.148]** (2,000 resamples [+0.027, +0.150]) | 28 / 13 / 247 | 148 / 129 (135 / 139) |

The confirmation holds: on generated DuneCity maps, and above all for the weaker house, economy +
MassHold places better than the native AI. On the handmade DuneCity maps it stays level.

**Decision.** Both stay default off for now. The economy package is the first change in this series
that measurably strengthens the AI: a larger city, more tax and a larger army, replicated on fresh
games; better placement where the AI is the weaker side or on generated DuneCity maps (positive in the
screen and in the confirmation), level on the handmade DuneCity maps. MassHold on top is slightly
better in every set. Turret clusters undo it. The fresh-game interval alone still includes 0 (the
pooled one, which includes the selecting screen, does not); the targeted confirmation above then
cleared 0 where the effect lives. A default still needs the Fortress/Brutal/`/weak` checks and the
four mandatory AI gates (MassHold also acts outside the city simulation).

### Land value, used liberally (economy v2-v4, 2026-11-21, default off)

Stefan: "we should use it more liberally - we want the ai to increase its land value to get more tax.
why would we limit when it is executed on"; then "we only need one stadium, palaces are more efficient
otherwise" and "if we don't have tech 8 then yes you could look at stadiums". All screens seat-only on
the same game ids as the economy controls (AWS; `economy/v2.py`, `stadiums.py`, `vN.py`); a control
re-run on the new source matched all 72 digests.

| Version (economy + MassHold) | Rule changes | all vs control | Brutal v Hard DuneCity (204) | weak seat 128 (144) | Stefan's lobby 120 / 240 min |
|---|---|---|---|---|---|
| v1 (`1afd9ca57`) | reactor from 10 Wind Traps; 1 Palace per 30 lots, max 4, 12 lots | screen +0.117, targeted fresh +0.086 | +0.177 | +0.250 | +0.028 / - |
| v2 (`c4d1eddfa`) | reactor from 3 Wind Traps; Palace in every 8-lot district, no cap; one Stadium | **-0.445** (704) | **-1.005** | **-0.394** | +0.045 / - |
| v3 (`ef6f3e84b`) | reactor from 10 again; Stadium districts before Palaces unless outnumbered | +0.030 (800) | +0.058 | -0.035 | +0.149 / **+0.189** |
| v4 (`56324d70`) | while outnumbered the v1 Palace limits and no Stadium project | +0.041 [-0.001, +0.083] (800) | +0.085 | +0.034 | +0.149 / **+0.189** |

- The v2 loss was all the reactor threshold: NuclearConsolidation from 3 Wind Traps alone lost -1.031
  in the Brutal v Hard duels (49 wins against 154); the liberal Palace districts alone were level
  (-0.041 [-0.139, +0.056]). A 2,000-credit reactor before any army loses the opening.
- Stadium districts before tech 8 (StadiumDistricts) are what wins Stefan's tech-5 lobby: +0.240 at
  120 minutes and +0.240 [+0.094, +0.405] at 240 minutes on their own; the seat won 8 of 48 240-minute
  games where control won none (every control game a time-out). The same Stadiums cost a weak house at
  tech 5 -0.208 [-0.389, -0.056].
- Against v1, v4 is +0.122 in the lobby and level on handmade and duel maps, but -0.119 [-0.233, -0.010]
  for the weak seat: a house that will fall behind spends on Palaces before it is outnumbered.

**Decision.** All default off. Liberal land-value spending pays where a house is not pressed (Stefan's
long no-spice lobby: the first change that wins games there) and costs a weaker house in fast games;
v1's limits remain the best for the weak seat. The open design question is when to spend liberally
(e.g. only from cash above a reserve, not ahead of units).

### Spare cash and landmark anchoring (economy v5, `LandmarkAnchoring`, 2026-11-21, default off)

**v5** (`fa2793f30`) answers the open question above. The core projects keep v1's priority, funded
ahead of units: a reactor from 10 Wind Traps, and one Palace per 30 R+C lots (at most 4, 12 lots per
site). Everything beyond them is bought only from cash `kSpareCashReserve` (2,000) above its price, and
never saved for. That covers more Palaces (8-lot districts), the one Stadium, Stadium districts before
Palaces, and a reactor below 10 Wind Traps.

**LandmarkAnchoring** comes from a human builder's game on the MacBook Air (1v1, 160x160 DuneCity,
tech 9, against QuantBot Brutal). It was decoded from `replay/auto.rpl`; the recipe is in
`outputs/ai-nobuildup-20261121/builder-game/`. The first Stadium went down at minute 6 with no lot near
it, and 37 R/C lots then filled its 8-tile reach. The second landmark had 16 lots before it and 28
after, the Palace 31 and 13. No industrial lot was within 8 tiles of a landmark, and 72% of all 149
lots ended in a landmark's reach. Power was nuclear only from minute 3. At city year 10 the human's land
value was 116 against the AI's 67, and its tax was four times the AI's. With the switch on:

- an R/C lot inside an own (or reserved) Palace or Stadium's reach scores `kLandmarkLotBonus` (+60),
  and an industrial lot -60;
- a landmark site counts free buildable tiles in its reach (inside build range, outside other
  landmarks) as room, one lot per 6 tiles, alongside the lots already there;
- the first landmark is planned once the house has 4 R+C lots.

Local check games (Brutal v Hard and weak seat, 60 min, 4 seats per arm): every anchored site counted
room (up to 17 lots), and 48% of R/C lots ended in reach against 44% without anchoring.

Screen: seat-only on the same game ids as v1-v4 (`economy/v5cmp.py`, `v5econ.md`), 800 games per arm.

| Set (games) | v5 vs control | v5 + anchoring vs control | anchoring vs v5 | v5 + anchoring vs v4 | v5 + anchoring vs v1 |
|---|---|---|---|---|---|
| handmade DuneCity (260) | +0.040 | **+0.083** | +0.042 | **+0.064** | **+0.073** |
| Brutal v Hard mix (204) | **+0.073** | **+0.081** | +0.008 | -0.004 | -0.018 |
| weak seat 128 (144) | +0.063 | +0.056 | -0.007 | +0.023 | -0.097 [-0.201, +0.004] |
| weak seat 160 (72) | +0.082 | **+0.160** | +0.078 | +0.122 | +0.028 |
| weak seat tech 5 (48) | -0.083 | -0.083 [-0.264, +0.083] | 0 | +0.125 | - |
| Stefan's lobby 120 / 240 min (24 / 48) | +0.083 / **+0.109** | +0.149 / **+0.137** | +0.066 / +0.028 | 0 / -0.052 | +0.122 / - |
| all | **+0.054 [+0.018, +0.091]** | **+0.080 [+0.041, +0.119]** | +0.025 [-0.005, +0.056] | **+0.039 [+0.002, +0.076]** | +0.009 [-0.029, +0.047] (704) |

For reference on the same 800 ids, v4 against control is +0.041 [-0.001, +0.083]. On the 704 ids
without tech 5 and the 240-minute lobby, v1 against control is +0.078 [+0.036, +0.120].

The economy (difference from control, all six sets; bold = interval excludes 0):

| | control | v1 | v4 | v5 | v5 + anchoring |
|---|---|---|---|---|---|
| tax at minute 60 | 11,125 | **+2,380** | **+2,387** | **+3,029** | **+3,249** |
| tax at the end | 12,108 | **+2,365** | **+2,659** | **+3,359** | **+3,724** (+31%) |
| population at minute 60 | 47,736 | **+7,324** | **+5,009** | **+8,945** | **+8,687** |
| mean army | 12.5k | **+1.6k** | **+1.4k** | **+1.4k** | **+1.6k** |
| enemy value killed, lobby 120 | 211.7k | -2.4k | **+79.3k** | **+38.7k** | **+60.0k** |

**Reading.** Spare-cash extras keep most of v4's lobby gain and none of its weak-seat cost against
control. Anchoring adds tax on top, and v5 + anchoring is the best version against control on these
800 games. It is level with v1 overall; the one soft spot is the weak seat at 128x128 against v1
(-0.097, interval just reaching 0). In the 240-minute lobby v4 still wins most often.

**Confirmation** (pre-registered before any fresh result: v5 + anchoring against control, and against
v1; fresh games only; all arms on source `95b6752d2`; `economy/confirm5.py`, `confirm5.md`), 452 games
per arm: handmade DuneCity on 20 new seeds (40801 + 1009i) and the Brutal v Hard DuneCity ladder on
seeds 49-96.

| Set (games) | v5 + anchoring vs control | v5 + anchoring vs v1 | v1 vs control |
|---|---|---|---|
| handmade DuneCity (260) | **+0.131 [+0.062, +0.202]** | +0.007 | **+0.124** |
| Brutal v Hard ladder 128/160 (192) | +0.059 [-0.018, +0.138] | +0.018 | +0.040 |
| all (452) | **+0.100 [+0.049, +0.154]** | +0.012 [-0.030, +0.054] | **+0.088 [+0.040, +0.139]** |
| seat won / eliminated (control 242 / 109) | 277 / 97 | (v1 273 / 101) | 273 / 101 |

On the same fresh games, v5 + anchoring adds **+2,829 tax at the end** (+22%), **+6,768 population at
minute 60** and **+1.8k mean army** over control; v1 adds +2,448, +5,710 and +1.7k. The differences
from v1 (+381 tax, +1,058 population) are not significant.

**Decision.** v5 + anchoring is confirmed on fresh games as the strongest economy package so far: as
strong as v1 where v1 is strongest, with the most tax, and the only version that also wins Stefan's
lobby against control (+0.137 at 240 minutes). It stays default off. A default needs the
Fortress/Brutal/`/weak` checks (tech-5 weak seat -0.083 [-0.264, +0.083] in the screen) and the four
mandatory AI gates; MassHold, part of the package, also acts outside the city simulation.

### Default-change checks (economy v5 + anchoring, 2026-11-22)

Stefan: "yes run them". Results and scripts: `~/Documents/projects/outputs/ai-nobuildup-20261121/default-checks/`
(`defchk.py`, `defchk.md`).

**Fortress, Brutal and the weaker house** (staging `203b693d5`, AWS, 1,152 games; the candidate is the
first QuantBot seat with `--seat-style economy-anchor`, control plays the same game ids natively;
paired placement difference, 95% bootstrap). The Fortress duels are new opt-in scenario cells
(`skirmish/fortress-1v1-{qh,qb}-mirror-rs{128,160,192}`, vanilla and DuneCity, both starts: the
`formation-duel.py` Fortress duel, which cannot take a seat style). The tech-5 weak-seat cells now
have 48 seeds; the screen's first 16 replay unchanged.

| Check | games | control seat score | difference [95% CI] | better / worse / same | time-outs cand (control) |
|---|---|---|---|---|---|
| Fortress 1v1, Hard mirror, vanilla / DuneCity | 48 / 48 | -0.125 / +0.021 | +0.016 [+0.000, +0.047] / +0.052 [-0.104, +0.219] | 1/0/47, 6/4/38 | 1 (0), 10 (4) |
| Fortress 1v1, Brutal mirror, vanilla / DuneCity | 48 / 48 | -0.167 / -0.078 | +0.042 [+0.000, +0.125] / -0.016 [-0.125, +0.078] | 1/0/47, 1/1/46 | 0 (0), 2 (3) |
| **Fortress, all** | 192 | -0.087 | +0.023 [-0.026, +0.076] | 9 / 5 / 178 | 13 (7) |
| Brutal seat v Hard, vanilla long ladder 128/160 | 96 | +0.542 | +0.042 [+0.000, +0.104] | 2 / 0 / 94 | 0 (0) |
| **Brutal, all** (Brutal mirrors + vanilla ladder) | 192 | +0.210 | +0.027 [-0.010, +0.073] | 4 / 1 / 187 | 2 (3) |
| weak seat, vanilla: 1v1 Hard v Brutal / Hard v three Brutal | 96 / 48 | -0.583 / -0.000 | +0.000 / -0.028 [-0.111, +0.056] | 0/0/96, 2/5/41 | 0 (0), 0 (1) |
| weak seat tech 5, DuneCity: screen seeds / 32 fresh seeds | 48 / 96 | -0.083 / -0.229 | -0.083 [-0.264, +0.083] / +0.076 [-0.014, +0.174] | 4/6/38, 9/3/84 | 0 (0) |
| **weak seat, all** | 288 | -0.285 | +0.007 [-0.037, +0.053] | 15 / 14 / 259 | 0 (1) |

Not worse anywhere; the tech-5 dip does not replicate on fresh seeds. DuneCity screen and
confirmation games (the strength evidence) are above.

**Mandatory gates, defaults on** (gate-only commit `709a3e8ef` on branch
`candidate/economy-anchor-default`: the five switches default to true; staging unchanged).
`quantbot_all_against_atreides` 6/6 (29.6-35.0 min), `quantbot_all_against_atreides_dune2r` 7/7,
`quantbot_ffa_army_deploys` PASS (seed 9105 eliminates at 26.6 min), `dunelegacy_tests` PASS;
**`quantbot_scenario_matrix` FAIL** on both AWS workers: `ladder/QH-v-QE-rs-vanilla/vanilla/29505`,
Easy won at 42.77 min. The same smoke test passes at staging `203b693d5` (defaults off).

**Cause: MassHold in vanilla.** The failing game with `--style mass-hold` alone is identical to the
whole package (Easy at 42.77 min); without it Hard wins at 22.4 min. The city switches never run in
vanilla. Decision log (`--keep-traces`, Hard house): without MassHold, attacks on its buildings bring
the whole army 67 times (`base_scramble`), 12 worker defences are declined, and it attacks at 16.9
min (24 units) and 20.7 min (40); with it, `base_scramble` 14, `defence_mass_hold` 124 (troops in
reach plus turrets below the threat while its army is busy elsewhere), `defence_turret_covered` 66,
227 sized worker defences declined, and no wave after 5.7 min (army threshold 7,000, it peaks at
6,500). Easy raids it 20 times with 2-8 units, its harvesters fall from 25 (minute 24) to 1 (36),
and it never rebuilds. One seed, not a ladder shift: Hard v Easy on the 90 vanilla ladder games
with every QuantBot on the package wins 89 (88 without, 2 time-outs).

**MassHold is now scoped to city skirmish games** (`QuantBot::massHoldActive()`: switch on, city
simulation on, custom game - the economy package's scope). Vanilla, Dune2R and campaign games no
longer hold. Evidence for the scope: in vanilla MassHold measured -0.014 [-0.051, +0.023] (260
handmade games, above) and changed 1-7 of 48 games per vanilla set here, while Stefan's trickle
complaint and the package's gains are all in DuneCity city games; there it behaves exactly as
screened (city mode follows the mod). The vanilla MassHold rows above were measured before the scope.

**After the scope (staging `a1627066a`, candidate `2382b8620`).** All five gates pass:
`quantbot_all_against_atreides` 6/6 (29.6-35.0 min), `quantbot_all_against_atreides_dune2r` 7/7
(30.95-34.81 min), `quantbot_ffa_army_deploys` PASS (seed 9105: eliminations at 26.6, 28.3 and 33.6
min), `quantbot_scenario_matrix` PASS (29505: Hard wins at 22.38 min), `dunelegacy_tests` PASS. Checks
that the scope changed only vanilla: the smoke game pair with `--style economy-anchor` replays the
baseline exactly (QH at 1342.8 s and 1431.8 s); the 96 DuneCity Fortress candidate games are
identical to the pre-scope run; the 48 vanilla weak-seat FFA candidate games are identical to
control. So the vanilla rows of the table above are now exactly 0 and its DuneCity rows stand.

**Decision: on by default** (Stefan, "yes run them" to the default-change checks; MassHold,
NuclearConsolidation, PalaceDistricts, StadiumDistricts and LandmarkAnchoring default to true in
`QuantBotConfig.cpp`; the code tree is the gated candidate's). It beats control on fresh games
(+0.100 [+0.049, +0.154], 452 games), is not worse on Fortress, Brutal or the weak seat, passes the
four mandatory AI gates and the unit tests, and acts only in city skirmish games. The play style
`economy-anchor` now equals the default; an off arm needs those five set to false.
`perf_regression` passes on the Mini at `7db8baf56` (budget used: CPU mean 0.033/0.250, house p99
0.044/1.000, house max 2.678/10.000, eight-house CPU p99 1.182/1.600, frame CPU p99 4.100/5.500,
main-loop frame p99 4.815/8.000, menu other 0.001/0.300).

### Palaces in mature cities, Palace guards and the residential-only Palace (2026-11-22)

Stefan, testing the default on his MacBook Air with the `nobuildup` save: "i can see the ai destroying
windtraps but not residential to place palaces"; then "i think the reason the palace district change
didn't have much impact is because it isn't actually being done", "the ai isn't defending palaces wit
rocket turrets" (save `notdefendpalace`, a 4P 160x160 DuneCity 1v3 FFA at tech 9, minute 4), "you
want to protect from ornithopts, so one or more is fine", and "nerf palaces slightly make it only have
1 redisential not residential and commercial". Results and scripts:
`~/Documents/projects/outputs/ai-nobuildup-20261121/palaces/` (`screen.py`, `screen.md`, `replay.py`).

- **Why no Palace in a mature city.** A Palace or Stadium site may only demolish own R/C lots of
  density 0-1 (`kPalaceClearDensity`), at most 4, no civic overlay; a city at minute 300+ has no such
  footprint, so no site is legal.
- **`PalaceDenseClearing`** (hashed, **on by default since `ea8d768e0`**): denser own lots may go too.
  Each demolished lot costs its whole tax in the site score's unit (10 per reached lot gaining the
  landmark's +40): `landmarkClearCost` = 30 at density 0-1 as before, else 30 + 10 x density x land
  value / 40; a site that clears a dense lot must still net the district minimum.
- **`PalaceTurrets`** (hashed, default off): every own Palace keeps `kPalaceGuardTurrets` = 1 Rocket
  Turret (anti-air; Gun Turrets neither count nor stand in) within 5 tiles, planned after the economy
  projects and bought only from cash above the city working reserve and any Palace or reactor savings,
  never saved for.
- **Residential-only Palace** (city rule, `53829fe83`, docs/city-economy-balance.md): one residential
  zone's population and supply, no commercial half; its own tax halves at top density (it never had
  the 2x zone boost); its +40 land value is unchanged. The next release bumps the network protocol.
- **Measurement:** `DUNECITY_LANDMARKS` per sample minute (Palaces, Stadiums, Nuclear Plants, Wind
  Traps standing and built) as scenario-matrix `samples.csv` columns. The probe emits these samples only
  in `--control-diagnostics` games (the handmade maps), not in ladder, weak-seat or lobby cells.

**Save replays** (Mini; one deterministic run per arm, a demonstration): `nobuildup` minute 319-349 -
off, the leader checks Palace sites 909 times and finds none; with dense clearing all 364 checks find
a site and it builds 2 Palaces (first at minute 328). `notdefendpalace` minute 4-40 - dense clearing
changes nothing (young cities have legal sites); the first PalaceTurrets (4 turrets, from cash 2,000
above the price) ordered 2 turrets in 36 minutes (the houses hold ~400 credits; a Rocket Turret costs
250) and a house still lost its Palace; bought when cash covers it (4, then 1 Rocket Turret) the house
that lost its Palace kept it.

**Screen** (staging `67225b6bc` for control and dense, `ee021b131` for turrets and both - the
control's 72 weak-seat-160 games replayed there with identical digests; seat-only against the
economy-package default, 716 games per arm, AWS, paired placement, 95% bootstrap):

| Set (games) | control seat score | dense | turrets (1 Rocket Turret) | both |
|---|---|---|---|---|
| handmade DuneCity (260) | +0.241 | -0.007 [-0.016, +0.000] | -0.006 [-0.025, +0.013] | -0.008 [-0.027, +0.012] |
| Brutal v Hard ladder 128/160 (192) | +0.467 | +0.003 [-0.012, +0.020] | -0.005 [-0.036, +0.022] | -0.001 [-0.031, +0.026] |
| weak seat 128 (144) | -0.419 | +0.005 [+0.000, +0.014] | +0.005 [+0.000, +0.014] | +0.013 [+0.000, +0.035] |
| weak seat 160 (72) | -0.378 | +0.003 [-0.003, +0.014] | **+0.051 [+0.001, +0.125]** | +0.050 [+0.000, +0.125] |
| Stefan's lobby 240 min (48) | -0.266 | +0.023 [+0.000, +0.068] | +0.000 | +0.023 [+0.000, +0.068] |
| all (716) | | +0.001 [-0.005, +0.007] | +0.002 [-0.010, +0.015] | +0.006 [-0.007, +0.019] |

**Are Palaces built?** On the handmade DuneCity maps the seat house (control) builds at least one
Palace in 58% of games (about 7 per such game), a Stadium in 62%, a reactor in 70%; it loses 6% of
the Palaces it builds. So Palace districts do happen on generated cities of these lengths; they fail in
mature cities. Paired against control on those maps: dense +0.2 Palaces built [-0.0, +0.4], tax +125
[-37, +305]; turrets -0.4 Palaces built [-0.8, -0.1], Palaces lost -0.05 [-0.12, +0.02], tax -151
[-672, +393] - the guard was paid from Palace savings.

**Decision.** `PalaceDenseClearing` goes on by default: level everywhere and never worse, slightly
positive on Palaces and tax, and it is the behaviour fix for the mature-city failure Stefan saw (the
FinishWhenLeading precedent: a level behaviour fix, not a looser threshold). `perf_regression` passes
on the Mini at `ea8d768e0` (CPU mean 0.032/0.250, house p99 0.044/1.000, house max 2.264/10.000,
eight-house CPU p99 1.235/1.600, frame CPU p99 4.070/5.500, main-loop frame p99 4.710/8.000).
The five gates pass at `ea8d768e0` (`quantbot_all_against_atreides` 6/6,
`quantbot_all_against_atreides_dune2r`, `quantbot_ffa_army_deploys`, `quantbot_scenario_matrix`,
`dunelegacy_tests`), as they did at `67225b6bc` with the residential-only Palace.

**PalaceTurrets re-screen** (waiting for Palace and reactor savings; `ea8d768e0`, against the new
default with dense clearing on, 668 games per arm): placement +0.003 [-0.008, +0.013] (handmade
+0.003, Brutal v Hard -0.004, weak seat 128 +0.009, 160 +0.006, all level). On the handmade maps it
still builds 0.63 fewer Palaces [-1.18, -0.15] (control 4.47 a game), 0.61 fewer standing at the end
[-1.16, -0.13], loses 0.02 fewer [-0.10, +0.05] (control 0.22), tax -494 [-1,155, +114]. The guard
does not pay for itself where Palaces are rarely lost (in these games 5% of them, from any cause);
the turrets also take tiles in the districts that lots and the next Palace's footprint would use.
**`PalaceTurrets` stays off**, kept as the switch for games where ornithopters do hunt Palaces
(Stefan's `notdefendpalace`, where it kept a Palace alive).

**Release 1.0.876 probes (2026-11-22).** Two nightly probes failed once the package went on by
default. `quantbot_growth_installments` case 0: a city over the Stadium threshold with the Stadium's
prerequisite (a Radar) missing saved for its first Palace (`save_palace_district`, LandmarkAnchoring)
instead of ordering the Radar, so its residential valve stayed pinned at 0. The economy project now
gives up the yard whenever a required civic (the Stadium or Airport, its prerequisite or the yard
upgrade that unlocks it) or urgent protection claims it, the same rank the civic already had over
planned reactor capacity. `quantbot_whole_army_dispatch` built a raid (14 Siege Tanks on a Wind
Trap) that the 13 troops in reach cannot match, which MassHold holds by design (nobody new goes,
hunters keep hunting); the probe now checks that hold with MassHold on and the sized answer with
MassHold switched off for the bot.

### Parks in the districts (`ParkDistricts`, 2026-11-21, default off)

Stefan suggested introducing parks from the original Micropolis. The Park structure (item 89, save 9888,
protocol 131; docs/city-economy-balance.md, "Parks") is the Micropolis park tool: 1x1, 10 credits, one
+15 park-terrain source, about +7 land value on its 3x3 terrain block and +1 next door, never developing
its own block. `[Force Concentration] ParkDistricts` (default off, hashed when on; `QuantBotParks.cpp`,
`ParkDistrictPolicy.h`) lets QuantBot plant them in city Custom games: after the economy project, one
park at a time (none queued or unplaced), at most one per two own R+C lots (from 4 lots), never during
an air, ground or economy defence. The site is the legal tile in the 3x3 terrain block that adds the
most land value to our R/C land-value blocks (at least 4 summed, capped at 250 per block): open ground
first, then a road tile whose removal keeps every road connection and every neighbouring lot a side for
its road. The `city-park` skirmish probe has a qBotMedium plant three parks beside its lots in about
four minutes of a generated DuneCity match.

**Screen** (commit `4e3969db6`, AWS, seat-only `park-districts` overlay; results
`~/Documents/projects/outputs/ai-nobuildup-20261121/economy/parks/`, `analyse.py`, `summary.md`), paired by
game against the economy screens' controls. A re-run of 36 of those control games on the park commit
matched every digest, outcome, place and minute, so the item-89 change leaves the native game as it was.

| Set (games) | ParkDistricts v control | seat won / eliminated (control, parks) | time-outs (control, parks) | structures at end | army at end (k) | enemy value killed (k) |
|---|---|---|---|---|---|---|
| Stefan's lobby, tech 5, no spice, 120 min (24) | +0.045 [+0.000, +0.122] | 0/1, 0/0 | 24, 24 | **+58.8** | **+2.4 [+0.4, +4.4]** | **+11.1 [+2.2, +20.4]** |
| weak seat 128, Hard v Brutal (144) | +0.032 [-0.091, +0.154] | 29/102, 33/103 | 17, 10 | +15.1 | +1.3 | -2.1 |
| DuneCity ladder + skirmish + CY (204) | -0.005 [-0.100, +0.090] | 154/45, 154/46 | 5, 4 | +14.8 | +0.3 | **-13.4 [-24.8, -2.6]** |
| all (372) | +0.013 [-0.059, +0.083] | | | | | |

These full-tier sets record no tax or population samples; the extra structures are the parks (about 59
per seat in the lobby's 40k cities). In the lobby the parks seat ends with a larger army and kills more,
which fits more tax in the long no-spice game; it is never eliminated there, but every lobby game still
times out. Elsewhere placement is level; on the generated ladder maps the seat kills less.

**Decision.** Default off. Parks are cheap and harmless to placement here (no set worse; the lobby's
interval touches 0 from above), but the screen does not clear the default rule. A next step would be the
lobby at 240 minutes and parks combined with the economy package, where land value already pays.

### Redevelopment for land value (`RoadLaneParks`, `LotParks`, `PollutionRelocation`, `IndustrySeparation`, 2026-11-27, default off)

Stefan, from the Spectator view of a Brutal AI city (the Air's `low.dls`): "there's still lots of low
value ... the AI could benefit from demolishing and rebuilding to either remove pollution from an area
... or by adding in more palaces or parks ... it has lots of 2 lane roads which is a waste".

**What holds the value down** (`tests/ai/land-value-audit.inc`, `land-value-continuation.py`; the
save at minute 17 of its clock, three city houses). A lot's land value is the Micropolis sum: a
distance term `(34 - d/2) * 4` to its cluster's zone centre, park terrain and sand, minus pollution
and 20 for crime over 190, plus the Palace/Stadium stamp. The audit recomputes the distance term and
reads the rest from the live maps.

| House | R/C lots | lot land value | lots <= 80 | their mean pollution | of them polluted >= 20 | mean distance term | distance term <= 40 | outside every Palace/Stadium reach | crime > 190 | road tiles in a 2x2 road square |
|---|---|---|---|---|---|---|---|---|---|---|
| 0 | 386 | 110 | 159 | 147 | 146 | 58 | 42 | 138 | 0 | 479 of 1,505 |
| 4 | 755 | 84 | 444 | 87 | 277 | 28 | 324 | 388 | 0 | 702 of 2,595 |
| 6 | 821 | 84 | 493 | 70 | 258 | 24 | 388 | 432 | 0 | 619 of 2,485 |

The low lots are polluted, far from their city's centre and outside every landmark's reach, all at
once; parks add about 7 to each. The polluters are Industrial zones (about 300 a house, no
factories), mixed through about 800 R/C lots. Crime plays no part. A quarter of the road tiles are a
second lane: every building paves a one-tile ring, so two lots two tiles apart leave a two-lane strip.

**Rule: Parks Count As Roads** (default on, protocol 143; docs/city-economy-balance.md, "Parks").
A Park is a road connection for the city (zone access and traffic) but gives units no road speed.

**Switches** (`QuantBotRedevelop.cpp`, `RedevelopmentPolicy.h`; play styles `road-lane-parks`,
`lot-parks`, `pollution-relocation`, `industry-separation`, `redevelop-all`). A search is due once its
period has passed (8 s for parks, 30 s for relocation) and runs on the next idle yard pass, not during an
air raid or a ground threat to an asset; border fighting does not stop it.
- `RoadLaneParks`: a Park on a road tile of a 2x2 square of our road where it adds at least 4 land
  value to our R/C blocks, if the tile's open and road side neighbours still reach one another inside
  the 9x9 window without it (`RedevelopmentPolicy::sidesStayConnected`), plus the city road and landlock
  checks.
- `LotParks`: an own R/C lot of land value <= 64 and density <= 1 whose four Parks would add at least 24
  land value to the house's other lots; the yard's redevelopment route clears it once the Park order is
  accepted, and the next Parks fill it.
- `PollutionRelocation`: choose the Industrial zone with the greatest recoverable R/C land value,
  retaining the minimum 40 raw pollution harm and at-most-half-harm replacement rule. Floor-clamped
  lots do not promise a value gain; gains stop at the ceiling, and must exceed the replacement's
  value cost. Rebuild at an Industrial site clear of homes when available; demolish the old zone
  only once the new one stands. The same-save acceptance still requires actual land-value gains.
- `IndustrySeparation`: no new Industrial zone within 5 tiles (footprint to footprint) of an own R/C lot.
  The site is checked again when the finished zone is placed. A home another yard placed after the site
  was chosen (the 6a9cb388d qualifier: one zone at distance 5) moves the zone to another clear site, and
  the zone is refunded when none remains; the residual near-home zones in the matrix runs below predate this.
  A `HomeSeparation` switch (no new R/C lot within 5 tiles of an own polluter) was tried the same day and
  removed: the probe's homes beside polluters had pollution 35 and land value 79 against the city's
  average home at 72 and 64, so refusing them lowers the average.

**Proof the switches act** (CLAUDE.md "AI behaviours: prove the switch actually does its job"). Each order
is followed (`updateRedevelopmentOrders`): placed at its chosen site, or lost after 3 minutes (cancelled,
released or re-sited), and 30 s after it stands the land value of the lots it was for is read against its
value at the order. Per house the counters, with why-counters for every gate and site rejection, are
logged as `SCENARIO_SWITCH_ACTIVITY` (houses.csv `switch_activity`); per event as `REDEVELOP:`,
`INDUSTRY_PLACED:` and `HOME_PLACED:` lines (`tests/ai/activation-events.json`). The headless probe
`skirmish_generator_probe_city-redevelop_1024x768` (`tests/skirmish/redevelop-probe.inc`) replays one
saved DuneCity start per arm.

The four-switch fixture explicitly keeps `Garrisoning and Capturing` off in every arm, as it
implicitly was before that rule became default-on. Captures and levies change the city census,
pollution and ordinary construction timing; a new High-Tech Factory can move the city centre and
mask a Park's positive terrain contribution in the 30-second reading. No activation, placement, passage,
lost-order, effect or matched ON-versus-OFF assertion is relaxed. The separate real-engine
`zone-garrison-redevelopment-probe.inc` enforces Stefan's rule, "dont let a garrisoned building
change type", on occupied lots rather than mixing that independent rule into this fixture.

| Switch | ON acted | its lots, ON vs OFF |
|---|---|---|
| RoadLaneParks | 4 orders, 3 standing at their tiles, 3 of 3 effect reads raised, every road neighbour still connected | land value 131 vs 129 |
| LotParks | 1 lot cleared and 3 fills, all standing | 82.1 vs 81.7 |
| PollutionRelocation (a polluter planted among the homes) | 5 of 5 relocations standing 6 to 8 tiles from homes, 4 of 4 raised | land value 151 vs 92, pollution 8 vs 80 |
| IndustrySeparation (only ground near homes left) | 0 of 8 sites near homes, against 8 of 8 OFF | the homes beside OFF's sites: land value 23 vs 7, pollution 155 vs 186 |

With every switch off nothing fires. What the probe found on the way, all fixed: `placeYardChoice`
dropped the chosen site of every rule outside an allowlist, so every lane, lot and relocation order was
re-sited by the ordinary search (LotParks built 5 Parks, none at a chosen site); the first passage test
looked only at the eight neighbours and refused 11 of 11 lane candidates; the fixed 2-in-120-second search
window missed the idle yard (PollutionRelocation fired once in 30 minutes); and a lot cleared at the order
was lost when the order was released. On open ground the ordinary Industrial siting already kept 40 of 40
new zones 6 to 9 tiles from the homes, ON and OFF alike.

**Screens v5** (seat-only `--seat-style`, paired by game against a control at `e940e96c5`, AWS, 276
games an arm; `~/Documents/projects/outputs/redevelop-20261127/`, `analyse_v5.py`, `screen-v5.md`). Score
is the placement difference, 95% bootstrap; land value where both seats survive.

| Arm | lobby (24) land value / population | weak seat (144) score | ladder + skirmish + CY (108) score / land value | all (276) score |
|---|---|---|---|---|
| RoadLaneParks | **+1.5 [+0.3, +2.8]** / +0.3k | +0.002 [-0.121, +0.126] | -0.056 / +0.5 | -0.021 [-0.104, +0.062] |
| LotParks | **+1.2 [+0.1, +2.7]** / -0.8k | +0.003 [-0.044, +0.048] | +0.062 [-0.019, +0.148] / +0.6 | +0.026 [-0.013, +0.067] |
| PollutionRelocation | **-2.0 [-3.1, -0.8]** / **+3.7k** | +0.010 [-0.007, +0.028] | -0.004 / +0.1 | +0.004 [-0.006, +0.013] |
| IndustrySeparation | 0 / 0 (not tested) | -0.041 [-0.089, +0.002] | **+0.039 [+0.002, +0.090]** / **+2.1 [+0.6, +3.6]** | -0.006 [-0.036, +0.024] |
| all four | -0.1 / +0.3k | -0.046 [-0.168, +0.074] | -0.019 / **+4.7 [+1.8, +7.4]** | -0.032 [-0.109, +0.047] |

Every lobby game times out with all four houses alive, so its score is 0. Fire counts in the seat's
house-games (orders / standing at their site / lost; effect reads that raised the lots' land value):

| Arm | lobby | weak seat | ladder + skirmish + CY |
|---|---|---|---|
| RoadLaneParks | 24/24 games; 828 / 578 / 231; 466 of 578 | 140/144; 2,925 / 2,906 / 10; 1,673 of 2,853 | 107/108; 2,513 / 2,473 / 14; 1,431 of 2,369 |
| LotParks | 24/24; 684 / 682 / 2; 468 of 682 | 91/144; 556 / 550 / 6; 261 of 538 | 67/108; 542 / 528 / 7; 286 of 498 |
| PollutionRelocation | 24/24; 265 / 264 / 1; 254 of 264 | **37/144, not tested**; 86 / 54 / 18 | **31/108, not tested**; 89 / 78 / 5 |
| IndustrySeparation (Industrial zones near homes) | **not tested**: the seat built no Industrial zone | 140/144; 16 of 2,973 near homes (control 909 of 3,355) | 108/108; 6 of 3,317 (control 820 of 3,613) |

PollutionRelocation searched in every one of its non-firing house-games on the weak-seat and ladder
maps; in 89 of 107 and 65 of 77 every search found no zone costing its homes 40 land value (or no money):
those cities had nothing to relocate. IndustrySeparation builds about 10% fewer Industrial zones.

**Acceptance test on Stefan's save** (`quantbot_redevelop_low_save`, nightly; CLAUDE.md "Asked-for behaviour"):
`tests/saves/data/low-dunecity.dls.gz` continued 20 minutes in five arms, one assert per line of the request,
table in HANDOVER (2026-11-27). At `0c14b4a0d` every implemented line passes:
- 182 lane Parks and 89 lot Parks standing at their chosen sites, raising their lots in 118 of 178 and 52 of 88
  reads;
- 252 of 252 Parks are road connections without unit speed;
- second-lane road tiles 1,578 against 2,357;
- 6 Industrial zones moved, each halving the harm, with the homes round them cleaner in 6 of 6 reads;
- 14 of 14 Construction Yards keep their path out;
- the searches take 0.9 s of a 210 s arm.

Fixes it forced:
- the ordinary Industrial site as relocation fallback when no clear ground is in reach;
- vacated sites kept free of Industrial zones for 10 minutes;
- a Park that became the only unit link is removed and its road restored;
- `ParkDistrictPolicy::blockGain` counts only what moves the Micropolis formula past its floor
  (`CitySimulation::getLandValueBaseMap`, before the Palace and open-sand stamps): a park by heavily
  polluted lots gains nothing even where the stamps lift their final value above 1, and the
  pollution-relocation estimate reads the same way.

Not done: moving factories (none in that save); Palaces are LowValuePalaces (`quantbot_city_lessons`, passed at `86dcb77ea`).

**Decision.** All four stay off: no arm's all-games interval is above 0. They now demonstrably act, so
these are measurements of the ideas: the park switches lift Stefan's lobby land value by about 1.5 without
changing a result; PollutionRelocation, where it has work, trades 2 land value for 3,700 residents;
IndustrySeparation is the only arm with a positive interval on a set (ladder + skirmish + CY, +0.039, land
value +2.1) and the weak seat leans the other way (-0.041), so it is the candidate for a longer screen.


### What Stefan did on Metropolis (`LowValuePalaces`, `FrontPalaces`, `CityLauncherArmy`, 2026-11-28, default off)

Stefan's save seewhatidid (Metropolis, brutal) beat its opponents with three things the AI did not do: more
Palaces for land value (19 he added by minute 72), Palaces on the enemy side behind his Rocket Turret clumps, and
an army of Launchers (83% of his combat vehicles at minute 72). Launchers return the most damage per credit of any
unit in every house of that save and in 24 AI-vs-AI Metropolis games: 2.5 credits of damage per credit, against
Siege Tank 1.5, Tank 0.8, Ornithopter 0.4. Code: `src/players/QuantBotCityLessons.cpp`,
`include/players/CityLessonsPolicy.h`; test `quantbot_city_lessons` (nightly, headless).

- **LowValuePalaces** picks the site with the most R/C lots at land value 80 or less in a Palace's reach (6 or
  more), whether or not another Palace reaches them, saves for it and clears the zones under it. One plan at a
  time; a plan that does not stand within 5 minutes expires and its site is skipped for 10 minutes. The lesson
  site search judges ground access with the cleared zones removed and keeps out of reactor blast areas (the yard
  refuses those sites; that was 143 of 207 expired plans before `e603c584f`).
- **FrontPalaces** puts one 10-31 tiles from the nearest enemy building, with 3+ own Rocket Turrets nearer the
  enemy within 10 tiles, at most every 2 minutes.
- **CityLauncherArmy** moves the Ornithopter share of the vehicle mix into Launchers and keeps them at 70% or more.

Measured at `e603c584f` (Metropolis, 120 min, 24 house-games per arm): LowValuePalaces places 18.6 Palaces a game
(17.5 by minute 72, his 19), each lifting its lots by about 60, and cuts the low-value lot share at minute 72 from
35% to 23% (his 9%); FrontPalaces places 18 by minute 72, 90% standing five minutes later; CityLauncherArmy fields
70% Launchers and loses 1,000 of them a game. Scores are level for both Palace switches and the combined arm;
CityLauncherArmy alone loses on Metropolis (-0.397 [-0.689, -0.113]). FrontPalaces is not tested on rs192: the
AI's turrets rarely stand in the band. HANDOVER 2026-11-28 has the acceptance table.


### Economy first on low / no spice maps (`EconomyFirst`, 2026-11-28, ON by default)

Stefan's last Air game (Random Skirmish 4P 192x192 1v3, no spice, 20,000 credits, a 92-zone prebuilt city): he
built, a Fighter AI fought, and the three Brutal AIs fell into a poverty trap. Each put about 18,600 of its 20,000
into units within two minutes, then sat below 1,000 credits with one Construction Yard: a city MCV is only bought
when `canFundCapacityMcv`'s opening-capital test passes, a Nuclear Plant only with its price in hand, and the one
yard spent half its orders on turrets and Police. Stefan: "the ai needs to escape the poverty trap on low / no
spice maps".

`EconomyFirst` (`CityLessonsPolicy.h`, `QuantBotCityLessons.cpp`) acts in a city game while the spice left on the
map is below 20,000 per living house (`lowSpiceMap`, read every build pass; 80,000 with four houses) and until
the house has 6,734 people (his minute-31 population):
- the city yard target follows his schedule, 4 yards, 6 from minute 15, 9 from minute 20, and the Heavy Factory
  orders the MCV itself (upgrading first if it must); the MCV deploys at home, a colony trip only when home has
  no footprint;
- unit producers keep 10,000 credits for the yards, released for the factories while an enemy unit is within 12
  tiles of a yard, factory, Starport, Nuclear Plant or Palace; the Starport buys nothing;
- an idle yard orders a zone in his R/C/I mix (134/93/101) whatever the demand valves say, while zones are under
  70% of the yard's orders.
On a spice-rich map it logs `spice_rich` once and does nothing until the spice runs below the line.

Measured (Brutal, 24 house-games per arm against the same games' control houses; `economy-first-report.py` for
his footprint, `city-lessons-report.py` for scores and the in-game assertion): his map +0.852 [+0.444, +1.222],
effect in 22/24; BigCityLife +0.492 [+0.169, +0.833], 19/24; pooled +0.672 [+0.409, +0.926]; Metropolis and rs192
level and not acted on early; Fortress and `/weak` identical. On BigCityLife it reaches his minute-31 yards,
zones and population; on his own map yards by minute 3 and 92% of his population, with tax at 48% and Palaces
at 2 of his 15. Activation test: `economy_first`. HANDOVER 2026-11-28 has the acceptance table.

## Blob waves: gather, march together, unblob on contact, reform, tactical retreat (branch `feat/ai-blob-waves`, save 9862 / protocol 76)

Stefan: "i would at least thing having a big blob that moves together towards the enemy after first
gathering up all available units in the hunt party for an offensive would be good, because otherwise
trikes run off ahead etc. it could blod up, move towards its desination and then unblob on making
contact. i think we also have a need to get it to reform. i think the retreat we do on damage should
be a tactical retreat back a bit to reform as a formation".

### Research: how RTS AIs keep an army together

- **OpenRA squad AI** ([`GroundStates.cs`](https://github.com/OpenRA/OpenRA/blob/bleed/OpenRA.Mods.Common/Traits/BotModules/Squads/States/GroundStates.cs)):
  a squad elects a *leader* - the unit nearest the squad's centre among the units with the most
  restricted locomotor, so the others can follow it. While attack-moving, if fewer than all members
  are within `units / 3` cells of the leader, the leader *stops* and the stragglers attack-move to
  the leader ("units have different movement speeds, they get separated ... let them regroup into
  tighter formation"); once together the squad attack-moves to the target and, near an enemy,
  switches to an attack state where every unit attack-moves on its own. A squad that has not moved
  for 2.5 s drops back to idle (stuck guard). Its flee state sends the squad to an own building -
  a full retreat. *For QuantBot:* the anchor (leader) choice, "wait for the rear" cohesion and the
  per-unit fight after contact are exactly Stefan's blob; the stuck guard is needed too.
- **UAlbertaBot / Steamhammer (StarCraft: Brood War)** ([`Squad.cpp`](https://github.com/davechurchill/ualbertabot/blob/master/UAlbertaBot/Source/Squad.cpp),
  [paper](https://davechurchill.ca/publications/pdf/cog19_buildorder.pdf)): every second the squad
  simulates the local fight (SparCraft) when an enemy is in range; if it predicts a loss it
  *regroups*: every unit moves to the regroup position, which is the squad unit closest to the
  order's target that is **not** near an enemy - a short tactical step back to the front edge of
  the safe part of the squad, not home. A 100-frame hysteresis stops it flipping back to attack.
  *For QuantBot:* the tactical retreat should be a short fall-back to safe ground beside the party,
  triggered by a local strength comparison, with hysteresis.
- **sharpy-sc2** ([`group_combat_manager.py`](https://github.com/DrInfy/sharpy-sc2/blob/develop/sharpy/combat/group_combat_manager.py)):
  own units are clustered (DBSCAN); a configurable share of the attackers must be together before
  attacking (`regroup_percentage`), and a *faster* group regroups to a slower one. *For QuantBot:*
  a gather quorum (not 100%: blocked units must not stall the attack) and fast units waiting.
- **Age of Empires II AI** ([strategic numbers](https://airef.github.io/strategic-numbers/sn-index.html)):
  attack groups gather before attacking (`sn-attack-group-gather-spacing`, default 4; units count as
  formed within `sn-group-form-distance`, default 20, of the group commander chosen by
  `sn-group-commander-selection-method`). *For QuantBot:* gather point plus a formed-distance test.
- **Beyond All Reason / Spring** ([Move in Formation](https://www.beyondallreason.info/commands/move-in-formation)):
  "faster units will move at the speed of the slowest units in the group". No primary source for an
  AI regroup rule was found for BAR's bots, Total War or Command & Conquer beyond OpenRA's.
- **Blob versus formation:** the earlier rounds here (below) found that rigid shapes lose to plain
  Hunt, because a formation that keeps its shape into the fight fights with its front rows only; the
  sources above all keep cohesion only *until* contact and then let every unit fight on its own.

### What QuantBot does today (1.0.842, code read)

- **Who goes:** Custom Hard/Brutal `launchGroundHunt()` is a whole-army dispatch: every available
  ground fighter (not on a repair run, a live defence job, an escort or already hunting) once the
  available value reaches the readiness threshold and a viable main wave (6 units, 3,000 credits).
  They are tracked in `customWave`. Units already hunting join the tracked army unchanged.
- **Why trikes run ahead:** each unit simply gets engine Hunt (`doSetAttackMode(HUNT)`): each one
  walks at its own speed to its own nearest target (quad 1.28, tank 0.80, siege tank 0.64, trooper
  0.48, soldier 0.24 px/cycle), so the fast ones arrive first and alone. Nothing waits.
- **The retreat on damage today:** (1) per unit - a vehicle below 60% health with a repair yard is
  sent to the repair yard (`onDamage` → `doRepair`), alone, wherever it is; (2) the squad - when
  the enemy around the tracked army's centroid is 1.3x ours for 9 s (`localSquadWithdraw`) or 2x
  (severe: a house emergency), or on sustained attrition / a core attack, `applyArmyPosture()`
  recalls every tracked member to the protected shelter inside the base (forced moves, Area Guard);
  the house then waits in Withdrawing/Recovering until it is ready to attack again.

### Design as built

`WaveFormation = Blob` (QuantBot Config.ini, optional key, code default unchanged: None) makes a
Custom Hard/Brutal ground wave a **hunt party** (`QuantBot::BlobParty`, `src/players/QuantBotBlob.cpp`,
pure rules in `include/players/BlobWavePolicy.h`). Who goes and when is unchanged; Easy/Medium,
campaign waves and every other AI group move as None with Blob (`QuantBotConfig::formationShapeOf`).

- **Gather:** the anchor is OpenRA's leader (the member nearest the members' centre, vehicles
  first). The rally point is up to 6 tiles (a third of the way at most) from it towards the
  objective, on standable ground in the anchor's vehicle terrain region
  (`Map::vehicleTerrainRegion`) outside observed enemy weapon reach. Every member walks to its own
  hashed tile around it in Area Guard. The party marches when 90% stand there; or when the rest
  have all stopped (blocked), nobody arrived for 8 s and 60% are there; or at the latest after the
  slowest member's straight-line travel time x1.5 + 4 s (8-60 s).
- **Blob march (leg by leg):** each leg ends one leg (`max(8, 2 x blob radius)` tiles) from the
  anchor towards the objective; every member walks to its own tile there in Area Guard; the fast ones
  arrive first and **wait**; the next leg starts when 90% of the members that are not stragglers
  (more than two legs plus the radius away) are there, or after the slowest member's travel time
  (x1.5 + 4 s, at most 90 s). So the blob moves at its slowest member's pace and a fast member is at
  most about two legs plus two radii from the slow ones. A blob that gets no closer for 60 s, or
  comes within half a leg of the objective, is released.
- **Release on contact (unblob):** a visible enemy fighter or building within any member's
  `huntTowardRange()` (weapon or view range, the distance at which engine Hunt itself stops), or a
  hit on any member, releases the party: members already in contact keep their target in Hunt, the
  others hunt their way to the contact (`doHuntToward`), so every member fights as engine Hunt -
  exactly None's fight, all members engaged.
- **Reform:** when no enemy has been within reach of any member and nobody was hit for 6 s, the party
  reforms around the anchor (a gather with a 30 s cap) and marches on to the next objective (the old
  one if it still stands, else the wave's objective choice again).
- **Tactical retreat:** during a fight, our ground fighters against the visible enemy fighters within
  10 tiles of the anchor (the posture policy's 1.3x for 4 s, or 2x at once): the party falls back
  8 tiles away from the threat, bent towards home (away from the threat counts twice), on a forced
  move, then reforms there and marches again - at most 3 times per party. With the tactical retreat
  on, the squad-level recall home (`localSquadWithdraw`) and the severe-local-defeat house emergency
  are replaced by it; strategic attrition and core attacks still recall the whole army home, and
  then the parties dissolve. Per-unit repair runs below 60% health are unchanged (see the results).
- **Determinism:** parties are a vector in launch order, members ordered sets, every scan in a fixed
  list/tile order with id tie-breaks, integer arithmetic only. Party state is saved
  (SAVEGAMEVERSION 9862: phase, clocks, points, objective, fall-back count, members); a 9861 save
  loads with no party. Protocol 76 (AI orders differ from a 75 peer).
- **Ablation switches (test-only, not saved, not hashed):** `QuantBot::waveFormationOverride`
  (Blob/None) and `QuantBot::tacticalRetreatOverride` (-1 with Blob only, 0 off, 1 also for plain
  Hunt waves, which then track a party that only falls back and reforms). Duel labels: `blob`,
  `blob/noretreat`, `none/retreat`.
- **Tests:** `BlobWavePolicyTestCase.cpp` (dunelegacy_tests: radius/leg, gather quorum/stall/
  timeout, leg quorum, straggler and travel limits, fast-lead bound, rally and fall-back geometry,
  outmatch ratios, integer symmetry, Blob config/hash) and the real-engine probe
  `quantbot_blob_waves` (`tests/ai/blob-wave-probe.inc`: gather of every available fighter, gather
  timeout keeping stragglers, march with the fast-member lead within bound and below plain Hunt's,
  release into Hunt on contact, reform after 6 s quiet, fall-back ~8 tiles away from the threat and
  return to the march, order independence of party/orders/contact, save/load mid-gather, mid-march
  and mid-reform with identical re-saved bytes, None unchanged).

### Results (duel harness, None as control)

`tests/ai/formation-duel.py` (Random Skirmish 1v1, mirrored, Fortress + 20,000-credit armies, 40 game
minutes, time-outs adjudicated on a 1,000-credit unit trade), sizes 128/160/192, seeds 7101-7606,
`--all-houses` (all three house pairs per seed) and both side assignments: **108 games per pairing**.
Code: commit `0aba7ea8` (this branch). Raw data: `docs/formation-results/blob/games.csv`,
`waves-by-shape.csv` (tags `hard1`, `brutal1`) and the printed reports `report-hard1.md`,
`report-brutal1.md`; reproduce with `formation-duel.py --results <dir> --tag hard1 --pairs
"blob:none,blob/noretreat:none,none/retreat:none" --sizes 128 160 192 --seeds 7101 7202 7303 7404 7505 7606 --report`.

| Pairing (first side's score), Hard | Games | Score | 95% CI | Eliminations W-L / time-outs | Strict score | Value margin / game | Verdict |
|---|---|---|---|---|---|---|---|
| blob v none | 108 | 0.306 | 0.22-0.39 | 18-33 / 57 | 0.431 | -20,407 | loses to None |
| blob/noretreat v none (blob without the tactical retreat) | 108 | 0.343 | 0.26-0.44 | 23-31 / 54 | 0.463 | -16,384 | loses to None |
| none/retreat v none (tactical retreat without the blob) | 108 | 0.486 | 0.39-0.58 | 30-30 / 48 | 0.500 | -865 | not distinguishable |
| blob v none, **Brutal** (one house pair per seed) | 36 | 0.444 | 0.28-0.61 | 8-11 / 17 | 0.458 | -3,688 | not distinguishable |

Waves (every wave of the first side in those games; contact = first member engaging; together = living
members within 8 tiles of the member nearest their centre at contact; engaged within 10 s of contact;
first-minute value from contact; survival 5 min after launch), with None's waves in the same games:

| Side (Hard) | Waves | Contact s (median) | Arrival spread s | Together at contact | Engaged ≤10 s | Killed / lost 60 s | Killed / lost | Survival | None in those games: together, K/L, survival |
|---|---|---|---|---|---|---|---|---|---|
| blob | 621 | 54 | 71 | 50% | 11% | 2,675 / 925 | 2.89 | 71% | 22%, 3.67, 65% |
| blob/noretreat | 633 | 60 | 74 | 50% | 11% | 2,598 / 785 | 3.31 | 73% | 23%, 3.78, 64% |
| none/retreat | 658 | 33 | 86 | 24% | 8% | 3,523 / 966 | 3.65 | 59% | 23%, 3.63, 59% |
| blob (Brutal) | 196 | 58 | 75 | 49% | 10% | 2,819 / 855 | 3.30 | 75% | 20%, 3.40, 68% |

How often the party steps fired, per game (Hard, Blob with retreat): 5.8 parties, 2.8 gathers that
reached their quorum and 5.3 gathers/reforms that ended on their time limit, 26 legs, 17.8 releases,
7.4 reforms, 0.9 tactical fall-backs (0.3 completed back into a reform before the house posture or a
new fight took over), 0.7 stalled marches, 4.8 parties dissolved (too few members, no objective, or a
house recall). The retreat-only ablation fell back 1.1 times per game. Per-unit repair orders for party
members (onDamage calls, not distinct units): about 200 per game in every Blob variant.

An earlier pilot of the first build (leaders waiting for the rear on a leash instead of legs; 36 games,
one house pair per seed) scored 0.389 (0.22-0.56): the waiting leaders blocked the units behind them
(6 stalled marches in one instrumented game), which is why the march became leg by leg.

**What the games show.** The blob does what was asked of it - twice as many members are with the main
body at first contact (50% against 22%), the arrival spread drops from 100 to 71 s, the fast units stay
with the slow ones (probe: the largest fast-member lead on the march 4 tiles against 8 for plain Hunt)
and more of the wave lives (71% against 65% after 5 minutes) - but it does not win fights. Contact comes
21 s later (the gather and the slowest member's pace), and the first-minute trade is worse (2.89 against
3.67 killed per lost): marching together does not make the members engage together (11% engage within
10 s of contact, None 8%), because after the release every member is an engine hunter again and walks
in at its own speed, while None's waves have been fighting (and killing harvesters and outposts) for
longer. Removing the tactical retreat does not rescue the blob (0.343, the intervals overlap), and the
tactical retreat on its own is neutral (0.486): it fires about once a game and replaces a recall that
was also rare. On Brutal the blob is not separable from None in 36 games (0.444, 0.28-0.61).

**Decision: QuantBot `WaveFormation` stays None.** Blob's interval is below 0.5 on Hard (0.22-0.39), so
the condition for making it the default (Hard interval above 0.5 and not worse on Brutal) is not met.
Blob stays available as a config value (`WaveFormation = Blob`) with its ablation switches for further
work; nothing else in the game changes with None. Per-unit repair runs stay as they are: the data give
no reason to replace them (the retreat-only variant, which keeps them, is level with None, and the
repair counter could not be tied to wins or losses in this round).

### Second round: Blob variants (36-game screen, tag `pilot2`, commit `57d2b973`)

Test-only bits `QuantBot::blobVariantOverride`, duel label flags after `+`: **v** = vehicle pace (foot
infantry neither sets the pace nor holds a gather or leg; 75% quorum instead of 90%), **r** = release
only on a real fight (a building, or visible enemy fighters within 10 tiles of the contact worth at
least a quarter of the party; a lone scout or a single hit is shot by the three nearest members while
the blob marches on), **k** = a member below 60% health stays with a party that has not met a fight yet
instead of driving to the repair yard. Also fixed for every Blob variant: a damaged party member is no
longer pulled back to the squad rally by the old "rotate damaged units" rule. Hard, sizes 128/160/192,
seeds 7101-7606, one house pair per seed, both sides (36 games; 15 games of the last two pairings
failed on the 1,800 s wall limit with 7 parallel jobs and are left out, so `blob+vrk/noretreat` has 21).
Report: `docs/formation-results/blob/report-pilot2.md`.

| Candidate v None (Hard) | Games | Score | 95% CI | Contact s | Engaged ≤10 s | Killed / lost 60 s | Releases / game |
|---|---|---|---|---|---|---|---|
| blob (round 1, 108 games) | 108 | 0.306 | 0.22-0.39 | 54 | 11% | 2.89 | 17.8 |
| blob+v | 36 | 0.417 | 0.25-0.58 | 71 | 11% | 3.50 | 19.4 |
| blob+r | 36 | 0.361 | 0.22-0.53 | 54 | 9% | 2.94 | 8.6 |
| blob+vr | 36 | 0.361 | 0.22-0.53 | 71 | 11% | 2.75 | 8.4 |
| blob+vrk | 36 | 0.347 | 0.21-0.50 | 67 | 11% | 2.32 | 9.4 |
| blob+vrk/noretreat | 21 | 0.333 | 0.14-0.52 | 58 | 10% | 2.64 | 8.8 |

None of the variants beats None; none is separable from the first Blob either. Vehicle pace brings the
first-minute trade level with None (3.50 against 3.51) but still reaches contact later. Releasing only on
a real fight halves the release/reform churn (19 to 9 per game) but trades worse: the scouts it ignores
are what None's waves kill early. Keeping damaged members makes the trade worse still. The members still
engage piecemeal after the release (9-11% within 10 s, None 8%). **Decision unchanged: `WaveFormation`
stays None**; Blob and the variant switches stay opt-in/test-only.

**Open (handed on):** a coordinated engage after the release (all members converge on the threat centroid
at the blob's pace before free combat), a concave on the last leg, consolidating near the enemy then
attacking all at once, planner shapes for the approach only, attack-then-reorganise, an engage decision by
local strength, and focus fire. A new variant is one bit in `QuantBot::blobVariantOverride`
(`include/players/QuantBot.h`), its rule in `src/players/QuantBotBlob.cpp`, and a flag letter in
`tests/ai/formation-duel.inc` (`sidesFromEnv`); labels then run as `--pairs "blob+<flags>:none"`.

## Form up where they stand, save 9861 / protocol 75

Stefan: "when selecting men and then setting a formation, the troops should move into that
formation".

- **What triggers it:** with 2+ of the local house's ground units selected, a shape button of
  the unit panel (Box, Combined arms, Line, Column), `Ctrl+Shift+F`, or `Ctrl+F` switching
  formations on (`Game::chooseFormation`, on). **Off moves nobody and sends nothing.** The
  shape is remembered for later move, attack-move and patrol orders as before.
- **Who:** the selected, respondable, eligible units (`Game::issueSelectedFormUp`); harvesters
  never (they keep their order), aircraft never. Units in a fight re-form too: the order is forced.
- **Where:** `FormationPlanner::planInPlace` lays the shape out around the members' integer
  centroid (`centroidOf`), or the nearest tile there that the anchor member can stand on (the
  MCV, else the first vehicle, else the first member, by object id). The MCV takes the anchor.
  It is always the shape itself: a tight group does not keep its own shape in the Box, as it does
  on a move. Every other rule is `plan()`'s, and the slots are the same as a move's in that
  direction, translated onto the group (`formation_planner_tests`, `[inplace]`): sonic units in
  front with nothing in their lanes, siege tanks with the front armour, harvesters left out,
  slots resolved by the same ring search.
- **Facing** (`Game::formUpFacing`), the first that applies:
  1. the way the members were last sent: each member's formation facing while it marches in
     one, else the heading of this player's latest replacing move, attack-move, patrol, attack
     or formation order for it (`Game::orderedHeadings`, written by `rememberOrderHeading` from
     `CommandManager::addCommand`; client-side UI memory, never saved or sent, so it is empty
     after a load). The 8-way direction of the sum of those unit steps; a form-up records its
     own facing, so pressing another shape keeps it;
  2. towards the nearest enemy ground unit (not a sandworm) or structure the local team can see,
     from the centroid (squared distance, ties to the lower object id);
  3. the members' average body heading (sum of their drawn-angle steps);
  4. north.
- **How they move:** one `CMD_UNIT_FORMATION_MOVE` per member with the shared group token, the
  facing, and the new order kind **FormUp** (3). The executor joins the formation as for a move
  (forced, `Resume::ForcedMove`, the group's pace cap) and makes the slot the member's form-up
  tile (`UnitBase::startFormUp`), so the group is in its form-up phase from the start: members
  walk straight to their slots at their own speed and route round each other, the march begins
  once all stand on them (or cannot get closer) and ends at once. Why not the plain formation
  move: with the march rules, the probe's group re-arranging itself on the spot gridlocked -
  members waited for each other's sonic lanes (`stepEntersSonicLane`), and without a facing
  they waited behind marching members that themselves stood waiting (`marchesWith`), in a ring.
- **Stepping aside** (`FormationOrders::update`, `stepAsideForFormUp`, any form-up): units cannot
  swap tiles, so in the form-up phase the probe's Box still left a launcher and a quad on each
  other's tiles for good. Now a forming member standing still off its tile, whose tile holds a
  member of its group that stands still and is not in place either, has that member step aside
  when it has given its own walk up or when the two are in a ring of members on each other's
  tiles (followed up to 16 members): it moves to the nearest free tile within 3
  (`kStepAsideTiles`) that is no member's form-up tile, the other walks on, and the one that
  stepped aside walks back to its slot when the group marches. A member walking aside is not
  held (`March::Recover`). Only walking members (`Resume::Move`, `ForcedMove`) step aside; AI
  hunters and attack-move walks keep their orders. Derived from live state each cycle, in
  unit-list order: deterministic, nothing saved. The other probe steps (march, save, combined
  arms, hunt, block march) measure identically with and without it.
- **Protocol 75 / save 9861:** a 74 peer refuses kind FormUp and does not step aside; a 9860 build
  must not load a save or replay that may hold such commands. The save layout is unchanged.
- **Tooltips** of the shape buttons say "forms the selection up where it stands".
- **Verified** by `formation_movement_probe` step 9 (log line `FORMATION_PROBE_FORMUP`): a
  scattered group of 2 sonic tanks, 3 tanks, a siege tank, 2 launchers, a quad, a trike, a
  trooper, an MCV and a harvester. The facing rules on real units (bodies east → east; half
  west, half east → north; an enemy tank in sight to the south → south; a right-click east →
  east). Off issues nothing. The four buttons through `FormationBar`'s real click handler and
  `Ctrl+Shift+F` through `Game::handleKeyInput`: one FormUp command per member to its planned
  slot facing east with one token, none for the harvester, the MCV on the centroid, every member
  on its slot (Box 29.8 s from the scattered start, Combined arms 19.4 s, Line 12.1 s, Column
  11.4 s, Box again by hotkey 30.5 s), no member in a sonic lane in any formed shape, the line one
  rank deep, the column narrow and deep, two scouts ahead in Combined arms, the harvester never
  in a formation and gone on its own order. Screenshots `formup-before.png`, `formup-box.png`,
  `formup-combined.png`, `formup-line.png`, `formup-column.png`, `formup-hotkey-box.png` in the
  probe's output directory. `game_command_regressions` checks the FormUp kind on real units
  and refuses unknown kinds; `formation_planner_tests` `[inplace]` checks `planInPlace`.

## Formation research (branch `feat/formation-research`)

Stefan: "you don't need to keep mine default ... test different styles of formations, maybe do
some online research. come up with different formations, keep the best 5. do extensive play
testing on different sized maps." This section is the research, the candidates, the round-robin
and the choice; it supersedes the older sections below where they disagree.

### Sources and ideas

- **Age of Empires II / IV** ([AoE wiki, Unit formation](https://ageofempires.fandom.com/wiki/Unit_formation)).
  AoE II: *Line* (melee in front, ranged behind; the default), *Box* (weak units in the centre,
  protected from every side), *Staggered* (units farther apart against siege splash) and
  *Flank* (two subgroups that try to surround the enemy). AoE IV: default rectangle about twice
  as wide as deep, *Line* one or two deep (spreads ranged fire, limits pass-through hits),
  *Wedge* (one unit at the head, each row two more), *Staggered* (spacing and offset rows
  against area damage), *Column* (ships). All members move at the slowest unit's speed and
  only keep formation within a few tiles of each other - the same rules this planner uses.
- **US Army FM 3-21.71, ch. 3, mounted formations** ([GlobalSecurity](https://www.globalsecurity.org/military/library/policy/army/fm/3-21-71/ch3.htm)).
  *Column / staggered column*: fast and easy to control, flank fire excellent, front fire
  limited. *Wedge*: for unclear situations and likely contact - front fire excellent, flanks
  good. *Line*: the assault - maximum fire to the front, little depth, poor flanks. *Echelon*:
  covers one flank of a larger force. *Coil / herringbone*: stationary all-round security.
  Platoons are combined inside larger shapes ("wedges within a company vee").
- **Total War** ([Rome II Encyclopedia, formations](https://r2encv2.totalwar.com/en/manual/single-player/0081_enc_page_battle_play_phase_conflict_army_formations/index.html)).
  Sorted lines by unit type, *Crescent* (the line bows inward to draw the enemy into the centre
  and encircle it), *Spear point* (heavy in front, light on the flanks), *Wedge* (stab through
  a line), *Skirmish* (a missile screen in front), cavalry on the flanks; units keep their
  shape and spacing while carrying out orders.
- **StarCraft II, the concave** ([Game Design Scrapbook, "Micro for Noobs: The Concave"](http://gamedesignreviews.com/scrapbook/micro-for-noobs-the-concave/)).
  Ranged units fight best in an arc at weapon range around the enemy, all of them firing; a
  "pile-up" lets only the front few fire. Our Vee is the concave for a marching group.
- **Company of Heroes 2** ([manual](https://www.feralinteractive.com/en/manual/companyofheroes2/latest/steam)):
  vehicle armour is weaker at the sides and the rear - lead with the armour, keep the flanks
  covered. (Dune Legacy has no facing armour; the lesson that remains is armour in front.)
- **Beyond All Reason** (the Total Annihilation / Supreme Commander lineage,
  [Move in Formation](https://www.beyondallreason.info/commands/move-in-formation)): keep the
  formation and move at the slowest unit's speed. No primary source for Supreme Commander's own
  formation templates or for a Command & Conquer formation move was found in this round.
- **Dune II / Dune 2000 / Emperor** ([Dune RTS Wiki, Sonic Tank (Dune II)](https://dunerts.wiki.gg/wiki/Sonic_Tank_(Dune_II))):
  the sonic blast damages every friendly and enemy unit it touches and passes through objects,
  so nothing of ours may stand ahead of a sonic tank - the sonic-lane rule every candidate keeps.
  No formation templates of their own were found for these three games in this round.

### Candidates (ten, all in `FormationPlanner` during the research)

Every candidate keeps every rule of the planner: a pure, deterministic, integer function of
the members (any order), sonic units only where nothing but a sonic unit of their own type
stands in their lane, siege tanks with the front-line armour, harvesters left out, MCVs on the
target in the middle of the middle row, and every slot resolved to a usable, unique tile by the
ring search. Diagrams: 16 units (2 sonic tanks `S`, 3 tanks and a devastator `H`, 2 siege
tanks `G`, 3 quads/trikes `l`, 4 launchers `r`, a trooper squad `i`), marching up the page.

- **Box** (doctrine: box / coil): rows by role, armour, ranged, infantry; a tight group keeps
  its own shape.
- **Combined arms** (spear point; traveling overwatch): armour front row, ranged behind, light
  vehicles on the flanks, the fastest 1-3 as scouts 4-6 tiles ahead.
- **Line** (line abreast; AoE/Total War line): up to 16 abreast, one or two ranks.
- **Column** (column / staggered column): 1-3 abreast, deep.
- **Wedge** (wedge; AoE IV wedge): an arrowhead, one rank further back per column out; the
  front spots go to armour (siege tanks first), the inner back to ranged units.
- **Vee** (vee; Total War crescent; StarCraft concave): the flanks lead by one rank every two
  columns from the second column out, the centre (with the sonic units) hangs back.
- **Echelon** (echelon right; refused right flank): the left flank leads, one rank every two
  columns, up to 12 abreast.
- **Staggered** (AoE staggered; dispersion against splash): the box's rows two tiles apart,
  units two columns apart, alternate rows offset by one column - no two units adjacent.
- **Diamond** (diamond; all-round security): rows growing by two from a point to a waist and
  back; armour round the outside front first, light vehicles on the widest flanks, ranged units
  and infantry inside.
- **Pincer** (AoE II flank; double envelopment): the row layout split into two wings with a
  gap of about half a wing's width between them; MCVs stand in the gap.

```
Box          Combined     Line              Column  Wedge     Vee       Echelon       Staggered    Diamond  Pincer
H.r.G.l.H.S  ll...l       HiHrrrGSlGlHlHHr  SG      ...S...   G.....G   GG..........  .H.H.S.G.G   ..S..    HHGS...+...GHHH
....+......  ......                         HG      ..GGH..   HHHSHHl   ..HH........  ..........   .GlG.    irrr.......lllr
i.r.l.H.H.r  .HHSGG                         HH      .HHHHl.   .rllrr.   ....HS......  l.l.H.H.H.   HrlrH
...........  ..HHH.                         HH      rl..lrr   ...ri..   ....HHll....  ..........   HrriH
H.r.G.l....  ..rrrr                         ll      r.....i             ......lrrr..  .r.r.r.l.r   .lH..
             ...i..                         rl                          ..........ri  ..........
                                            rr                                        ....i.....
                                            ir
```

(Combined arms: 4 empty rows between the scouts and the front are left out. Box: a tight
group keeps its own spacing; `+` is the target where no unit stands on it.)

### The round-robin (`tests/ai/formation-duel.py`)

- **Game:** a Random Skirmish map from the real `SkirmishGenerator` (multiplayer 2 starts,
  *Mirrored starts* = point-symmetric terrain, vanilla, tech 9, Medium rock and spice), both
  starts with a **Fortress** base and a **20,000-credit** army, two QuantBots of one difficulty
  (`formation-duel.inc`, through `run-campaign-balance.py --duel-map-size --duel-map-seed
  --duel-sides --local-spectator`). Each side's attack waves march in its own shape: the
  test-only `QuantBot::waveFormationOverride` (not saved, not hashed, never set by the game);
  production keeps one `WaveFormation` config value. Everything else is the real game.
- **End:** one house eliminated (`House::isAlive`), or the time limit (40 game minutes).
- **Pairing:** every pair of shapes on every map size and seed, twice: the two shapes swap
  houses, the match seed, map and start assignment stay the same, so house and start
  differences cancel within the pair. Houses per seed: Atreides-Harkonnen, Ordos-Atreides,
  Harkonnen-Ordos (sonic tanks, devastators and deviators all appear).
- **Score (when this research ran):** 1 for a win, 0 for a loss; a time-out is adjudicated on the unit trade (the side
  whose killed unit value is ahead by 1,000 credits or more wins it, else 0.5). The strict
  score (eliminations only) is reported too. 95% intervals are bootstrap intervals over a
  shape's games (2,000 resamples, fixed seed); "by seed" is the range of the per-seed scores.
  Today `--report` uses the placement score and the paired-difference rule (`docs/ai-play-styles.md`
  section 7); `--scoring legacy` gives this rule.
- **Metrics per game** (`games.csv`): winner, game time, each side's killed and lost unit
  value, enemy structures destroyed, structures and army left. **Per wave** (the existing
  `formation-wave-measure.inc`): value killed and lost in the first 60 s after contact,
  survival after 5 minutes, base-arrival spread, time to contact, members in formation at
  contact.
- **Runs:** one probe binary (`--prebuilt-probe`), 6 games in parallel on the 10-core Mac mini;
  each run directory is deleted when its rows are written. `--report` prints the tables below.

### Results (Hard vs Hard)

Raw data: `docs/formation-results/games.csv` (every game) and `waves-by-shape.csv` (waves summed
per round, size, seed and shape); reproduce with
`tests/ai/formation-duel.py --results <dir> --tag round1,round2 --sizes 64 128 160 192 --seeds 7101 7202 7303 7404 7505 7606 --report`.

- **Round 1** (sizes 64/128/192, seeds 7101/7202/7303) and **round 2** (128/160/192, seeds
  7404/7505/7606): the ten shapes, all 45 pairs, both house assignments, 1,620 games, 59%
  decided by elimination (median 29.8 min); most 192 games reach the 40-minute limit.
- Ten-shape ranking (adjudicated score, 95% CI, ~324 games each): Pincer 0.56 (0.51-0.61),
  Column 0.54 (0.48-0.59), Staggered 0.53 (0.48-0.59), Echelon 0.52, Box 0.51, Wedge 0.49,
  Vee 0.48, Diamond 0.47, Line 0.46 (0.41-0.51), Combined arms 0.44 (0.39-0.49). Only Pincer is
  clearly above the field and only Combined arms clearly below; places 2-8 are within noise.
- **64x64 tells nothing about shapes:** waves are in contact the moment they launch (median
  contact 0 s); in rounds 1-2 the same house won both assignments of almost every 64 pair.
- **Why shapes matter little:** a hunting formation breaks for every member at the first
  contact or the first hit (`FormationOrders::breakHunt`; in one instrumented 128 game 401 of
  458 membership ends were breakHunt, the rest QuantBot defence/re-position orders), so half
  the waves have no member left in formation when the measured contact comes; the median
  formation lifetime is 0-6 s after the 15 s form-up deadline.
- **Control (None, plain engine-Hunt waves), complete:** 360 games, 36 against each shape on the
  same maps, seeds and houses, both assignments. With None in the round-robin (1,980 games):
  **None 0.562 (0.51-0.61)**, Pincer 0.554, Column 0.543, Staggered 0.517, Echelon 0.510, Box
  0.506, Vee 0.486, Wedge 0.485, Line 0.454, Diamond 0.453, Combined arms 0.431. Against None
  directly the shapes together score **0.438 (0.39-0.49)**: formation waves lose to plain Hunt
  waves overall. Per shape (36 games each, none separable from None on its own): Column 0.61
  (0.44-0.75), Vee 0.50, Pincer 0.47, Box 0.47, Wedge 0.46, Staggered 0.39, Line 0.39, Echelon
  0.38, Combined arms 0.36 (0.19-0.50), Diamond 0.35 (0.19-0.50). No shape beats None.

### The choice (applied)

- **QuantBot default `WaveFormation = None`** (`QuantBotConfig`): plain engine-Hunt waves, as
  Stefan asked when None beats the shapes. A shape can still be set in `QuantBot Config.ini`.
- **The other AI formation moves follow the same setting** (no separate hard-coded shape any
  more; `FormationOrders::kAIShape` is gone, `Player::aiFormationShape()` reads `WaveFormation`):
  `Player::doFormationMove` / `doFormationHuntToward` default to it and give plain per-unit
  orders for None; `AIPlayer::attack` (formation move to the wave destination, then `doFormUp`),
  `CampaignAIPlayer` attack teams (formation hunt, else HUNT + forced attack as before formations)
  and QuantBot's army recall (`applyArmyPosture`: rally slots and `doFormUp`) all use it, and all
  three give the pre-formation orders with None. QuantBot's own waves use the per-player
  `waveFormationShape()` (the test-only override, else the config value). Defence scrambles are
  unchanged.
- **Kept five player shapes:** Box, Pincer, Column, Staggered, Echelon (panel and Ctrl+Shift+F
  order), plus Off. Removed: Combined arms (and all its scout code), Line, Wedge, Vee, Diamond.
  The removed shapes' names are unknown `WaveFormation` values (logged, the default is kept).
- **Stable shape ids** (`FormationPlanner::Shape`): Box 0, Column 3, Echelon 6, Staggered 7,
  Pincer 9 - Box and Column keep their released ids. Shape ids live only in the settings
  (`General/Formation Shape`) and the QuantBot config; formation commands and saved units carry
  slots and facings, never a shape, so saves and replays are unaffected. A removed or unknown id
  (1 Combined arms, 2 Line, 4, 5, 8, anything else) loads as the **Box** (`shapeFromId`, pinned in
  `formation_planner_tests`). No save or protocol change beyond the merged form-up branch
  (save 9861, protocol 75).

### Fighting in formation through first contact (measured, not kept)

Stefan approved making formations fight in formation through first contact so they could beat
None. Five engagement modes were built and measured against None and against today's scatter
(the first contact or hit breaks the whole group into engine Hunt, `FormationOrders::breakHunt`).
**None of them beats None or scatter; scatter stays and the modes were removed** (no save or
protocol change remains: save 9861, protocol 75).

- **Common rules of every mode:** members of a hunting formation target like HOLD (only what
  the weapon reaches, never chase) on the march and in the fight, keep Hunt and their membership;
  the group engages when a member has an enemy in weapon range or is hit, re-marches to its
  slots after 3 s with nothing in reach and no hit, and breaks into free Hunt when an enemy unit
  is within 2 tiles, a third of its members is lost, it is hit from beyond every member's reach
  (at once), after 8 s of hits with nothing in reach, or after 30 s. The facing turns towards the
  threat centroid for the sonic lanes; a sonic member does not fire through its own members;
  QuantBot launchers in such a formation do not kite.
- **Hold:** the group halts on contact and fires from its places (leash 0; `hold2` a 2-tile
  leash, walking back afterwards). **Advance:** the group marches on at its pace, a member with a
  target in weapon range stops to fire. **Deploy:** halt; a member with nothing in weapon range
  closes up to 6 tiles beyond it and fires from there. **Arc:** on contact the group spreads into
  one battle line across the threat through its member nearest to it (one tile per member, left
  to right as they stood, so every member has a free line of fire and no sonic lane is blocked),
  then fights like Deploy. Hold, Advance and Deploy are in commit `d09813f1`; Arc was measured from
  an uncommitted build on top of it.
- **Design:** the pilot of the full plan - Hard, the Random Skirmish duel (`formation-duel.py
  --pairs`), sizes 128/160/192, seeds 7101-7606, one house pair per seed, both side
  assignments, 36 games per pairing, Column and Box (the best and a middle shape of the round-robin).
  The full 108-game-per-pairing run (all five shapes, `--all-houses`) and the Brutal sample were
  to follow only for a mode whose 95% interval cleared 0.5 against None or scatter; none did.

| Pairing (first side's score) | Games | Score | 95% CI | Eliminations W-L / time-outs | Value margin / game |
|---|---|---|---|---|---|
| column/hold v none | 36 | 0.361 | 0.22-0.53 | 7-14 / 15 | -24,568 |
| column/hold2 v none | 36 | 0.278 | 0.14-0.42 | 6-15 / 15 | -20,469 |
| column/advance v none | 36 | 0.278 | 0.14-0.44 | 4-17 / 15 | -29,097 |
| column/deploy v none | 36 | 0.333 | 0.19-0.50 | 6-16 / 14 | -14,720 |
| column/arc v none | 36 | 0.361 | 0.19-0.53 | 5-11 / 20 | -13,662 |
| column/scatter v none | 36 | 0.444 | 0.31-0.61 | 7-13 / 16 | -2,518 |
| box/hold v none | 36 | 0.292 | 0.14-0.44 | 5-12 / 19 | -16,157 |
| box/hold2 v none | 36 | 0.389 | 0.22-0.56 | 5-14 / 17 | -2,313 |
| box/advance v none | 36 | 0.278 | 0.14-0.42 | 3-18 / 15 | -17,584 |
| box/deploy v none | 36 | 0.222 | 0.11-0.39 | 4-16 / 16 | -21,392 |
| box/arc v none | 36 | 0.417 | 0.25-0.58 | 5-14 / 17 | -7,563 |
| box/scatter v none | 36 | 0.444 | 0.28-0.61 | 6-15 / 15 | -8,219 |
| column/deploy v column/scatter | 36 | 0.486 | 0.33-0.65 | 9-9 / 18 | -1,324 |
| column/arc v column/scatter | 36 | 0.514 | 0.35-0.67 | 8-10 / 18 | -2,061 |
| box/deploy v box/scatter | 36 | 0.375 | 0.22-0.53 | 8-12 / 16 | -7,835 |
| box/arc v box/scatter | 36 | 0.500 | 0.33-0.67 | 9-9 / 18 | -1,449 |

Median game length 37-40 minutes in every pairing (most 192 games reach the 40-minute limit).
Waves of the first side (every wave of the 36 games; first-minute value from contact; survival
5 minutes after launch), with None's waves in the same games for comparison:

| Mode (Column / Box) | In formation at contact | In formation +10 s | Killed / lost, first minute | Survival | None's waves: killed / lost, survival |
|---|---|---|---|---|---|
| hold | 55% / 60% | 50% / 54% | 3.06 / 2.53 | 63% / 63% | 5.71, 68% / 6.04, 70% |
| hold2 | 56% / 54% | 52% / 48% | 2.95 / 3.04 | 64% / 63% | 5.65, 68% / 6.11, 65% |
| advance | 58% / 64% | 51% / 59% | 2.21 / 1.97 | 59% / 61% | 5.87, 68% / 5.65, 70% |
| deploy | 58% / 65% | 52% / 57% | 3.07 / 2.59 | 66% / 62% | 5.03, 66% / 6.56, 71% |
| arc | 51% / 64% | 45% / 55% | 3.18 / 3.05 | 62% / 65% | 5.62, 65% / 4.99, 67% |
| scatter | 45% / 54% | 20% / 26% | 3.56 / 3.03 | 63% / 62% | 4.57, 63% / 5.11, 65% |

- **What it shows:** the modes keep the formation through the fight (about half the members still
  in it 10 s after contact against 20-26% with scatter), but that does not win fights: the
  first-minute trade is no better than scatter's and well below None's. A halted deep group fights
  with its front rows only, and its short-range armour stands under longer-range fire; closing in
  (Deploy) or spreading into a line (Arc) recovers scatter's level, not more. Engagements ended
  53-73% by the re-march and 19-36% by an enemy within 2 tiles; the other break rules fired in
  1-6% each.
- **Decision:** QuantBot `WaveFormation` stays **None**; player hunting formations (attack-move,
  patrol) keep the scatter; the engagement code, its saved state and its test-only switch are gone.
  Kept from this work: the duel harness options `--pairs` (exact shape pairs and a per-pairing
  report) and `--all-houses` (every seed with all three house pairs), and the wave metric
  `in_formation_10s`.
- **Raw data:** `docs/formation-results/engagement/games.csv` and `waves-by-shape.csv` (tags
  `pilot` and `pilot2`; shape labels carry the mode as `shape/mode`; the `engagements`, `resumed`
  and `broke_*` columns are the removed build's per-house engagement counters).

## Formation fixes, save 9860 / protocol 74 (after the 1.0.839 play-test)

These rules supersede the older sections below where they disagree.

- **Siege tanks are front-line armour:** Box role Armour, class Heavy for the other shapes, and first
  among the heavy armour (then other heavy armour, then light vehicles) so they hold the front row
  when it cannot take all of it.
- **Harvesters never join** (`joinsFormations`): no slot, no membership, no pace. Selected with a
  group they keep their ordinary order (a plain move to the clicked tile).
- **MCVs are protected** (`isProtected`): the MCV takes the middle of the middle row
  (`rows.size() / 2`, behind the front row from two rows) on the target itself; the rest of that
  row moves aside, sonic cells next to it. A Box with an MCV always forms the box.
- **Sonic rule:** only a sonic unit of the same type may stand in a sonic unit's lane
  (`mayStandInLane`). The damage code (`Bullet::update` sonic branch, `Map::damage`,
  `SonicTank::handleDamage`, `SonicTrike::handleDamage`) hurts every unit in the wave, friends
  included; a sonic tank ignores damage whose shooter is a sonic tank, a sonic trike damage whose
  shooter is a sonic trike, and neither is immune to the other type or to a wave whose shooter has
  died. Damage rules are unchanged. Every shape, the slot fallback, the form-up tiles and the march
  check (`stepEntersSonicLane`, from the march on) keep the rule.
- **One speed.** The pace is the slowest member's reference speed, infantry included, and that
  member's type is the pace unit (saved). Members that joined this cycle form up first
  (`formUpTiles`: the shape centred on the group, moved forward until its foremost slot is level
  with the foremost member; skipped for a march under `kFormUpMinMarch` = 8 tiles): they walk at
  full speed to their form-up tiles and wait there; once every member stands on its tile (or cannot
  get closer) the group marches and each member's order towards its slot is given again
  (`FormationOrders::Resume`). On the march every capped Dynasty step takes at least as long as
  the pace unit's step on that tile (`UnitBase::formationPaceStepLength`); a member more than
  `kRecoverLagTiles` = 1 further from its slot than the leader runs at full speed, and members more
  than `kHoldLeadTiles` = 2 ahead of the last member wait (`marchState`), never while a member waits
  at a sonic lane. Marching members plan routes through and wait behind other marching members of
  their formation (`canPathThrough`, `marchesWith`), so rear rows do not detour round front rows.
  Applies to player moves, formation hunts until contact, and AI formation moves.
- **Saved (9860):** form-up tile, resume kind, pace unit type (13 bytes after the 9859 fields).
- **Measured** (`formation_movement_probe`, Habbanya-Autumn, Combined arms, 2 sonic tanks, 2 siege
  tanks, 2 tanks, 2 launchers, MCV, 2 quads, 2 troopers and a harvester, 384-cycle windows while the
  block's centre is 35-75% of the way): before (1.0.839) speed spread 25.6%, shape error 10.0 tiles,
  stretch 7.0 tiles beyond the planned depth; after 10.3-14.2%, 1.2-1.4 tiles, 2.2 tiles; MCV with
  members ahead, behind and on both sides on every steady cycle; harvester outside the formation;
  no unit in a sonic lane on the steady march. Form-up of that scattered group takes about 28 s
  (the troopers walk farthest).
- **Colonist escort ring** (`QuantBot::colonistEscortPlace`): the MCV keeps its own colonisation
  order; its escorts take places relative to its tile and heading (the two front corners 3 tiles
  ahead, then behind, then the flanks; sonic escorts only front-row places), in Area Guard with the
  guard point on the place, so they fight on contact and re-form. Keeping the places
  (`QuantBot::escortColonist`):
  - Upkeep runs every cycle while a colonist drives (`QuantBot::keepColonistEscortsInPlace`, from
    `QuantBot::update` before the unit-pass schedule), so a place that moved with the MCV's tile is
    followed at once, not up to 50 cycles later; it is derived from live state only (the per-cycle
    escort set is derived afresh by the unit pass afterwards).
  - An escort already walking to within 2 tiles (`kEscortPlaceSlack`) of its place keeps its route:
    every new order resets the path and the unit waits for a new one.
  - A new order aims where the place will be one MCV tile further along the heading; an escort
    standing there waits for the MCV to come up.
  - An unpassable place (terrain, structure, or a unit standing there - a route to an occupied
    tile fails and the engine waits ~500 cycles before retrying) becomes the nearest passable tile
    on the same side of the MCV, at least two tiles to that side, so the MCV's one-tile weaves do
    not swap the escort's side or put it in the MCV's lane.
  - No formation pace: an escort that was in a formation leaves it, so nothing caps it below the MCV.
  Measured in `quantbot_mcv_deployment` (two tanks): the colonist deploys; escort on 3+ sides on
  3229 of 3713 march cycles (86%), 4 sides on 480 (12%); before 1636/3008 (54%), 228. The march is
  longer (3713 vs 3008 cycles): on that fixture's structure-striped rock the right-hand escort has
  to cross the MCV's lane to reach its side, and the MCV waits for it.

## Shapes (`FormationPlanner::Shape`)

Every shape faces the 8-way direction from the group's centroid to the target
(`Plan::forward`), and every slot is validated as before (inside the map, standable, unique,
deterministic ring-search fallback).

- **Box** (default, index 0): today's layout (below). A tight group keeps its own shape
  unless that leaves someone in a sonic lane; then it forms the box.
- **Combined arms** (1), used by the AI: sonic units and tanks (tank, devastator, flame
  tank, other heavy armour) in the front row, further tanks in rows behind it; launchers,
  siege tanks, deviators and rocket trikes behind them; infantry, then harvesters/MCVs at
  the rear. Quads, trikes and raider trikes stand on both flanks of the fighting rows.
  The fastest light vehicles go ahead as **scouts**: 1 below 8 members, 2 below 16, 3 from
  16 (`scoutCount`), never more than there are light vehicles, `scoutDistance` = 4, 5 or 6
  tiles (10 and 20 members) ahead of the front row, spread across the front and outside
  every sonic lane. Siege tanks count as ranged (long-range artillery), by judgement.
- **Line** (2): every cell in the order sonic, heavy, light, ranged, infantry, support,
  up to 16 abreast (`kLineMaxWidth`) per rank.
- **Column** (3): the same order, 1 abreast up to 3 cells, 2 up to 16, then 3
  (`columnWidth`).

Within a row, sonic cells take a contiguous block in the middle and the others keep their
current left-to-right order either side of it.

## The sonic-lane rule (all shapes, player and AI)

`inSonicLane(sonic, other, forward)`: `other` is strictly ahead along `forward` and at most
one formation column to either side (1 tile straight, the diagonal column pitch diagonally).
Sonic tanks and sonic trikes (`isSonic`) fire a wave that hurts friends, so:

- All sonic units stand in the front row, which widens to hold them all; nothing is ever
  planned ahead of their lanes (scouts included).
- Slot resolution resolves sonic units first; a relocated slot is accepted only if it is
  out of every sonic lane (and a sonic unit only level with any sonic unit whose lane it
  shares). This holds whenever a usable tile exists within `kMaxSearchRadius`; a member
  with none stays where it is, as before.
- **On the march** (`FormationOrders::stepEntersSonicLane`, `UnitBase::navigate`): a member
  of a formation with a facing that would step into a marching sonic member's lane (judged
  on the tiles each member stands on and moves to), or a sonic member whose step would
  bring someone into its lane, waits like for a moving blocker. A pair that already shares
  a lane does not stop either unit. Formations without a facing (`doFormUp`, protocol-71
  replays) keep only the planned slots.

## Hunting in formation

A hunting formation (`UnitBase::isFormationHunt`, saved) marches at the group's pace like
any formation. As soon as any member makes contact (its target is an enemy within
`huntTowardRange()`, found by `FormationOrders::update()`) or is hit by an enemy
(`UnitBase::handleDamage`), `FormationOrders::breakHunt` ends the formation for every member
in the same cycle: pace and slots are dropped, and each fighter without a target attacks the
contact if its attack mode keeps a target that far, otherwise closes in on it, fighting
whatever it meets (`engageFormationContact`). Attack-move leashes and Hunt take over from
there; an attack-move or patrol resumes its walk afterwards. A hunting member also leaves
on reaching its slot (a patrol's next leg runs without pace). A plain formation move keeps
today's behaviour: only a member in contact leaves.

## Controls

- **Unit panel:** with 2+ of the local house's ground units selected, a row of five buttons
  under the command buttons (`FormationBar`): Off, Box, Combined arms, Line, Column. The
  current choice is held down; tooltips name the hotkeys. A click calls
  `Game::chooseFormation` and applies to the next move, attack-move or patrol order. A shape
  also forms the selected units up in it where they stand ("Form up where they stand" above);
  Off leaves them where they are.
- **`Ctrl+F`** switches formations on or off; **`Ctrl+Shift+F`** picks the next shape (and
  switches formations on). Switching on or picking a shape forms the selection up like the
  buttons. Plain `F` still selects the next factory. Both show a ticker line.
- Persisted in the ini as `General/Formation Moves` and `General/Formation Shape` (0-3).
- **Right-click / M move:** a formation move in the chosen shape (`CMD_UNIT_FORMATION_MOVE`).
- **Attack-move (A) and patrol (Q):** with formations on, a group order that replaces the
  orders is a hunt in formation (`CMD_UNIT_FORMATION_HUNT`): attack-move click = hunt in
  formation towards that point. Shift-queued orders keep their slots without pace.

## Planner (`include/FormationPlanner.h`, `src/FormationPlanner.cpp`)

The planner is pure and deterministic, and uses integer and FixPoint arithmetic only. It takes
these inputs:

- the members, each with object id, item, current tile, role, reference speed and an infantry
  flag;
- the target tile;
- the map size;
- a `CanStand(member, tile)` query (terrain and structures, never units);
- the infantry capacity per tile (`NUM_INFANTRY_PER_TILE` = 5).

and the shape. It returns one slot per member, sorted by object id, the group speed:
`groupPace()`, the slowest *vehicle's* reference speed (infantry set it only for an
all-infantry group), the facing (`forward`) and the scouts.

- **Member order:** members are sorted by object id before any other step, so the plan does not
  depend on the order the caller lists them in.
- **Coherent group:** a group is coherent when every member is within 6 tiles (Chebyshev) of the
  integer centroid. Its relative offsets are kept, but each axis is compressed so the gap
  between neighbouring values is at most 2 tiles. The result is recentred on the target.
- **Box:** any other group (or a tight one that would block a sonic lane) forms a box. It faces the 8-way direction from the centroid to the
  target. The width is `ceil(sqrt(1.5 n))`.
  - Rows are filled in this order: armour (sonic units first, all in the first row, then
    tank, quad, trike, raider trike, devastator and others), then ranged (launcher, elite launcher, siege tanks, deviator, rocket
    trike), then infantry, then support (harvester, MCV).
  - Each role starts a new row, except infantry. Infantry first fill the free flank cells of
    the row in front of them, then take rows of their own.
  - Short rows are centred.
  - Within a role, members keep their current left-to-right order, so their paths do not cross.
  - The box is centred on the target, with the first row ahead of it.
- **Tiles:** every vehicle gets its own tile. Infantry share a tile with other infantry, up to
  the capacity.
- **Invalid slots:** a slot that is off the map, cannot be stood on, already taken or full is
  replaced by the nearest valid tile. The search uses Chebyshev rings out to 32 tiles; within a
  ring the smallest squared distance wins, and ties go by ring order. Armour is resolved first.
  If nothing valid is found, the member stays where it is.
- **Small groups:** groups of 0 or 1 return `formation = false` and a plain move to the target.
- **Catch-up rule:** `runsAtFullSpeed(lag, centroidDistance)` returns true when `lag > 5` or
  `centroidDistance > 10`.
- **Group ids:** `makeToken(cycle, index)` is 20 bits of the game cycle plus an index of 1 to
  15, and is never 0. `makeGroupID(playerID, token)` puts the issuing player in the top byte,
  so two co-op players on one house can never share a group.

## Engine side (`include/FormationOrders.h`, `src/FormationOrders.cpp`)

- `planGroup(units, target, shape)` is **the single planning entry point**. It plans eligible units
  only: active ground units on the map, never aircraft or sandworms. `canStand` excludes tiles
  with a structure, and mountains for anything except infantry. Integration should route the
  RTS-controls attack-move, patrol and queued-waypoint orders (`Game::issuePositionOrder`)
  through this function.
- `join(units, groupID, slots, hunt, facing)` sets membership, the hunt flag, the facing, and gives the whole group the slowest pace,
  including members that joined through earlier per-unit commands.
- `revalidatedSlot(unit, slot)` handles a slot that has become unusable, for example because a
  building went up. It falls back to the nearest usable tile in the same deterministic way on
  every peer.
- `update()` runs every cycle in `Game::processObjects` before any unit moves.
  - A member leaves its formation when it is inactive, picked up or dead, or when it has an
    enemy target within `huntTowardRange()` (contact).
  - It also leaves when it is idle: not moving, no movement intent, no target, no attack
    position, and no pending target or path request. This covers arrival.
  - A group with only one member left is dissolved.
  - Each remaining member gets its catch-up flag. The lag is its remaining tiles to its slot
    (or to its destination if it has no slot) minus the group minimum. The centroid distance is
    measured to the group's mean tile.

## UnitBase state (saved, gates 9857 and 9859)

- **Saved fields** (contiguous, appended after the hunt-toward fields):
  - `formationGroup` (Uint32)
  - `formationSlot` (Coord; invalid means the member keeps its own order and only matches the
    group's pace)
  - `formationSpeedCap` (FixPoint)
- **9859, appended:** `formationHunt` (bool) and `formationFacing` (Uint8 facing code,
  0 = none). A 9857 save loads every formation as a plain march without a facing.
- **Not saved:** `formationCatchUp` and the per-cycle set of formations with sonic members is recomputed at the start of every cycle, so a loaded game
  and a spectator see the same value.
- **Old saves:** saves older than 9857 load with no unit in a formation.
- **Reference speed:** `getFormationReferenceSpeed()` is the unit's speed on open sand,
  undamaged, unloaded and off-road. For Dynasty units that is
  `maxSpeed * step(sand) / step(255)`. Examples: tank 0.80, launcher 1.04, siege tank 0.64,
  quad 1.28, trooper 0.48, soldier 0.24, devastator 0.32.
- **Speed cap:** the realized speed of each Dynasty step (`step * 0.08 * scale`) and the legacy
  `getTerrainAdjustedSpeed()` are both limited to the cap. The cap does not apply while the
  catch-up flag is set.
- **What ends membership:**
  - any player command that is a unit order (through the `applyMovementOrder` path, plus
    SETMODE, SENDTOREPAIR, CAPTURE and HARVESTER_RETURN);
  - any AI `Player::do*` unit order;
  - a carryall pickup (`setPickedUp`);
  - deviation, either direction;
  - the upkeep rules above.

  Engine-internal retargeting does not end membership.

## Commands (protocol 71, extended in 73 and 75)

`CMD_UNIT_FORMATION_MOVE(OBJECT_ID, X, Y, PARAMETER)` and, new in 73,
`CMD_UNIT_FORMATION_HUNT(OBJECT_ID, X, Y, PARAMETER)`. Both have 4 parameters and are
classified as acting on an owned object. `PARAMETER` (`FormationOrders::packParameter`) is
the 24-bit group token, the order kind in bits 24-27 (0 Move, 1 AttackMove, 2 Patrol, 3 FormUp
from 75) and the facing code in bits 28-31; a protocol-71 bare token reads as a Move without a
facing. The move executor refuses any kind but Move or FormUp (FormUp also makes the slot the
member's form-up tile), the hunt executor any kind but AttackMove or
Patrol, both an unknown facing (> 8). The hunt executor revalidates the slot, issues a
non-queued attack-move (`doIssueOrder`) or patrol (`doIssuePatrol`) to it and joins the
hunting group with the facing; ineligible units get the plain order.

- Commands are capped at 4 parameters, so a single command per group is not possible (see
  deviations). The client sends one command per unit, all carrying the same token.
- The executor checks ownership (`mayActOnObject`), a valid token and an on-map slot.
- It then revalidates the slot, issues a forced `doMove2Pos` and joins group
  `makeGroupID(issuer, token)`, recomputing the group's cap.
- A unit that is not eligible (for example an aircraft) gets the plain forced move.
- The command is counted as a human unit order for the QuantBot human-order lease.

## Player

- **Orders that use formations:** a right-click move (`handleSelectedObjectsActionClick`) and
  the M move cursor (`handleSelectedObjectsMoveClick`) go through
  `Game::issueSelectedFormationMove`.
- **Which units:** the formation covers the local house's selected, respondable, eligible units
  that this click simply moves. For a right click, that means no visible object under the
  cursor. At least 2 such units are needed.
- **Everything else in the selection** keeps its old per-unit action: attack or follow,
  aircraft, and structures.
- **`Ctrl+F`, `Ctrl+Shift+F` and the panel buttons:** see Controls above; choosing a shape forms
  the selection up where it stands through `Game::issueSelectedFormUp`.
- **Options → Controls** has a "Move groups in formation" checkbox. It is on by default and is
  stored as `General/Formation Moves`; the shape is `General/Formation Shape`.

## AI

Who is sent and when are unchanged everywhere. Only how a chosen group moves is changed.
Group moves with slots use Combined arms (`FormationOrders::kAIShape`), so scouts and the
sonic-lane rule apply. `Player` has three helpers:

- `doFormationMove(units, x, y, forced)` gives each unit a Combined-arms slot, a move to it
  and the formation's facing.
- `doFormationHuntToward(units, x, y)` gives each unit a hunt-toward walk to its own slot in
  a hunting formation with a facing: the first contact breaks the group into a fight.
- `doFormUp(units)` keeps each unit's existing order and only applies the group's pace (no
  facing, so no lane-keeping on the march).

All three need at least 3 eligible units. Below that, the units get the old plain order, or
nothing changes.

| Caller | What changed |
|---|---|
| QuantBot `launchGroundHunt` (custom Hunt waves, campaign waves incl. flanking) | hunting formation in the `WaveFormation` shape (default Combined arms), see QuantBot waves below; `None` keeps the old orders |
| QuantBot `scrambleWholeArmyToDefend` (1.0.832 nearest-hunt) | unchanged: no slots, no pace (defence is never slowed) |
| QuantBot `scrambleUnitsAndDefend` (district defence) | unchanged: no pace (defence is never slowed); a defence order on a wave member ends its membership |
| QuantBot `applyArmyPosture` (army gathering / recall) | the units recalled this pass take Combined-arms slots around the rally where the slot is safe assembly ground by `withdrawUnit()`'s rules (radius, not reserved, no bloom, passable, no danger) and nobody else's destination, in id order; the rest keep their assembly slot; then `doFormUp` |
| `CampaignAIPlayer` attack team | ground units (3+) `doFormationHuntToward` the chosen target's nearest point: a Combined-arms march at the slowest pace that breaks into a fight on contact, then Hunt; aircraft and smaller waves keep HUNT + forced attack; marching members are not restaged |
| `AIPlayer::attack` | `doFormationMove` (Combined arms) to the wave destination, then HUNT, then `doFormUp` |
| `SmartBot::attack` | unchanged: no pace (pure Hunt wave, same reason) |

Player orders from the RTS-controls work use the planner too: `Game::issuePositionOrder`
gives every unit its own formation slot in the chosen shape for attack-move, patrol and
Shift-queued waypoints when "Move groups in formation" is on. A non-queued attack-move or
patrol hunts in formation (pace, facing, break on contact); Shift-queued orders carry no
pace. A Shift right-click therefore queues slot moves instead of starting a formation march.

## QuantBot waves in formation

Who QuantBot sends, when, and at what is unchanged; only how a launched ground wave travels.

- **Setting:** `QuantBot Config.ini`, `[General Behavior] WaveFormation = Combined | Box | Line |
  Column | None` (code default `Combined`). The key is optional and deliberately NOT in the
  shipped `QuantBot Config.ini.default`: that file is part of every mod's effective checksum, and
  changing it makes saves from earlier builds refuse to load ("This game needs an older mod
  version"). Read with the other QuantBot settings and part of the QuantBot config hash, so every
  peer of a match runs the same shape.
- **Custom waves** (`launchGroundHunt`, Easy to Brutal): the ground members hunt in formation
  (`Player::doFormationHuntToward`) towards the closest point of the wave's objective - the
  tracked wave's front (`customWaveObjective` of the lead: the observed enemy base the strength
  survey already anchors on), else the target engine Hunt picks for the lead. First contact
  breaks the formation; from there every member is an engine hunter as before.
- **Campaign waves:** the attackers of one objective hunt in formation towards it and are sent
  at it again by `campaignControlsUnit()` when idle, as before; Hard/Brutal flankers march their
  detour as one forced formation move (`doFormationMove`) from the flank group's centre, then
  carry on as before. Harvesters, MCVs and aircraft are never members; groups below
  `kMinAIGroup` (3) and `None` get exactly the old per-unit orders (probe-checked).
- **Engine changes the measurement showed were needed** (they apply to AI hunting formations,
  `Resume::HuntToward`, so also `CampaignAIPlayer` attack teams):
  1. *Hunt kept on the break* (`engageFormationContact(enemy, hunter)`): the close-in walk was a
     plain move that left Hunt, so a broken wave stood in Guard after its first fight.
  2. *Form-up in Hunt* (`startFormUp` uses `doHuntToward` to the form-up tile; reaching it does
     not end the walk while forming): members forming up in Guard looked like idle home troops
     and QuantBot re-ordered them, which ended their membership - half the waves had dissolved
     within a second of launch (formation lifetime median 0 s).
  3. *Form-up deadline* `kHuntFormUpMaxMs` = 15 s (age read from the group token, no new save
     state): a 46-58 unit army forming up in a crowded base took 140-184 s before it marched.
  4. *Sonic lanes out of shape:* a sonic member still recovering its place (after the deadline)
     neither waits at a lane nor holds one; otherwise it and the members around it waited for
     each other for ever (the probe's 15-unit wave travelled 4 tiles in 25 s).
  5. *No stall airlift for formation members:* the 3-failed-paths carryall request ignored that
     a formation member waits on purpose; it took members out of the formation.
  6. A lone forming hunter left by its group hunts on to its slot instead of standing in Guard.

### Measurement (Hard vs Hard, vanilla, 30 game minutes)

`tests/ai/formation-wave-matrix.py` drives `run-campaign-balance.py --formation-measure
--wave-formation <shape>` (one run at a time, run directory deleted after each), maps 2P 64x64
Face Off, 2P 128x128 Habbanya-Penny, 2P 128x64 Ergun-Sahij, seeds 486409243, 1841712204,
41562270, the same seeds for every shape; `--report` prints these tables. A wave is a new
tracked dispatch with at least 3 ground members outside the enemy base area. *Contact* is the
first cycle a member has an enemy target within max(weapon, view) range, fires, or comes within
10 tiles of an enemy building. Shots: members' primary shots in the 30 s after contact. Lost /
killed: value of members destroyed, and of enemies destroyed within 10 tiles of a living
member, in the 60 s after contact. Base-arrival spread: first to last member within 10 tiles of
an enemy building (the older metric). Survival: members alive 5 min after dispatch. Seed range:
the per-run mean spread and per-run net trade (killed - lost) over the 9 runs.

Final code (mean / median per wave; 9 runs per shape; both houses use the same shape):

| Shape | Waves | Base-arrival spread s | Shots 30 s | Lost 60 s | Killed 60 s | Killed / lost | Net trade per run | Survival | In formation at contact |
|---|---|---|---|---|---|---|---|---|---|
| None | 63 | 114.3 / 110.9 | 33.1 / 22.0 | 872 / 600 | 3722 / 2820 | 4.27 | 4910..41600 | 51% | - |
| Combined | 61 | 75.7 / 66.2 | 27.4 / 19.0 | 978 / 750 | 3566 / 2575 | 3.64 | 5850..32150 | 55% | 71% |
| Box | 60 | 79.9 / 54.5 | 29.5 / 24.0 | 962 / 700 | 4135 / 3600 | 4.30 | 6510..45140 | 50% | 73% |
| Line | 62 | 71.8 / 55.1 | 26.0 / 20.0 | 942 / 550 | 3643 / 3310 | 3.87 | 6300..40940 | 58% | 63% |

Per map, killed / lost (None, Combined, Box, Line): Face Off 5.70, 8.79, 8.62, 12.37; Penny
5.16, 3.16, 5.22, 2.85; Ergun-Sahij 3.30, 3.25, 3.46, 3.55. Army value of both houses at
10 / 20 / 30 min: None 3844 / 15428 / 20527, Combined 3844 / 14822 / 21714, Box 3844 / 15081
/ 20362, Line 3844 / 15072 / 21412; 2-3 of 9 matches decided in 30 min for every shape (with both
sides on the same shape, the outcome says little about the shape).

Before/after the modifications (Combined, same seeds):

| Variant | Waves | Base-arrival spread s | Shots 30 s | Killed 60 s | Killed / lost | Survival | In formation at contact |
|---|---|---|---|---|---|---|---|
| Launch in formation only (engine as 1.0.840) | 105 | 99.0 / 90.5 | 17.2 / 11.0 | 2312 / 1395 | 4.41 | 74% | 15% |
| With changes 1-6 (shipped) | 61 | 75.7 / 66.2 | 27.4 / 19.0 | 3566 / 2575 | 3.64 | 55% | 71% |
| ... plus members already in contact at launch left out of the formation (rejected) | 64 | 108.9 / 99.9 | 24.2 / 19.0 | 3008 / 2350 | 3.28 | 58% | 83% |

Without the changes the members fell out of their formation while forming up, stood in Guard and
were re-dispatched as "new" waves (105 instead of ~62), so the wave hardly fought (17 shots,
killed 2312 per wave). The rejected variant kept more members in formation but arrived more
spread out and traded worse, so it was dropped.

**Default: Combined arms.** It narrows the arrival spread most consistently against None (75.7
against 114.3 s mean, 66 against 111 s median) and keeps more of the wave alive (55% against
51%), but it trades somewhat worse in the first minute (killed/lost 3.64 against 4.27; 17% fewer
shots), mostly on Penny, the large map. The per-run net trade ranges overlap widely
(5850..32150 against 4910..41600), so this is not clearly worse, and Combined stays the default
as Stefan prefers. Box traded best of the measured options (4.30, killed 4135 per wave, best or
level on all three maps) and is the one to switch to (`WaveFormation=Box`) if first-minute
trade matters more than arriving together; Line gave the tightest arrival but the weakest Penny
trade. Brutal vs Brutal was not measured in this round.

## Verification of the shapes branch (Mac mini, Release, `--parallel 4`)

`ctest --test-dir build -R "^(dunelegacy_tests|formation_planner_tests|formation_movement_probe|rts_controls_probe|rts_controls_tests|game_command_regressions|quantbot_whole_army_dispatch|quantbot_army_recovery|quantbot_custom_attack|menu_navigation_probe|deviation_reward_probe)$"`
passed 11 of 11 (after the wire-version pin was moved to 73; the unit suite runs 1067
cases: 1064 passed, 3 skipped).

- **`formation_planner_tests`** adds: unit classes, shape indices, scout count and distance,
  column width and facing codes; the lane geometry (straight and diagonal); Combined-arms
  role placement facing east, south and diagonally (tanks ahead of ranged, ranged ahead of
  infantry, flankers beside the fighting rows, the two fastest light vehicles exactly the
  scout distance ahead); scouts only when light vehicles exist (1 for 6 members, 3 for 30);
  Line 11 abreast in one rank and Column 2 abreast and 6 deep for 12 members, a second Line
  rank above 16; sonic tanks level, adjacent and in front in every shape, the front widening
  for 5 sonic tanks; a tight group with a tank ahead of a sonic tank forms the box; every
  shape identical over 24 member permutations with obstacles; and a property sweep of
  4 shapes x sizes 2-30 x 8 facings x {open, ~20% blocked} (1856 plans) checking that no
  slot is in a sonic lane, slots are unique, standable and on the map, and that the obstacle
  fields really relocated slots.
- **`formation_movement_probe`** (real engine, real player paths, Habbanya-Autumn):
  - Box on/off as before: spread 16.4 s on, 31.2 s off.
  - Hunting attack-move in Combined arms saved 300 cycles into the march: group, slot, pace,
    hunt flag and facing restored; all 12 reached their slots after the reload. A 9854 record
    loads without membership, a 9857 record as a plain march without a facing.
  - Combined arms, 13 units with 2 sonic tanks, 3 tanks, 3 launchers, a siege tank, 2 quads
    and 2 trikes, right-clicked 30 tiles east: 2 scouts planned 5 tiles ahead of the sonic
    front; every unit reached its slot (71.7 s); **0 steps into a sonic lane** during the
    march (judged every cycle on the group facing) and none at the end.
  - Line and Column of 10 tanks: 10 abreast x 1 deep, 2 abreast x 5 deep.
  - Hunt in formation (attack-move, 9 units, Combined arms) towards 4 enemy tanks: the group
    stayed in formation for 35.3 s, broke for every member in one cycle 3 tiles from the
    nearest enemy, every member was fighting or closing in on the enemy in the same cycle,
    and every member had a target within 9.9 s (the siege tank last).
  - Frames: `formation-march.png` (Box) and `formation-combined.png`: the Combined-arms
    group with its scouts out in front, the panel's five formation buttons with Combined
    arms held down and its tooltip naming Ctrl+Shift+F.
- **`game_command_regressions`** adds `FORMATION_HUNT_COMMAND_PROBE_PASS`: enemy issuer, zero
  token, kind Move, unknown kind, unknown facing and off-map slot refused; attack-move joins
  one hunting group with the slowest pace, the sent facing and unforced attack-move walks;
  a hit on one member breaks the group and every member targets the attacker; a patrol
  hunt broken by a member's contact in `update()`; a plain formation move does not break.
- **Pinned versions updated:** SaveCompat (9859), NetworkManager (73), CityRoad (enum order),
  NetworkHardening (arity and classification of the new command), deviation-reward (the
  formation record is 22 bytes).

## Verification of the Box branch (`feat/formations`, Mac mini, Release, `--parallel 3`)

`ctest --test-dir build -R "^(dunelegacy_tests|formation_planner_tests|formation_movement_probe|game_command_regressions|quantbot_whole_army_dispatch|quantbot_army_recovery|quantbot_custom_attack|deviation_reward_probe|unit_speed_probe|quantbot_launcher_kiting)$"`
passed 10 of 10 tests. The whole unit suite (`dunelegacy_tests`) ran 1013 test cases: 1010
passed and 3 were skipped.

- **`formation_planner_tests`** (`[formation]`, 12 cases):
  - determinism across 24 member permutations;
  - coherent-shape preservation and compression;
  - box role ordering facing east, south and diagonally;
  - fallback for impassable or occupied slots;
  - vehicle uniqueness and infantry capacity;
  - map-corner clipping;
  - catch-up boundaries;
  - token and group-id rules.
- **`formation_movement_probe`** (new; real engine, real right-click path, Habbanya-Autumn).
  Twelve units were used: 4 tanks, 4 launchers, 2 siege tanks and 2 quads, scattered and
  moved about 35 tiles east across sand.
  - With formations on, every unit got exactly the planned slot and all 12 arrived. Arrival
    spread (first to last unit within 4 tiles of the target) was **16.4 s**. The rearmost tank
    finished ahead of the foremost launcher, and membership cleared on arrival.
  - With formations off, every unit got the old forced move to the clicked tile and none joined
    a formation. Arrival spread was **31.2 s**.
  - The probe also saves mid-march, reloads, and confirms that group, slot and pace come back
    exactly and that all units then reach their slots.
  - A 9854 unit record loads into this build with no formation state.
  - It writes `build/formation-probe/formation-march.png`: the group marching abreast at the
    shared pace, rendered by the real `Game::drawScreen`.
- **`game_command_regressions`** prints `FORMATION_COMMAND_PROBE_PASS`. On real objects it
  shows that:
  - an enemy issuer is refused;
  - a zero or oversized token, or an off-map slot, is ignored;
  - the owner's three-unit plan forms one group with the slowest pace and forced moves;
  - a co-op partner's identical token maps to a different group;
  - a slot on a building moves to a usable tile deterministically;
  - a plain move ends membership;
  - an aircraft keeps the plain move;
  - a lone member is dissolved.
- **Updated version-pinned tests:** SaveCompat (9857), NetworkManager (71), CityRoad (enum
  order), NetworkHardening (arity and classification), and deviation-reward (strips the new
  20-byte record when building a pre-9849 unit record).

### AI wave measurement

Setup: `tests/ai/run-campaign-balance.py --formation-measure --local-spectator`, QuantBot Hard
against QuantBot Hard, vanilla mod, 30 game minutes. Three seeds (486409243, 1841712204,
41562270) on each of three maps.

- A wave is a new `customWave` dispatch with at least 3 ground members that are not already in
  the target area.
- A member arrives when it is within 10 tiles of a live enemy building.
- Spread is the time from the first to the last member arriving. Shots are the members' primary
  shots in the 30 s after the wave's first arrival.
- Only waves where at least 3 members arrived are counted.

The before numbers are from the base build 40f4e7a8. The after numbers are from this branch,
with defence uncapped and the pace set by the slowest vehicle.

| Map | Waves (before → after) | Spread mean (before → after) | Spread median (before → after) | Shots mean (before → after) | Shots median (before → after) |
|---|---|---|---|---|---|
| 2P 64x64 Face Off | 11 → 15 | 86.1 → 129.4 s | 50.5 → 112.5 s | 43.7 → 39.5 | 48 → 35 |
| 2P 128x128 Habbanya-Penny | 4 → 1 | 62.2 → 40.1 s | 38.6 → 40.1 s | 61.5 → 58.0 | 60 → 58 |
| 2P 128x64 Ergun-Sahij | 14 → 17 | 114.2 → 101.5 s | 109.7 → 92.5 s | 58.9 → 51.4 | 60 → 40 |
| All | 29 → 33 | 96.4 → 112.3 s | 78.1 → 100.8 s | 53.5 → 46.2 | 56 → 36 |

Total first-contact shots summed over all measured waves went from 1552 to 1524 (−2%). The
per-wave mean falls by 14% because the after runs split into more, smaller waves. The noise
between seeds is large: Ergun-Sahij seed 41562270 went from 293 to 82 shots, while seed
1841712204 on the same map went from 288 to 493.

There are two intermediate results:

1. **Slowest member, including infantry, sets the pace; defence also slowed.** Mean shots fell
   from 53.5 to 38.9 (−27%). The cause was holding mixed waves to the soldier's pace (0.24,
   against 0.80 for a tank). This is why the pace now comes from the slowest vehicle.
2. **First single-seed run (initial commit).** Mean shots fell from 48.3 to 36.5.

**Conclusion:**

- After these fixes, the shots drop per wave is within the seed-to-seed noise, and total shots
  are level.
- Pacing engine-Hunt waves does not narrow the arrival spread on this metric. Hunt picks each
  member's own target, so a wave spreads out by target rather than by speed.
- Pacing is still worth keeping where units share a destination: the player path and
  `AIPlayer` waves. The 12-unit real-engine probe shows the spread going from 31.2 s to 16.4 s.
- **Integration decision:** pace was removed from pure engine-Hunt waves (QuantBot
  `launchGroundHunt` and `SmartBot::attack`), since it widened QuantBot's measured arrival spread
  (96.4 → 112.3 s) without a shared destination to converge on. These waves behave as in
  1.0.833. Waves with a shared destination keep it: `CampaignAIPlayer` (one attack target) and
  `AIPlayer` (formation move to the wave destination), plus army recall.

## Spec deviations and limits

- **No group command:** commands carry at most 4 parameters (`CommandValidation`), so the group
  is sent as one command per unit with a shared token, as the spec's alternative allows. The
  speed cap is computed by the executor from the members rather than sent.
- **Hunt waves:** QuantBot waves march as hunting formations since the QuantBot waves work above
  (`WaveFormation=None` restores pure engine Hunt). The engine still picks each hunter's target
  after the formation breaks; the formation only carries the wave to its objective.
- **What "slowest" means:** the pace is the slowest *vehicle* measured on open sand (reference
  speed). Infantry set it only for an all-infantry group, because waiting for infantry measurably
  cost mixed waves their first-contact fire. The cap is set
  when the order is given and is not raised when the slowest member dies.
- **Catch-up lag:** "slot-relative progress" is the member's remaining tiles minus the smallest
  remaining distance in the group.
- **Defence moves are never slowed:** this applies to the base scramble and district defence,
  as decided by the integration owner after the first measurement.
- **Contact ends membership:** contact, meaning an enemy target within `huntTowardRange()`,
  ends membership; in a hunting formation it ends every member's. The fight is not
  speed-capped.
- **Token reuse:** a token repeats after about 4.6 game hours, and at the 16th group ordered by
  one controller in the same cycle. A clash with a still-live group would merge the two
  deterministically.
- **SmartBot:** unchanged after integration (see the integration decision above).
- **Lane-keeping only on the march of formations with a facing:** player orders,
  `doFormationMove` and `doFormationHuntToward` carry one; `doFormUp` groups (QuantBot recall,
  `AIPlayer` after its HUNT) keep only lane-clear slots. A member whose own slot lies ahead
  in another column can wait behind a sonic tank until that tank arrives and leaves the
  formation; units path individually, so the rule makes them wait rather than re-route.
- **Hunt break and Area Guard:** a member out of its attack mode's reach of the contact
  (Area Guard: 10 tiles, launchers 12) closes in on it instead of targeting it at once, so
  "every member hunting" is immediate and "every member has a target" took 9.9 s in the probe.
- **Command parameter packing:** with 4 parameters, the order kind and facing ride in the top
  byte of the token parameter of both formation commands (protocol 73).
- **Not built (non-goals):** air or naval formations, changes to who/when QuantBot sends
  units, and changes to the pathfinder.
- **Form-up in place, one speed:** the brief asked for the formation move path with all its
  rules. The re-form uses that path (planner, slots, harvesters out, MCV centred, sonic lanes
  clear in the formed shape, group pace cap) but as the group's form-up phase, in which
  members walk at their own speed and the lane wait does not apply - as in the form-up before
  every march. Marching on the spot gridlocked (see "Form up where they stand").
- **`Ctrl+F` forms up too:** switching formations on chooses the current shape, so it forms the
  selection up like that shape's button; the brief named the buttons and `Ctrl+Shift+F`.
- **Short formation moves (not changed):** a formation move whose march is under
  `kFormUpMinMarch` skips the form-up and marches straight to the slots under the march rules.
  When the slots overlap the group (a short move into the area it stands in), that is the
  situation that gridlocked the form-up in place, so it can gridlock the same way [inference
  from the probe; no short-move fixture was run].

## Strike staging (StrikeStaging, 2026-11-29)

Stefan, on his save "group": "the ai needs to test out staging a strike force of a large % of mlimit
before attacking instead of attacking piece meal ... they never attack with a big enough [army] to deal
real damage if economies are similar". Then: "the ai needs to monitor the success of its assaults. if
it is unsuccessful at a certain assault size it needs to use a larger assault force next time, up until
it gets to a large percentage of total mlimit. it needs to pool existing units as well as newly built
units into this attack squad." And: "the larger and larger attack waves should not be turned on in
campaign games." The diagnosis: a Custom Hard/Brutal house launches its whole army as soon as what can
leave is worth the house readiness (Brutal: AttackThresholdPercent 0.25 of the military value limit x
WaveReadinessPercent 60 = 15% of the limit), so every wave is about 15% of the limit while the rest is
still being built.

`[Force Concentration] StrikeStaging=1` (default 0; on in the Air copy) replaces the W launch gate for
the whole-army Custom wave (`QuantBot::launchGroundHunt`; the rules are `ForceConcentrationPolicy`'s
"Strike staging"):

- Never in a campaign: `QuantBot::strikeStaging` is false in campaign game mode, scenario games, the
  Dune City campaign and wherever the campaign policy applies, and true only for an autonomous Custom
  army in recovery mode.
- The pool: the free ground army - idle field units, new units and the survivors of the last strike -
  gathers at a home staging point (`strikeHomePoint`): the army assembly anchor, or, when that is not
  open ground, the nearest open tile around it (rings of up to 48 tiles, the side facing the enemy
  first) at least the bundle's clearance from the house's buildings and roads, outside the city's
  streets. The point stays put while the pool stages. Bundling walks every free unit there
  (`bundleUnit`, `orderBundleWalkers`: fighting, forced and role-holding units stay; at most
  `kBundleOrdersPerPass` orders per check, farthest first). Troops on their way into one of the
  house's zone garrisons (a capture order at a zone) and the holders of a defence role are not in the
  pool and do not count as ready. Pooled units keep no role: base defence takes them as it takes the
  bundled reserve.
- The release: the strike leaves when what can leave is worth the strike size (`threshold`), wherever
  it stands, every unit at the price the launch counts it; the whole pool leaves as one wave through
  the unchanged whole-army path, what is still walking included. A crowded house (its whole military
  value within `kStrikeCapSlackPercent`, 5%, of the limit, or over it) cannot grow its pool, so it
  leaves at once with everything free (`cap`). `StrikeStagingHoldMinutes` (1-60, default 3) after the
  pool was first ready it leaves with whatever it has (`timeout`), on the saved `bundleGateSince` clock
  that only a launch resets. The value standing within `bundleRadius(n)+2` tiles of the point is
  logged (`gathered`) but no longer decides anything.
- One strike is out at a time: until it is scored the pool keeps gathering at home
  (`attack_deferred`, `reason=strike_out`), unless the house is crowded: then the pool joins the
  strike that is out (`join`: its value and ground members are added to it), so a house at its unit
  limit never parks the overflow at home.
- Scoring (`updateStrike`, every `updateCustomWave`): a strike is scored when the house recalls its army
  (`retreated`), when its members still in the tracked wave are worth less than `kStrikeSpentPercent`
  (25%) of what left - dead or gone idle (`spent`) - or `kStrikeMaxMs` (6 minutes) after it left
  (`expired`). It succeeded when the enemy structures its members destroyed, at their price, are worth
  at least what it lost (its launch value less its members still alive and ours) and it reached its
  target: a member came within `kStrikeReachTiles` (10) of where the objective stood at the launch, or
  it destroyed a structure. Anything else is a failure, a strike that lost nothing but reached nothing
  included.
- The size (`nextStrikeSize`): the first strike gathers for the house readiness. After a failure the
  next gathers for `StrikeStagingGrowth` (1.0-4.0, default 1.5) times the size the failed strike
  gathered for, whatever value left with it, at most `StrikeStagingMaxPercent` (10-100, default 70) of
  the military value limit (the cap, never below the readiness). A success keeps the size; the
  `kStrikeDecayStreak`-th (2nd) success in a row takes `kStrikeDecayPercent` (90%) of it, never below
  the readiness, and starts the count again. On the group save (limit 100,000, readiness 8,750)
  failures alone run 8,750, 13,125, 19,687, 29,530, 44,295, 66,442, 70,000.
- Saved (`SAVEGAMEVERSION_STRIKE_STAGING`, 9921): the size, the success streak and the strike that is
  out (members, launch value and cycle, the size it gathered for, the readiness, objective, reached,
  structures destroyed). An older save starts with no size and no strike out, so its first strike
  gathers for the readiness.
- Telemetry: `STRIKE_STAGING: event=hold ... size= start= cap= streak= gathered= point=x,y` (first
  hold of a staging), `event=strike reason=... value= size= start= cap= gathered= members= met=
  target_at=x,y`, `event=join value= members= strike_value= strike_members= army= limit=` and
  `event=scored end=... success= destroyed= losses= reached= value= size= next=
  streak= cap= growth=`; the AI decision log adds `strike_home_point`, `strike_scored` and the
  `attack_deferred` reasons `strike_staging` (with `strike_size`, `gathered_value`, `held_cycles`) and
  `strike_out`. `forceStats` counts every whole-army wave and its value in basis points of the limit
  (`waves_launched`, `wave_limit_bps` in FORMATION_DUEL_HOUSE and houses.csv) whatever the setting,
  the holds and releases by rule, `strikes_scored`, `strike_successes` and `strike_size` (the size the
  next strike gathers for).

Earlier versions (v1-v3) held a one-off strike of a fixed share of the limit or the field room
(`StrikeStagingPercent` 40/60/80) at a forward bundle point. On the group save every first strike left
on the hold timeout: the pool jammed in the city's streets on its way to the forward point, 12-60
Troopers per house on garrison orders counted as ready, and base defence held part of the rest
(`docs/handover/2026-11-29-strike-staging.md`). v4 counted only the value standing at the home point,
held 15 minutes and sized the next strike from the value that left. On Stefan's save notattacking
(2026-11-30: "the ai isn't attacking... big buildups of units and not doing anything with them")
every house stood at 2-4 times its military value limit: 4,400-22,850 of 116,650-255,650 free
reached the point through the city, so each pool waited out the 15 minutes, and every failed crowded
strike set the next size to the 70,000 cap (`docs/handover/2026-11-30-not-attacking.md`).

Tests: `ForceConcentrationPolicyTestCase.cpp` (the size ladder, the cap and floor boundaries, one growth
step whatever left, the release wherever the pool stands, crowded, timeout and join, end and success
boundaries), `quantbot_force_concentration` (the campaign gate, the home point outside the streets, the
real `updateStrike` growth, cap and decay, a pool joining the strike that is out, the destroyed
structure credit to members only, and the save roundtrip with an older save),
`quantbot_strike_staging_campaign` (`tests/ai/strike-staging-campaign.py`: forced on, a vanilla and a
Dune City campaign mission play the same simulation and ground waves as with it off),
`tests/ai/strike-staging-save.py` (the group save, 30 minutes off and on: sizes follow the rule after
every scored strike, stop at the cap, and new units join the pool) and `tests/ai/not-attacking-save.py`
(the notattacking save, 10 minutes: every house launches within 240 s; per house the first launch,
units and value sent, census and carryall lifts). Study: `docs/handover/2026-11-29-strike-staging.md`.
