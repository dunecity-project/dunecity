# GarrisonHoldRadius: Hold only near the enemy

Stefan, twice on 2026-11-29 (Air 233, save `hospital-20261129.dls`): "many r/i/c far behind enemy lines do not
get evacuated still".

Main's decisions:

- "The density-3 Hold applies only near the front." A density-3 zone with no enemy within HoldRadius
  (configurable, default 30 tiles) releases its troopers unharmed, as GrowRelease does. This applies only
  to zones the house built itself; captured zones stay exempt.
- "Front lots are held only if they're really near the enemy." Distance is measured to the nearest enemy
  building or visible hostile unit. A lot more than 30 tiles from both releases, and the front fill skips it.

## Rule

`GarrisonHoldRadius=30` under Force Concentration is used only with `GarrisonHold` on, so OFF is unchanged.
It is hashed only with Hold on and needs no save change. The protocol placeholder is 242.

A lot that is far from the enemy has no visible hostile unit or building within the radius of its footprint.
For a far lot the house built itself (not captured) in a pass:

- it is no front lot, so the front fill sends nobody in and soldiers on their way go back to the army;
- at density 3, its crew comes out through the ordinary release (`evacuateGarrison(false, 0)`, no damage).
  This overrides both GarrisonHold and GrowRelease's density-3 keep. The release logs
  `ZONE_GARRISON: event=hold_far_release`.

Captured lots, near lots, threatened lots and human-shared houses keep their previous rules. The distance is
measured once per lot per pass.

## Hospital save audit (headless, exact Air revision `da3e9252…`, 5 game minutes)

`tests/ai/save-house-audit.py --rear-garrisons-202 --expect-hold-far` loads the save unchanged. It logs
every garrisoned lot with its density, its distance to the nearest enemy and the release rule that keeps it.
For the old rule it reports `old_reason`. It then follows each far lot for five minutes.

At load, AI houses 1, 4, 5 and 7 (Hold, GrowRelease and the front tactic all active) held 441 lots and
956 men:

| Lots | Men | Rule keeping them (old) | Nearest enemy | New rule |
|---:|---:|---|---|---|
| 42 | 63 | GrowRelease contact (density 1–2) | ≤ 12 tiles | unchanged |
| 19 | 38 | armed enemy within 11 (density 3) | ≤ 12 | unchanged |
| 169 | 361 | density-3 keep, rear | 13–30 | held |
| 115 | 237 | density-3 keep, rear | 31–94 | released |
| 60 | 154 | front lot (density 3) | ≤ 30 | held |
| 36 | 103 | front lot (density 3) | 32–94 | released |

No lot below density 3 was held without an enemy within 12 tiles.

With the rule (test commit `ea9e6d78`, same production code as the handed commit), all 151 far lots
(115 + 36) released on the first AI pass, within 0.8 s, with 340 men. Over the five minutes there were
176 far releases (390 men, 0 hurt, 0 killed) and `far3_unreleased=0`. Two lots were refilled and released
again (one five times) as a nearby enemy unit moved across the 30-tile line. No hysteresis was added,
because it would need a saved clock.

Without the front rule (test commit `0eede978`), the 115 rear lots released. 16 lots that the front fill
refilled were released again, 178 times in total.

## Native tests (`garrison_hold_probe`, `front_line_garrison_probe`)

`hold_radius_on`/`hold_radius_off` replace `far_density3_kept`, whose distant density-3 crews Hold used to
keep for five minutes. GrowRelease is on in both cases.

- ON: two own far lots (one at 10% HP) release within 60 s (46 cycles), every original unharmed on the
  map. Two lots 21.5–25.2 tiles from a stopped, unarmed enemy MCV keep their crews for 305 s at 10% HP and
  1 HP. A far captured density-3 lot keeps both men (Hold guard).
- OFF: GrowRelease keeps every own density-3 crew; the captured lot releases to one.

`hold_radius_front_on`/`hold_radius_front_off`: a visible enemy Windtrap makes four own density-3 lots
front lots, one full and one empty within 30 tiles, one full and one empty beyond 30. Six free Troopers
are waiting.

- ON: the far full lot releases within 60 s and nobody is ordered into either far lot. The near full lot
  is held and the near empty lot is filled.
- OFF: both empty lots are filled and both full lots keep their crews.

`config_surface` checks radius 30 in code and in the shipped INI, the save/load round trip, and that the
hash ignores the radius with Hold OFF.

`quiet_on`, `grow_hold_quiet` and `inactive_guard_retry` keep their expectations. Each now has a stopped,
unarmed enemy MCV within 30 tiles of its density-3 lot (beyond 12 of every lot), so Hold still applies.
`front_line_garrison_probe` is unchanged.

## Not verified

- Playtest on the Air.
- Battle outcomes ON vs OFF. The front-follow gain (+0.133 on the Air map) was not re-measured with far
  front lots excluded.
- Hysteresis for lots on the 30-tile line.
