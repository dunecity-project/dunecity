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
It is hashed only with Hold on and needs no save change. The protocol placeholder is 242 (243 for the
hysteresis below).

A lot that is far from the enemy has no visible hostile unit or building within the radius of its footprint.
For a far lot the house built itself (not captured) in a pass:

- it is no front lot, so the front fill sends nobody in and soldiers on their way go back to the army;
- at density 3, its crew comes out through the ordinary release (`evacuateGarrison(false, 0)`, no damage).
  This overrides both GarrisonHold and GrowRelease's density-3 keep. The release logs
  `ZONE_GARRISON: event=hold_far_release`.

Captured lots, near lots, threatened lots and human-shared houses keep their previous rules. The distance is
measured once per lot per pass.

Hysteresis (Main, after the audit below: "release when nothing is within 30 tiles (as now), but the front
fill / re-garrison of that lot only resumes when an enemy is within 25 tiles"): an empty own lot nobody is
walking into is no front lot until an enemy building or visible hostile unit is within
`GarrisonHoldRadius - 5` tiles. A manned lot between 25 and 30 tiles stays held. This needs no saved state.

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
again (one five times) as a nearby enemy unit moved across the 30-tile line.

With the hysteresis (test commit `eec86e45`, job `20261129T174325-HR-hospital-audit4-da105c`, base 414779718)
all 151 far lots again released on the first AI pass (340 men). Over the five minutes there were 195 far
releases at 182 lots (414 men, 0 hurt, 0 killed): 170 lots released once, 11 twice and one three times.
The entries between them were 42 front, 5 defend and 2 reinforce orders (front entries only after an enemy
came within 25 tiles); the second release came 54-218 s after the first, except one lot released again after
6.4 s. The base moved between the two audits, so the games are not move-for-move comparable.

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

`grow_contact` gets a stopped, unarmed enemy MCV 17 tiles from its resting density-2 front lot (beyond 12 of
every lot): its Windtrap is 28.5 tiles away, so without it the hysteresis would take the empty lot off the front
and there would be no front refill for GrowRelease to suppress. With the MCV, its crew stands at the door and
is ordered back and enters within one step on armed contact. The probe now counts that entry as the order, and
the runner requires a native `grow_return` order between each contact and its observed return.

`hold_radius_flipflop`: a visible enemy Windtrap 47 tiles away makes a full own density-3 lot a front lot,
with six free Troopers waiting. An enemy MCV stands 33, 27, 33, 27, 33 and 27 tiles away for 12 s each,
then 22 tiles. The lot releases exactly once, unharmed, nobody is ordered in while the enemy is 27 tiles
away, and the front fill mans it again once the enemy is 22 tiles away.

## Front-follow recheck on the Air map (Main: "Report whether the +0.133 gain holds")

The study188 front contrast was replayed at base a63e2d79a (HoldRadius and hysteresis in), priority 10: Air
1v3, 90 game minutes, seeds 9441-9464 x four seat rotations, 96 games, no errors. The candidate seat
`garrison-grow-hold-air-on` (front follow) played three `garrison-front-air-off` seats. The study188 private
chooser (`[Play Style] ZoneFrontGarrison=0` vetoes the front planner) is carried only in private commit
c885a9e3; current code has no front-OFF switch while Garrisoning and Capturing is on. In the jobs
`20261129T184630-HR-front2-air-aws-7f0bb7`, `…184637-HR-front2-air-aws-mel2-f7bc59` and
`…184646-HR-front2-air-aws-mel4-204977`, only the candidate house logged front orders. The run was
scored as study188: match_score per game, candidate minus the mean of the controls, then the mean of the
per-seed means, with a 10,000-draw bootstrap.

| Run | Candidate | Control | Difference | 95% CI |
|---|---:|---:|---:|---:|
| study188 (frozen 188) | -0.090 | -0.223 | +0.133 | [+0.046, +0.219] |
| a63e2d79a + HoldRadius | -0.110 | -0.155 | +0.045 | [-0.064, +0.155] |

The gain does not hold clearly: the estimate is a third of before, and its interval includes 0.
Eliminations rose (candidate 35/96, controls 106/288; study188 14/96 and 68/288). The base moved by 55
protocol versions, so this does not separate HoldRadius from everything else that changed. A first
attempt with the 188 styles alone (`d5896a5a`) played four identical seats and was discarded.

## Not verified

- Playtest on the Air.
- Front follow with HoldRadius against front follow without it on the same base.
- Lots whose nearest enemy stays between 25 and 30 tiles are no longer refilled once empty.
