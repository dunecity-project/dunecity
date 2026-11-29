# City planes launch at once; QuantBot PlaneSpam (2026-11-29)

Stefan, 2026-11-29: "revert planes so that they take no build time so you can spam them when you have
excess money. see stale save on mba. the ai cant break the gridlock. the mass assaults will help but also
mass airplanes will too".

## What changed

- **City Plane Build Time retired** (protocol 202, save 9913). The build time came from experiment
  `6c85576dd` and became the default-on match rule in `15e4a5ece` (protocol 137, save 9899): a bought
  plane was paid at the order and launched 3,600 cycles (57.6 s) later, one at a time per Airport
  (Stefan then: "make buying planes take time ... so the ai will want more airports to increase its build
  rate"). Now "Buy airplane 1500" launches the plane in the cycle it is paid. The free plane per Airport
  (5-minute timer, City Plane Free Per Airport) and the ten-in-the-air cap are unchanged.
- The option, its INI key ("City Plane Build Time", removed from the settings file on save) and the
  panel's build bar are gone. Protocol-137 option bit 2 is written clear and read only: a 9899-9912 save
  played under the rule launches each Airport's pending paid build when it loads
  (`Airport::launchLegacyBuild`, log `CITY_PLANE_LEGACY_BUILD_LAUNCHED`). Older saves are unaffected.
- ExtraAirports is back to the free-plane rule only: the "rich house up to 8 Airports / production lines"
  arm existed only for the build time (approved by Main, 2026-11-29).
- **QuantBot `PlaneSpam`** (default 0; on in the Air copy via `DEV_SWITCHES`). Each buy pass, if
  - excess money: cash minus a plane's 1,500 is at least twice the AI's spending reserve (the existing
    city-airplane reserve: the largest of its economy, strategic, civic and city working reserves, plus the
    3,000 cash floor), and
  - the army is held: military value at its limit (capped), or every own Barracks, WOR, Light, Heavy and
    High-Tech Factory busy or upgrading (stalled),
  the house keeps buying planes until ten are in the air or the excess is spent. The planes fly the
  existing City Plane Bombing Runs (each leg crosses an enemy building). Log: `CITY_PLANE_SPAM`.
- **PlaneSpam waits for the economy** (protocol 218, save 9918). In Stefan's finished game (Alkozeltser
  4 Cities, six Brutal AIs, Air 209) every AI fired PlaneSpam in its first seconds and spent its starting
  cash on planes, then had 1-9k for the build-up while the human's tax economy compounded and won (Main:
  "Starting cash isn't 'excess'"). Now PlaneSpam also needs
  - ten minutes of game time;
  - the city built out: no zone kind the AI's growth target still admits (zone cap and population
    ceiling, `cityAdmitsStructure`) has a legal site (`findPlaceLocation`); and
  - budget: in the current ten-minute window, every plane the house paid for counted, the spend stays
    within 30% of its income (spice harvested plus city tax received, both saved House statistics; the
    last window's, or this window's so far if more). The window is a QuantBot save tail; an older save
    starts it at cycle 0, so its first roll takes the average ten minutes of everything earned so far.
  `CITY_PLANE_SPAM_HELD` (one line a minute per house) names the gate that held a house that had
  excess money and a held army: `opening`, `budget` or `city`. The one-plane-a-pass rule on the planes'
  record is unchanged and also buys with PlaneSpam off.
- **Heaps of money wait too** (protocol 224, no save change; a game rule, no switch). The AI's other
  one-plane-a-pass rule, 30,000 or more beyond its reserve, used to buy from cycle 25 with starting cash.
  It now needs the same ten minutes and built-out city as PlaneSpam, with PlaneSpam on or off (Main,
  2026-11-29: "gate the 'heaps of money' rule ... so starting cash never goes to planes").
- **Abundant money is not held** (protocol 239, no save change). Stefan's Metropolis save
  (`noplaneswarm-20261129.dls`, Air 09e92e4dc): AIs with 600,000-850,000 credits waited for planes; after
  the ten-minute mark some were held by the built-out city or the 30% budget. Now a house with at least
  five times its reserve (`CityAircraft::planeMoneyAbundant`) is held by neither, for PlaneSpam and
  heaps of money alike (Main, 2026-11-29: "an AI with credits >= 5x its reserve after the 10-minute mark
  must not wait more than about 1 minute for planes"). The ten-minute opening, PlaneSpam's excess rule
  and its held army still apply.

## Tests

| Requirement | Test |
| --- | --- |
| Paid plane launches in the cycle it is paid; next sale at once | `city_plane_effect` (`checkPaidLaunch`) |
| Legacy 9899-9912 pending build launches on load; 9913 does not | `city_plane_effect` (`checkPaidLaunch`) |
| Free-plane timer and cap unchanged | `city_plane_effect` (existing free/cap checks) |
| Cap respected under PlaneSpam; ON buys with excess, OFF and poor do not | `plane_spam_probe` |
| A fresh start buys no plane at all in its first ten minutes (25,000 and 100,000, PlaneSpam on; 100,000 off); at ten minutes it spams (on) or heaps of money buy one (off) | `plane_spam_probe` (`opening`) |
| No plane, by PlaneSpam or heaps of money, while the city still has a zone site (14,000: excess, under five reserves); blocked sites allow them | `plane_spam_probe` (`zoneSites`, arms) |
| Abundant money (100,000) spams to ten with open zone sites and no budget | `plane_spam_probe` (`zoneSites`) |
| Spend capped at 30% of the window's income (3,000 of 10,000 from 14,000: two planes); abundant 100,000 not held by 30% of 20,000 | `plane_spam_probe` (`budget`, `abundant-budget` arms) |
| Abundance at five reserves | `dunelegacy_tests` (CityAircraftPolicy) |
| Window saved and restored; a 9917 QuantBot stream reads none | `plane_spam_probe` (`saveRoundTrip`) |
| Opening clock, window roll, budget, legacy average | `dunelegacy_tests` (CityAircraftPolicy) |
| Option bit 2 retired, hash and re-save equal | `dunelegacy_tests` (CoopGameSettings) |
| Excess rule | `dunelegacy_tests` (CityAircraftPolicy) |

Stefan's stale save (`stale-20261129.dls`, save 9911, never committed) runs through
`tests/ai/plane-spam-save.py --game-options <frozen options> --minutes 6` (OFF, ON, ON repeat, six
minutes after the load). Its Air mod revision `95bbf1b9` is archived under
`tests/saves/data/workshop/revisions`. The script asserts ON buys planes with PlaneSpam within three
minutes and OFF never does, and reports buildings destroyed by planes and buildings lost, ON against OFF.

## Not verified

- The save study numbers are reported separately to Main.
- The study game-options files `tests/ai/game-options/city-plane-13{6,7}.ini` and `city-plane-crash-*.ini`
  still carry the now-ignored "City Plane Build Time" key; they are frozen inputs and were left alone.
