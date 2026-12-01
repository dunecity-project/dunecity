# Captured buildings (protocol 235)

Stefan, 2026-11-29: "you can't bulldoze buildings not originally owned by you. capturing enemy
buildings should have a state similar to deviated units where both attributes are maintained".

## State
- `StructureBase::isCaptured()`: the house holding the structure (`ObjectBase::owner`, its control
  colour on the map and radar) is not the house that built it (`ObjectBase::originalHouseID`). This
  works like `UnitBase::wasDeviated()`. No new bytes: both houses are already saved, so older saves
  get the state from data they already have.
- Infantry capture keeps the builder (`InfantryBase` passes the old original house on). A zone's
  garrison capture or outside capture never changes it (`ZoneStructure::transferOwnership`).
- Recapture by the builder: owner and builder are the same house again, so the state clears. A
  zone the builder holds only through a garrison still goes back to the previous holder when the
  crew leaves, as before.
- Capture by a third house: the first builder stays the original house.

## Rule
`CommandAuthorization::mayRemoveStructure(issuer, owner, original)` allows removal only when
issuer == owner == original. `StructureBase::mayBeRemovedBy(house)` applies it in these places:
- `CMD_STRUCTURE_DEMOLISH`, `CMD_STRUCTURE_SELL`, `CMD_ZONE_DEMOLISH` (Command.cpp) and the
  Bulldoze city tool (CitySimulation.cpp). The check runs inside lockstep command execution, so it
  covers local and remote players alike.
- `StructureBase::canSell()` is false for a captured structure.
- The Bulldoze sweep (`BulldozeTool::plan`) skips captured structures.
- AI removal: turret retirement, wind-trap retirement, redevelopment lot clearing, battery
  clearance, park passages and pollution relocation.
- An ally with Tornie allied control no longer sells a building it did not build. This matches
  Destroy, which was already owner-only.

Repair, upgrade and garrison Evacuate are not removal and stay allowed.

## Panel
"Captured from <house>", in the builder house's colour:
- Structure and builder panels, and the inspect panel for another house's structure: across the top
  of the portrait.
- Zone panel: in the Destroy button's place, because its portrait area holds the garrison roster.
- Builders hide the line while upgrading, as they hide the portrait.

When the structure is captured, Destroy and Sell are hidden. A disabled button shows no tooltip in
this GUI, so the text explains why instead. Deviation draws nothing on the map or radar, so captured
structures get no map or radar mark either.

## Tests
`bulldoze_tool_probe` `checkCaptured`, at 640x480, 854x480 and 1280x720:
1. A Wind Trap captured by infantry and a zone captured by a garrison both keep their builder.
2. The panel text is checked.
3. Five removal commands from the captor and from the builder are refused, and the sweep plans
   nothing.
4. The builder's recapture clears the state and allows Destroy again.
