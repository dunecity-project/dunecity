# InfantryBeachhead (2026-11-29)

Stefan: "look at my save and the logs for infantry on my mba. you can use infantry to capture enemy
buildings on different rock formations and use them as a beachhead to grow a base of rocket turrets
and other buildings to capture the terrain".

QuantBot switch `[Force Concentration] InfantryBeachhead` (default 0, ON in the Air `DEV_SWITCHES`,
never in campaigns). Protocol 236; no save layout change (nothing is saved). Code:
`src/players/QuantBotBeachhead.cpp`.

## What Stefan did (his Air game, "Alkozeltser 4 Cities")

256x256, six Brutal QuantBots; Fremen were Stefan plus a QuantBot partner. Stefan placed 862 buildings
(349 Rocket Turrets), ran 165 Trooper squads and had 18 yards at 20 minutes; his partner made all 43
captures (40 with Troopers). The first beachhead was a Harkonnen Residential lot on a separate islet,
captured at 6.9 min; Stefan built zones and five Rocket Turrets there from 15.8 min. From 35.1 min
the Sardaukar rock took 99 turrets. The win came from city tax (1,658 zones, 89.6k tax/min, 845
turrets) and the late plane spend. The AI never grew off its home rock and never built round a capture.

## Behaviour

- Rock formation: a 4-connected area of rock and slab, mountains excluded (as `onOwnRockFormation`).
- Unit pass (custom city game, Garrisoning and Capturing on, not a Builder-only controller): every
  4 s, with no mission under way, the nearest free Trooper/Soldier (`spareForZoneGarrison`) and the next
  nearest as escort get a Capture order at an enemy zone that is visible, empty, not a Hospital, has an
  open side, lies on a formation of at least 16 tiles where the house has no building, within 96 tiles,
  and is lightly defended: no visible enemy Gun/Rocket Turret within 9 tiles and at most one visible
  enemy fighter within 6 (ZoneCaptureRaid's radii). One mission at a time; 30 s between missions; a
  failed target waits 5 min; a mission is abandoned after 4 min. The Zone Garrisons pass owns the crew
  once ordered (no-progress and held-by-other endings).
- Beachhead: a formation without our Construction Yard where we hold a captured zone (from any tactic);
  it stays one while we hold a building there.
- Build pass: one order per 4 s scan, through the ordinary yard path (`chooseYardInfantryBeachhead`,
  after the front turrets): Rocket Turrets first (2, then one per 3 zones, at most 8), then the zone the
  city demands (`affordableCityZone`, at most 16 zones). Sites follow the front-turret and zone placement
  legality on that formation; turrets keep one tile apart, beside the zones held there. A turret
  that cannot be powered asks for a Wind Trap first. `beachhead_turret` passes the core-before-rockets
  and standing-battery vetoes; `beachhead_zone` keeps its chosen site.
- Logs: `INFANTRY_BEACHHEAD: event=order|captured|abandoned|made|lost|turret_ordered|zone_ordered|
  power_ordered|turret_placed|zone_placed|missed`, and every minute for every custom-city QuantBot
  house (switch on or off) `INFANTRY_BEACHHEAD_STATE` with formations held, rock tiles under its
  buildings, beachheads and the counters. Activation: `air-dev-infantry-beachhead-on`.

## Deviations

- The escort is a second infantryman, not a vehicle: vehicles on area guard would shoot the lot.
- Mission, retry times, beachheads already made and the order log are runtime memory (not saved, not
  in the spectator checkpoint), as for the front turrets; every peer rebuilds them the same way.

## Acceptance

`infantry_beachhead_probe` (real Both QuantBot, 96x48 map: base rock, separate islet with an enemy lot,
enemy rock; the Troopers stand beyond raid and chain reach): ON captures a house lot and a density-2 lot
and builds a Rocket Turret on the islet, turret ordered after the capture and before any zone, within
five game minutes; OFF, run as long as the slower ON game needed plus 30 s, sends no mission and builds
nothing there; a lot under an enemy turret and a lot on the bot's own rock are no targets; a campaign
controller never acts.
