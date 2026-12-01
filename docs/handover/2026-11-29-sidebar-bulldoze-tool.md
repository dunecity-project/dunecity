# Sidebar Bulldoze tool (protocol 203)

Stefan: "need a little set of icons at top of menu one for bulldoze. for mass destroying buildings
when renovating for human".

## What it does

- A tool row of small icon buttons sits at the top of the nothing-selected sidebar stack, under the
  credits, with room for three more icons beside the first. The one icon today is Bulldoze: a light
  bulldozer silhouette (blade, windowed cab, track) in a 26-pixel button, drawn from the same vector
  geometry as the order cursors (`CursorAppearance::Action::Bulldoze`). The button shows pressed while
  the tool is on; the mouse cursor becomes the same bulldozer.
- Only a playing human gets the row (`Game::mayUseBulldozeTool`): observers and replays keep their
  sidebar exactly as before. Like the stack below it, the row yields to a selection, and selecting
  anything turns the tool off.
- With the tool on, a left-button drag (or a single click) over the map tints red every own thing the
  release would remove and outlines the rectangle; a hint at the top left counts buildings, zones and
  roads. Releasing sends the commands below; the tool stays on for the next sweep. Right click, Esc
  or the icon turn it off; a right click during a drag drops the sweep.
- The preview replans into the same storage only when the rectangle or the game cycle changes
  (`Game::refreshBulldozePreview`), the release issues that same plan, and the hint's texture is made
  again only when its text changes: nothing is allocated per frame or per release.
- What a sweep removes (`BulldozeTool::plan`, scan order, at most 256 commands per sweep, half the
  per-cycle lockstep limit; a second sweep takes the rest):

| Thing in the rectangle | Command | Result |
|---|---|---|
| Own building | `CMD_STRUCTURE_DEMOLISH` (the Destroy button) | Removed, no refund |
| Own building where buildings are sold (Tornie family, Selling Buildings on) | `CMD_STRUCTURE_SELL` (the $ button) | Sold for the existing refund, if the sell rule allows it; otherwise left |
| Own empty zone | `CMD_CITY_TOOL` bulldoze on its top-left tile | Removed, no refund |
| Own garrisoned zone | `CMD_ZONE_EVACUATE`, then the bulldoze | Occupants walk out unharmed, then the zone comes down. If anyone could not get out, the bulldoze is refused and the zone stands with them inside unharmed |
| Own road (a road the house laid) | `CMD_CITY_TOOL` bulldoze on the tile | Road removed |
| Construction Yard | as any own building | Removed: the existing Destroy rule allows it (Main approved) |
| Own Nuclear Plant (destroy rules) | none | Left: Destroy detonates it onto every house's objects |
| Zone an own garrison holds (captured) | none | Left: evacuating would hand it back to its owner |
| Road nobody owns (auto-paved, AI ring roads) | none | Left |
| Anything of an enemy or ally | none | Left |

Zones do not use `CMD_STRUCTURE_DEMOLISH` or `CMD_ZONE_DEMOLISH`: both collapse the zone on any
occupant still inside (a blocked crew comes out on the footprint with collapse damage), which the
zone garrison probes pin as the panels' behaviour. Both stay as they were.

## Network and saves

`CMD_CITY_TOOL` with `CityTool_Bulldoze` was a no-op. It now removes the issuer's own zone on that
tile while nobody is inside, else the issuer's own road there, and leaves anything else alone. That
changes lockstep execution, so `NETWORK_PROTOCOL_VERSION` is 203 (Integrator; 193 and 199 were
retired unshipped). No command ID, parameter or save field changes; SAVE9913 and the earlier save
gates (9910 GrowINTRO, 9911, 9912 NO_AUTO_RETREAT) are unchanged. The tool's drag state is this
machine's UI state only.

The execution check in `CitySimulation::executeCityCommand` recognises a zone by its item ID
(`isZoneStructure`) and a `static_cast`, not `dynamic_cast`: that file is linked into
`dunelegacy_tests` without the object and structure code, so RTTI on `ObjectBase`/`ZoneStructure`
there fails to link (candidate 7bec5a3d, AWS w6).

## Acceptance

| Requirement | Evidence |
|---|---|
| Icon row at the top of the menu, room for more | `bulldoze_tool_probe`: icon inside the sidebar below the credits, above the Ornithopter button, stack and builder shortcuts still on screen, at 640x480, 854x480 and 1280x720 |
| Real player path | Same probe: real SDL clicks on the icon and real SDL drags through `Game::doInput`, game cycles run |
| Only own demolishable things removed; enemy/ally/neutral untouched | Same probe: 4 own buildings, 3 own zones and 3 own roads removed; own Nuclear Plant, held zone, enemy/ally buildings, zones and roads and an unowned road unchanged in owner and health |
| Preview matches execution | Same probe: the drawn preview's targets equal the commands the release queues |
| Refunds per existing rules | Same probe: city sweep records no sale and no sale credits |
| Garrison occupants exit unharmed | Same probe: both Soldiers alive, on the map, own, at their exact health; Evacuate queued before the zone's bulldoze |
| Blocked exits never hurt the crew | Same probe: the public bulldoze command on an occupied zone is refused; with every free tile filled by allied walls, a real sweep sends Evacuate and the bulldoze, and the zone stands with both Soldiers inside at their exact health |
| Cancel | Same probe: right click and Esc close the tool (Esc opens no menu); right click mid-drag sends nothing |
| Execution-layer road authority | Same probe: enemy, ally and no-player road bulldozes refused on an own road; own command refused on enemy, ally and unowned roads and a plain tile; own road removed |
| Existing behaviour kept | `zone_garrison_probe`, `menu_probe_fixture`, `menu_navigation_probe_{core,tornie-family}_{640x480,854x480,1280x720}`, `stats_ui_*`, `ui_gallery_probe`, `game_command_regressions`, `dunelegacy_tests` |

## Not verified

- The Sell branch in a real Tornie-family game (it sends the existing `CMD_STRUCTURE_SELL`, whose
  refund rules have their own tests).
- A physical mouse, trackpad or touch screen, and the MacBook Air display.
