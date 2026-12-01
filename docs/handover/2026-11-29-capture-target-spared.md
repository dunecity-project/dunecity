# Turrets and garrisons spare a building their side is capturing

Since 206 (turrets and garrisons fire on enemy buildings by default in Dune City), a garrison
shot the enemy zone its own infantry were about to capture: in `infantry_zone_capture_probe`
squad_children, the first captured lot's Troopers hit the next child's capture target 11–13
times, so the capture landed on a damaged or destroyed lot.

Game rule, no switch: Gun/Rocket turrets (any structure seeker) and zone garrisons do not
auto-target an enemy structure or zone that a unit of their house, or of an allied house, has as
its Capture target, including while that unit walks there. They still fire on enemy units there,
and an explicit (forced) turret attack order still works.

## Implementation

- `House::captureClaims`: structure ID -> count of units holding it as Capture target. Derived,
  not saved; rebuilt from each loaded unit's attack mode and target.
- `UnitBase::syncCaptureClaim()` registers/releases on `setTarget`, `doSetAttackMode`,
  `transferOwnership`, carryall pickup, load and destruction, plus one compare per unit per
  cycle in `update()` for direct attack-mode assignments. No scan of units per shot.
- `House::spareForCapture(target)`: at most one hash lookup per same-team house, structures only.
- Used by `isAutonomousTargetVetoed` (structure seekers, all target searches), by
  `TurretBase::updateStructureSpecificStuff` (drops a held auto target once it becomes a capture
  target; turret-chosen targets now set `forced = false`), and by the garrison's building search
  and cached-target check.

Simulation change: the integrator assigns the protocol number. No save format change.

## Evidence

| Run | Source | Result |
|---|---|---|
| `20261129T163727-capture-spare-control-4323d4` | control: claims kept, turrets/garrisons not using them | `squad_children_building_fire` FAILS: all three targets lose combat HP (gross decline 433–859 x10^9 raw vs power 0–4.3 x10^9), garrison Trooper hits 11 and 12, third child never captures |
| `20261129T163714-capture-spare-a183f1` | fix | native probe 30/30 cases PASS; `squad_children_building_fire` three captures, gross HP decline = power-tick only, cohort hits 0; decoy enemy lot hit by garrison (16 damage) and turret (20 damage). Runner count bug (5 SPARED lines, expected 3) fixed after this run. Other 8 selected tests PASS; `turret_front_probe` red, already red on staging ancestors 5b12c4a5d/7a3187ab0 (QualTriage2 bisect) |

The new case adds an own Gun Turret at (30,15) covering all three lots and the decoy; the
original `squad_children` (building fire off) is unchanged.

Not verified: human playtest, Rocket Turret specifically, allied-house claims in a team game.
