# Ornithopters defend only originally owned zones (protocol 176)

Stefan: "ornithopters should not rush to defend captured enemy buildings that are garrisonned.
only buildings which are originally owned by them, not captured ones".

## Change

`QuantBotInternal::garrisonCapturedZone` is true for a zone whose `getGarrisonOriginalOwner()` is set,
the same field Capture and GarrisonGrowRelease use (it returns to that house when its garrison
leaves). Every ornithopter defence selector skips such a zone:

- `scrambleUnitsAndDefend`: the damage-callback emergency strike (`tryLaunchOrnithopterStrike`).
- `onDamage`: the confirmed-hit grace (`assetAttackerContacts`) for Easy/Medium.
- `tryLaunchOrnithopterStrike`: `engagingAsset` and the proximity index (`defensiveContact`).
  A captured zone remains a structure the aircraft may fly home to.
- `aircraftDefenceTarget`: the engine-side target authorization on Easy/Medium.

Default behaviour, no switch (a direct correction from Stefan). No save layout change.

## Other defence responses (unchanged)

They have their own selectors, not shared with the air planner:

- Trooper rush (`rushZoneGarrison`) and Reinforce (`updateZoneGarrisons`) select any zone the
  house owns, captured ones included.
- Ground scramble (`scrambleUnitsAndDefend` after the air call) and the anti-air rescue
  (`defendStructuresFromAircraft`) still answer for every owned building.

## Acceptance (`ornithopter_owned_defence_probe`, headless nightly)

Real city game, Brutal QuantBot as Both at Easy/Medium/Hard/Brutal (offensive raids off), native
Capture of an enemy-built Residential lot, real `handleDamage` callbacks, then 20 s of controller
passes with both tanks firing.

| Case (each difficulty) | Fix | Without fix (negative control) |
|---|---|---|
| Captured and own lot attacked | ornithopter held own lot's attacker 1251/1251 steps, captured attacker 0 | FAIL: captured hit sent the ornithopter |
| Only captured lot attacked | no target in any step | FAIL: captured hit sent the ornithopter |

Not verified: campaign opponents (`campaignLocalContact` path) and lots captured from outside
(empty houses keep no original owner, so they count as owned).
