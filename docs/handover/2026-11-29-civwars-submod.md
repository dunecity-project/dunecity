# Civilization Wars as Dune City's submod (protocol 211)

Stefan, 2026-11-29: "civ wars. we want to make this a submod. it should have all changes we make for
dunecity and then its own specific ones" ... "civwars is really just dune city mod with a different
map seeding to start and research at beginning" ... "plus research on".

## Mechanism

- `mods/CivWars/mod.ini` names `Parent Mod = dunecity`. `ModManager::getRuleChain()` follows it
  (vanilla is never a parent, Workshop `ws-*` revisions never inherit, cycles stop).
- `ObjectData.ini` and `QuantBot Config.ini` resolve own -> parent -> vanilla -> install template.
  Civ Wars ships neither, so it reads Dune City's live files, including the Air's DEV_SWITCHES.
- Game Rules: Dune City's `GameOptions.ini`, then the player's `[Game Options dunecity]`, then
  CivWars' own `GameOptions.ini` (now only `Research Lab = true`). Saving Game Rules from Civ Wars
  writes Dune City's section and keeps that section's own value for every key Civ Wars sets.
- Checksums: a mod without a parent hashes exactly as before. Civ Wars hashes its layers in order.
  Its installer approval requires its own files to match the bundle exactly and Dune City to be
  approved.
- `Workshop::saveMod()` captures a submod as a complete copy (resolved rule files, one merged
  `GameOptions.ini`, no `Parent Mod`) from a staged folder, never by writing into the live folder.
  Earlier releases copied vanilla rule files into `mods/CivWars` at every game start; the changed
  bundle refreshes that folder once, which removes them.
- One gate helper: `ModManager::isDuneCityFamily(name)` (`isDuneCityContentActive()` for the active
  mod) replaces every `"dunecity"` name comparison, in the AI and the menus.
- The Mod Editor treats CivWars as bundled (copy it to edit).

## Civ Wars keeps

Map generation and the generated start (CivWarsGenerator, worm lanes, tech-1 zero-credit kit, the
hidden lobby tech selector), Research Lab on (`CivWars::matchRules` and its `GameOptions.ini`), and
its research AI (`QuantBot::civWarsResearch`: required progression, never CityResearchOrder's
deferral, never CityCapitalPacing's income hold on its Lab or studies, and while its city's tax
covers upkeep it pays its Lab and studies from cash in hand without the tank/harvester working
reserve), plus the default-off `[Civ Wars] Strategy` experiment.

Why the cash-in-hand rule (3v3 research window, `civilization_wars_probe_civ-3v3_*`): zeroing
every candidate inherited QuantBot key at once (team coordination, SpiceBloomHarvest,
CityCapitalPacing, the fleet ratios) left the failure unchanged; switching only the inherited
Original Unit Damage rule back on passed. Under Dune City's default City balance damage one house's
only harvester stalls at its field (584 cargo, `working_harvesters=0` from cycle ~16500), so its
income is tax minus the fifteen turrets' upkeep. Every research gate passed except funding: it held
1100-1172 credits against the 1000 study plus the 600 working reserve (tank + replacement
harvester). The culprit is that inherited rule acting through the research working reserve, not an
AI key; the expectation is unchanged.

## Civ Wars newly gains (Dune City's, live)

- All Units for All Houses (Dune City default on; the old CivWars rules left it off).
- Dune City's current ObjectData and QuantBot settings, including the Air DEV_SWITCHES (it ran
  month-old vanilla copies on the Air).
- Dune City's AI scopes: spice-bloom harvesting (default on), the 1v1 light-harvester-raid opening
  (DuelOpeningPlan 2), team coordination in 2v2/3v3, the FFA vulture scope, Batch3 City economy
  experiments including CityCapitalPacing for non-research capital, and City fleet ratios.
- The player's Dune City Game Rules choices. Original Unit Damage, Sandworms Respawn, Trooper
  Anti-Air and City Effects are no longer forced on: under Dune City defaults the damage model is
  City balance; Stefan's own Dune City rules keep Original Unit Damage on.
- Workshop snapshots of Dune City (`ws-*`) count as Dune City for these gates too.

## Old saves

A Civ Wars save pins its revision: the old one, with its copied rule files and old Game Rules,
still loads as `ws-<hash>`. The QuantBot code itself is current, as for every old save.

## Checks

`civwars_submod` (tests/mods/run-civwars-submod-probe.py): an old-bundle build saves a Civ Wars
game; the current build drops the copies, plays Dune City's rules and files with its own Research
Lab, picks up a shipped QuantBot switch, saves Game Rules into Dune City's section without Research
Lab, and loads the old save with its pinned revision and QuantBot settings.

Changed expectations, both Civ Wars only (no Dune City or vanilla expectation changes): the Civ
Wars skirmish and menu probes expect Dune City's rules instead of forced Original Unit Damage,
Sandworms Respawn and Trooper Anti-Air. `menu_navigation_probe_core_*` failed at its online Civ
Wars player-setup check (`menu-probe.inc`, "CivWars online lost the mode/mod/rules"), which still
required Sandworms Respawn on; the fixture profile's Dune City rules have it off. It now expects
the value from the rules each flow opened Civ Wars with.
