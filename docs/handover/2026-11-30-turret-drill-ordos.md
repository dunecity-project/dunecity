# TurretDrill: the Ordos line and drill turrets placed away from the mass (2026-11-30)

`turret_drill_save` failed one line, "Ordos structures lost minute 72-95 >= 138 (his 276) and above the
control": 269 vs 271 on 56297ce43, and 247 vs 247 with the enemy Rocket Turret range rule (a9c913d9a).

## Why

The fixture pinned Turrets Can Fire On Buildings off in both arms. Kill attribution on Stefan's save
(diagnostic commits, never landed: a log line per structure destroyed, attacker and site) showed the drill's
own turrets destroyed 13 of Ordos's 247 losses, by splash. Within 9 tiles of the new turrets, the drill arm
destroyed more Ordos structures than the control in every replicate. Away from the mass, Ordos's losses
(house 0's Death Hand, reactor chain blasts credited to whoever destroyed the reactor, house 5) swung by up to
90 between replicates, whichever arm. The Rocket Turret range rule also stops Ordos from building within the
mass's reach: in replicate 0 Ordos built 74 fewer zones in the drill arm than in the control (at 56297ce43 it
built 59 more). The mass denied the sites but could not destroy what stood.

Three RNG replicates per setting (`game.randomGen` reseeded after load), HEAD f6035f71a:

| Ordos structures lost | buildings off: drill / control | buildings on: drill / control |
|---|---|---|
| replicate 0 | 247 / 247 | 391 / 287 |
| replicate 1 | 327 / 232 | 329 / 271 |
| replicate 2 | 253 / 271 | 300 / 232 |
| within 9 tiles of the new turrets (drill arm minus control) | +44, +18, +72 | +125, +125, +104 |

With buildings off, the line passed in 1 of 3 replicates. With buildings on, every line passed in 3 of 3,
but density, "≥80% touching", came out at 81%, 87% and 80%. Jobs: `20261130T004729-tdo-diag1-b7cc70`,
`20261130T010410-tdo-diag2-137bfe`, `20261130T011706-tdo-rep-b0-73117f`, `20261130T011706-tdo-rep-b1-2df30f`.

## Expectation change (Main approved)

Both arms now run with turrets firing on buildings, the Dune City default since protocol 206. Stefan,
2026-11-29: "in dune city change it so rocket turrets fire on enemy buildings by default again (option
enabled)". His demonstration ran on 1.0.880, where turrets hit buildings
(`outputs/seewhatidid-20261127/analysis/acceptance-list.md`). No threshold changed.

## Product change (TurretDrill only, default off)

Turrets placed at the drill's own sites touched another 89-97% of the time. About 12-20% of drill orders
(22-37 a game) had their site refused when the turret was finished. Those turrets went to the city turret
search instead and mostly landed 15 tiles or more from the mass. They were most of the drill arm's
"elsewhere" turrets, which touched 46-68%.

Now such a turret takes the drill's waiting site, rechecked the way a stored site is, and its order follows
it. If no site is waiting, the turret waits for the next drill scan (2 s). Once the drill finds no site, or the
order is missed, the city search places it as before.

Not verified: games other than Stefan's save, and human-visible play.
