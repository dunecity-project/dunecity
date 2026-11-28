# Ornithopters defend only originally owned zones (protocol 176)

Stefan: "ornithopters should not rush to defend captured enemy buildings that are garrisonned.
only buildings which are originally owned by them, not captured ones".

## Change

`QuantBotInternal::capturedZone` is true for a zone whose owner is not the house that built it
(`ObjectBase::getOriginalHouseID()`, which `ZoneStructure::transferOwnership` never changes). That
covers both captures: a garrison capture (also marked by `getGarrisonOriginalOwner()`, the return
marker) and the 175 outside capture of an empty house, which is permanent and deliberately sets no
return marker. Neither capture site, the save format nor the return marker changes. A zone
retaken by the house that built it counts as its own again.

Every Ornithopter defence selector skips a captured zone:

- `scrambleUnitsAndDefend`: the emergency strike triggered by the damage callback (`tryLaunchOrnithopterStrike`).
- `onDamage`: the confirmed-hit grace (`assetAttackerContacts`) for Easy/Medium.
- `tryLaunchOrnithopterStrike`: `engagingAsset` and the proximity index (`defensiveContact`).
  A captured zone remains a structure the aircraft may fly home to.
- `aircraftDefenceTarget`: the engine-side target authorization on Easy/Medium.

GarrisonGrowRelease's "lot the house built itself" checks also require `!capturedZone`, so an
outside-captured house that later gains garrison places is not growth-released. The checks that
mean "emptying returns it" (`releaseQuietRear` keep-one, Soldier relief) still use the return marker.

Default behaviour, no switch (a direct correction from Stefan). No save layout change.

## Other defence responses (unchanged)

They have their own selectors, not shared with the air planner:

- Trooper rush (`rushZoneGarrison`) and Reinforce (`updateZoneGarrisons`) select any zone the
  house owns, captured ones included.
- Ground scramble (`scrambleUnitsAndDefend` after the air call) and the anti-air rescue
  (`defendStructuresFromAircraft`) still answer for every owned building.

## Acceptance (`ornithopter_owned_defence_probe`, headless nightly)

Real city game, Brutal QuantBot as Both at Easy/Medium/Hard/Brutal (offensive raids off), native
Capture of an enemy-built Residential lot (garrison) or empty density-0 house (outside), real
`handleDamage` callbacks, then 20 s of controller passes with the tanks firing.

| Case (each difficulty) | Expected |
|---|---|
| Garrison-captured and own lot attacked | ornithopter holds the own lot's attacker every step, never the captured lot's |
| Only the garrison-captured lot attacked | no ornithopter target in any step |
| Only the outside-captured house attacked | no ornithopter target in any step |

Without the fix (test-only commit) all garrison cases fail at the captured-lot hit.

Not verified: campaign opponents (`campaignLocalContact` path); the GrowRelease alignment has no
dedicated case (GrowRelease is default off).
