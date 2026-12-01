# Repair all and Repair & upgrade all (2026-11-29)

Stefan: "we need a button for upgrade all, similar to repair all. so the repair button should have
repair all and repair & upgrade all as options".

## What the player sees

The sidebar row that said "Auto repair off/on" is now a split button in the same place and size:

- the main button (95 px) does the chosen option; the narrow button beside it (22 px, an up and a down
  arrow) switches the option, the way the AI behaviour row cycles its roles. No new row, so nothing in the
  sidebar moves.
- **Repair all** (the default): the label reads "Repair all: off/on" and a click switches the house's
  automatic paid repair, exactly as before (`CMD_HOUSE_AUTO_REPAIR`).
- **Repair & upgrade all**: the label reads "Repair & upgrade". One click switches automatic repair on
  (if it is off), then sends `CMD_BUILDER_UPGRADE` for every own builder that can be upgraded now: not
  upgrading already, below the highest level its technology allows. Cheapest first, stopping at the first
  upgrade the credits no longer cover (each started upgrade's full price counts against the balance, also
  with Technology Installments). The news ticker shows the result, such as
  "Repair all on. Upgrading 2 of 4 (credits)", or "Nothing to upgrade".
- The option is per game and starts on Repair all; observers do not get the row, as before.

Everything goes through the normal commands from the local player, so multiplayer and replays see the
same orders as clicking each building's Upgrade button. Scoutpost branch upgrades (Flamepost, Chemipost,
Slowpost) and the Tornie Wind Trap power upgrade are choices, not "the" upgrade, and are left out. Dune
City zones have no upgrade action (they grow through levels by themselves), so the option has nothing to
do for them.

No game rule changed: no switch, protocol or save change.

## Acceptance

| Requirement | Evidence (`repair_upgrade_all_probe`, real buttons through `Game::doInput`, 640x480, 854x480, 1280x720) |
| --- | --- |
| Two options, Repair all the default | row shows "Repair all: off" at start; main button and switch share one row inside the sidebar; Stats still ends at y 440 |
| Repair all repairs only | one `CMD_HOUSE_AUTO_REPAIR(1)` from the local player; damaged Wind Trap and Heavy Factory back to full health; no builder upgrading; a second click sends `CMD_HOUSE_AUTO_REPAIR(0)` |
| Option switch | shows "Repair & upgrade" with no command sent; switches back |
| Repair & upgrade all | eligible costs 200 200 250 300, 649 credits: auto repair on plus `CMD_BUILDER_UPGRADE` for the two cheapest, in order; status "Repair all on. Upgrading 2 of 4 (credits)"; those two start, the 250 and 300 ones never do; the damaged Wind Trap is repaired |
| Ineligible skipped | the Light Factory already upgrading, the Heavy Factory at its top level, the three of seven own builders whose technology gives no upgrade at tech 8, the own zone and the enemy Construction Yard get no command |
| Credits respected | credits never below zero on any cycle; 94 left after 10 s |
| Multiplayer-safe | only normal commands from the local player; an enemy `CMD_BUILDER_UPGRADE` leaves an own builder alone |

Queue job `20261129T151414-ctest-adc130` (source `31bf04fb27f2c3dcad2b355d682bba6e0cf8b90a`):
`repair_upgrade_all_probe`, `game_command_regressions`, `menu_probe_fixture`, the six
`menu_navigation_probe_*` and the `sidebar_grid_*` tests passed. `bulldoze_tool_probe` fails with
"the sweep touched something it must leave: object 7" both there and on the unchanged staging HEAD
`8dfad528` (job `20261129T151946-ctest-86382b`), so that failure predates this change.

Not verified: a person looking at the row on a real screen (the bulldoze probe's 640x480 frame shows the
row readable but in a smaller font than the full-width rows).
