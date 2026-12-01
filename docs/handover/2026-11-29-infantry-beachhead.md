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

## 2026-11-30: why missions are abandoned, and the crew's way (protocol 257, placeholder)

Study bh225 (b6d09edca, 8 seeds x 4 seats, one ON house against three OFF): on air-1v3, 163 of 167
missions were abandoned and 4 captured. Joining each order's crew with the garrison log:
the whole crew died on its way in 110 missions (58 pairs, 51 single soldiers, 1 with an untraced partner),
the target was garrisoned before the crew arrived in 28, an Ordos Deviator converted the crew in 14,
the zone was destroyed in 8, 2 timed out and 1 stalled. The Rocket Turret range rule (protocol 252) never
ends a mission; it only refuses build-out sites (below).

Logged since: the abandoned line gives `why` (`target_defended`, `taken_by_other`, `crew_killed`,
`crew_deviated`, `no_progress`, `released`, `zone_gone`, `allied`, `timeout`), each member's fate
(`killed`, `deviated`, `held_by_other`, `no_progress`, `refused_at_zone`, `released`, `underway`,
`none`), where the last member left the way (`x`, `y`, `left10`, `health`, `near`: visible enemy fighters
within six tiles, `sand`) and who holds the zone now; `made` says `via=order|other`. The state line
counts where the scans stopped (`crew_unfit`, `no_crew`, `zones_seen`, `off_rock`, `own_rock`,
`small_rock`, `held`, `retry`, `unreachable`, `no_side`, `turret`, `guarded`, `way_unsafe`) and the
build-out needs without a site (`no_site`), with those where the Rocket Turret range rule refused a site
every other test passed (`rt_refused`).

Local instrumented games (air-1v3, all four houses ON, seeds 9441-9447, 45 min, 28 house-games): 98
orders, 1 capture, 94 abandoned, 66 of them `crew_killed`. Crews were picked mid-fight: the first two
died 2.4 s after the order at half health with 6 and 11 enemy fighters within six tiles; killed crews
had a median 3 enemies near and 36% health when last seen, 53 tiles short of the zone.

Change (switch on only): a crew member must be at least 75% healthy and outside every observed enemy
attacker's reach (`tacticalDanger`), and its straight way to the zone must stay outside it until the
zone's six-tile guard radius; the nearest six able soldiers are tried, nearest first. Same seeds: 23
orders, 2 captures, 19 abandoned (9 `crew_killed`, 7 `target_defended`).

BigCityLife never orders: its four bases share one 27.6k-tile rock formation, so 99.7% of enemy-zone
checks are refused as `own_rock` and the rest as `small_rock` (formations under 16 tiles). Its
beachheads are made by the garrison tactics' captures on small slab formations. Making orders fire there
needs a rule for enclaves on shared rock; that is a separate design decision.

`infantry_beachhead_probe` adds `way_under_fire` (an enemy Gun Turret on the straight way, 22 tiles from
the lot: no crew for a game minute and the lot refused for its way; once it is destroyed the crew goes
and captures), `hurt_crew` (Troopers at 60%: none sent and counted unfit; healed, they go) and
`crew_killed` (a crew killed on its way: one abandoned line, `why=crew_killed`, members `killed`).
