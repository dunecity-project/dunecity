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

## Tests

| Requirement | Test |
| --- | --- |
| Paid plane launches in the cycle it is paid; next sale at once | `city_plane_effect` (`checkPaidLaunch`) |
| Legacy 9899-9912 pending build launches on load; 9913 does not | `city_plane_effect` (`checkPaidLaunch`) |
| Free-plane timer and cap unchanged | `city_plane_effect` (existing free/cap checks) |
| Cap respected under PlaneSpam; ON buys with excess, OFF and poor do not | `plane_spam_probe` |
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
