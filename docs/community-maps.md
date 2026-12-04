# Community map review — 2026-12-04

## Decision and inclusion rule

**No new maps are bundled in this refresh.** No existing map, sidecar, rules,
content identity, save format or network protocol changes. This is not a claim
that new map content was added to a build; no map-list changelog entry is warranted.

A candidate must have **at least 30 reported starts and 10 distinct identified
humans in the last 90 days**, then pass manual content, redistribution, duplicate,
start/teams and all-AI fairness/load review. Popularity alone never authorises
bundling. The coordinator set this rule after reviewing this snapshot. One
person replaying a map does not make it popular. Doubtful/unpublished content is
held, never reconstructed from somebody's save.

## Statistics and limits

Source: [public usage report](https://dunelegacy.com/metaserver/usage.php), then
read-only aggregate queries against the same production `analytics_matches` and
`analytics_players` tables. The existing agent SSH deployment account was used;
SQLite was opened with `mode=ro`, `query_only=ON` and a read transaction. No
production files, database rows or schema were changed. No IPs, names of players,
installation keys or individual matches were copied out; only aggregates left
the server. No owner database credentials were used.

Snapshot end: **2026-12-04 12:31:03 UTC**. The 30-day cutoff is **2026-11-04
12:31:03 UTC**; the 90-day cutoff is **2026-09-05 12:31:03 UTC**. Actual retained
tracking begins September 7. There are **2,038** distinct custom/multiplayer map
names in the 30-day window and **2,932** in the 90-day window. Both top-100 lists
are recorded, including counts and identified-human counts, in
[`data/maps/community-map-review.json`](../data/maps/community-map-review.json).

- A “start” here is one stored custom/multiplayer session row with a recorded
  `started_at`, including start-only sessions and end-only reports with an inferred
  start. It is not a completed game, unique host, successful load or endorsement.
  Campaigns and the separately reported random-skirmish mode are excluded; a
  generated scenario replayed as a custom game still counts under its map label.
- Human counts are distinct installation keys, falling back to whitespace-folded,
  case-folded non-generic display names when the key is absent. Generic names do
  not identify anybody. One person on two devices/names may count twice; keyed
  and historical unkeyed identities are not retrospectively merged by this query.
  Anonymous games remain counted as starts, not invented people.
- Multiplayer counts are included in the JSON. Distinct hosts are not reliably
  recorded and are not inferred from slot zero or player names.
- The public usage API shows only 15 map names per period. The deeper read removes
  that truncation for this review. The 100th 90-day row has 27 starts, so every
  name meeting the 30-start part of the rule is present in this snapshot.
- Match analytics record map name, size and seed, **not map content/revision hashes**.
  Counts therefore aggregate names, not exact files. A matching catalogue revision
  is not proof that every reported player used it.
- `public_activity.php` records room creation/join/start lifecycle events, but its
  schema contains no map identity. It cannot rank maps. Hosting advertisements
  are not plays. The catalogue `list`/`manifest`/`blob` API and `Content.php` store
  immutable revisions but expose/store no per-map download counter; HTTP blob
  requests would count chunks/cache retries, not people or games.

## 30-day leaders

| Map | Starts | Identified humans | Status |
| --- | ---: | ---: | --- |
| 2P - 128x128 - 1v1 - Habbanya-Penny Revised | 533 | 108 | Shipped |
| 2P - 128x128 - 1v1 - Habbanya-Penny | 257 | 57 | Shipped |
| 6P - 256x256 - Alkozeltser 4 | 217 | 23 | Shipped |
| 8P - 384x384 - Colonist | 163 | 21 | Shipped |
| Civilization Wars 1v1 - 129x96 - 1 | 138 | 96 | See review |
| 2P - 128x128 - Deserted Revised | 102 | 23 | Shipped |
| 8P - 448x448 -La guerra dei ricchi | 98 | 51 | Shipped |
| 2P - 192x192 - Kleiner Lvl | 97 | 16 | Shipped |
| 4P - 448x448 - Big Border | 90 | 12 | Shipped |
| 4P - 192x192 - DuneCity | 88 | 1 | Shipped |
| 4P - 448x448 - No Mercy | 88 | 25 | Shipped |
| 2P - 128x128 - Random 1v1 Vanilla T9 307263071 | 87 | 1 | See review |
| 12P - 256x256 - Emperor of Dune | 86 | 2 | See review |
| 6P - 512x512 - Alto mapa HD | 73 | 27 | Shipped |
| 6P - 128x128 - Alkozeltser 2 | 67 | 6 | Shipped |

## Candidate verdicts

Counts below are 90-day starts / identified humans unless explicitly marked 30d.
The following verdicts were reported to the coordinator **before any bundling**.

| Candidate | Starts / humans | Verdict | Review |
| --- | ---: | --- | --- |
| SimCity, 2P 192×192 | 166 / 64 | Duplicate / older layout | All 23 latest item revisions verified. 22 have the same gameplay as shipped **City.ini**, including a byte-identical copy; the other is the old unrepaired layout on identical terrain. No second renamed City map. |
| North vs, 2P 64×64 | 46 / 14 | Duplicate | Ten latest matching items plus the North vs. South alias verified. Byte-identical or gameplay-identical to shipped **North vs. South**, credited **R. Schaller**, CC-BY-SA. |
| New Map, advertised 4P 128×128 | 42 / 2 | Reject | Latest v6 declares only two lobby slots. Player1 has four yards, 16 Devastators and a large free army; Player2 has one yard and seven small units. The other item has four declared slots but no Player4-owned yard/MCV, plus a Player1-only Palace. Both are unfinished/unequal, not four-player balanced maps. CC-BY-SA; no author supplied. |
| New Map GMD, 8P 256×256 | 28 / 1 | Hold: below rule | Latest v2, **GMD**, CC-BY-SA; eight declared starts and eight yards, no new artwork/code. Not broad popularity: only one identified human and fewer than 30 starts. Not bundled or represented as balance-tested. |
| Emperor of Dune, 12P 256×256 | 86 / 2 | Hold: private/unpublished custom map | Recorded as custom sessions under Vanilla/Tornie/Jericho and pinned variants. No built-in generator/campaign title and no catalogue item matches it. File, author, grant and actual starts cannot be reviewed. Also below the human threshold. |
| Civilization Wars 1v1, 129×96, seed 1 | 139 / 98 | Already-generated mode, not a new map | The built-in mirrored lane generator described in [Civilization Wars](civilization-wars.md); no imported community item. Other Civilization Wars labels are generated size/team/seed variants too. |
| Random 1v1 Vanilla T9 307263071 | 87 / 1 | Already-generated map, not a new community contribution | `SkirmishGenerator.cpp` writes “Random <teams> <mode> T<tech> <seed>”. Other Random labels are the same generator naming scheme; do not duplicate generated scenarios into the bundle. |
| RWRK_SCENA001 | 19 / 0 (30d) | Campaign, not a community skirmish | Existing RWRK campaign scenario; not a new standalone multiplayer map. |
| Habbanya-Penny - Revised (extra separator) | 18 / 1 (30d) | Shipped alias | Same item/revision and exact bytes as Habbanya-Penny Revised. |
| Other unpublished custom labels | See JSON and non-shipped table | Hold | No catalogue item and insufficient identified humans: New Mapmega mapa, New Map 2, Dune empror, 3vs Sadaukar, VIVIDS, New Mapmapa, New Mapmapa mega war, New Map 3, New Map (512×512), zart vilag, P3kozo II 1, Vela proba and Ralph Test. No guesses at their content or licensing. |

Download method follows [the community-mod precedent](community-mods.md):
sequential delayed requests, latest revision **per permanent item ID** rather than
highest version among unrelated same-name items, exact manifest SHA-256, then
file SHA-256 and byte length. **38 revisions / 11 unique map files** were verified.
Verified duplicate blobs were reused after hash and length checks. Downloaded code
was never executed; maps contain only `map.ini`, not executable files or third-party
artwork. The machine-readable review records every item ID, version, manifest
revision hash, file hash, size, author where supplied, grant and verdict. Rejected
and held maps were **not runtime-tested**, and no all-AI fairness claim is made.
There is no accepted new 2-player map requiring mirrored QuantBot runs this pass.

## Existing bundle identity and update candidates

All **13** entries of `data/maps/community-maps.json` still select the catalogue's
latest revision for their permanent item ID. Their shipped file hashes match the
recorded hashes. This includes all already-imported community maps, not just the
leaders. There is **no update candidate** among those 13 item lineages.

Habbanya-Penny Revised (533 starts / 108 identified humans in 30d) is item
`762816b692818d09e02e3b8cd62d6fa7`, v1, manifest
`94078e9bf10a5c32178de88fa8ec6bb51455bf9db64b44360b7fb26e52534914`.
Its catalogue and shipped `map.ini` SHA-256 is
`09b2ec302cf37b9f552b01dffbc673a2c80324c4c447616df5cd4fccbc06b7c8`.
Analytics cannot attribute the 533 starts to that exact hash; this limitation must
not be described as a confirmed player-revision match.

The review JSON contains all 13 item/revision/file identities and the per-item
latest check. SimCity's byte-identical City.ini copy is SHA-256
`1903c4adb4b0f6d164baa126fb0c6d14291685461ce9d8ffa6cd157f740d524f`;
North vs. South's is
`42af630384828ce387b044a1b68fcfe598c397d7c195dbd7834349d8603da7c5`.

## Shipped maps: 90-day benchmark priorities

Every shipped-name row in the 90-day top 100, sorted by reported starts. The
alias duplicates above are intentionally not added to these rows' counts: merging
name statistics would pretend we knew the bytes used by those sessions. Lower-count
shipped names outside the top 100 are not claimed absent or unplayed.

| Map | Starts | Identified humans |
| --- | ---: | ---: |
| 2P - 128x128 - 1v1 - Habbanya-Penny | 709 | 208 |
| 2P - 128x128 - 1v1 - Habbanya-Penny Revised | 646 | 123 |
| 6P - 256x256 - Alkozeltser 4 | 628 | 64 |
| 6P - 128x128 - 3v3 - Sihaya-Lenka | 544 | 14 |
| 8P - 384x384 - Colonist | 440 | 33 |
| 2P - 256x256 - Twin Cities | 259 | 61 |
| 8P - 448x448 -La guerra dei ricchi | 225 | 75 |
| 4P - 128x128 - Deserted | 195 | 26 |
| 2P - 128x128 - 1v1 - Tuono-Orac | 180 | 36 |
| 2P - 128x128 - 1v1 - Sihaya-Chvrches | 174 | 68 |
| 2P - 128x128 - 1v1 - Sihaya-Ferryman | 171 | 56 |
| 4P - 192x192 - DuneCity | 163 | 15 |
| 6P - 512x512 - Alto mapa HD | 161 | 46 |
| 2P - 128x128 - Deserted Revised | 152 | 30 |
| 2P - 128x128 Four Quadrants | 130 | 26 |
| 4P - 128x64 - 2v2 - Sihaya-Toto | 125 | 8 |
| 2P - 192x192 - Kleiner Lvl | 120 | 18 |
| 2P - 128x31 - 1v1 - Tuono-Restal | 116 | 28 |
| 2P - 128x128 - Habbanya Crescent | 112 | 41 |
| 3P - 128x128 - FFA - Tuono-Avon | 106 | 28 |
| 4P - 448x448 - No Mercy | 104 | 28 |
| 5P - 128x128 - All against Atreides | 100 | 20 |
| 4P - 448x448 - Big Border | 99 | 16 |
| 3P - 128x128 - FFA - Sihaya-Lunatic | 89 | 25 |
| 5P - 128x128 - Sardaukar Base | 89 | 20 |
| 6P - 128x128 - Alkozeltser 2 | 88 | 16 |
| 8P - 256x256 - Scattered War | 86 | 26 |
| 2P - 128x31 - 1v1 - Habbanya-Sammy | 85 | 28 |
| 2P - 128x128 - Sihaya Basin | 82 | 19 |
| 3P - 128x128 - FFA - Ergsun-Fwiffo | 81 | 37 |
| 8P - 256x256 - Colonists | 79 | 18 |
| 2P - 64x64 - Twin Fists | 75 | 16 |
| 6P - 128x128 - Full Wormage | 75 | 16 |
| 4P - 384x384 - new beginning | 74 | 20 |
| 2P - 64x64 - Face Off | 70 | 6 |
| 2P - 32x128 - Canyon | 68 | 21 |
| 5P - 256x256 - test | 67 | 8 |
| 2P - 51x128 - 1v1 - Tuono-Soolin | 61 | 13 |
| Alkozeltser 4 Cities | 61 | 22 |
| 6P - 512x448 - No Win | 59 | 18 |
| 2P - 64x64 - Duality | 58 | 14 |
| 3P - 128x128 - Oli5 | 56 | 8 |
| 2P - 128x31 - 1v1 - Sihaya-Lauper | 55 | 23 |
| 2P - 128x64 - 1v1 - Habbanya-Ophelia | 55 | 14 |
| 2P - 64x64 - Bottle Neck | 55 | 18 |
| 4P - 128x128 - Ergsun-Prometh | 52 | 14 |
| 5P - 128x128 - Ergsun-Sooiny | 52 | 7 |
| 2P - 128x64 - 1v1 - Sihaya-O'Donnell | 51 | 14 |
| 4P - 128x128 - FFA - Sihaya-Lunatic | 51 | 12 |
| 4P - 128x128 - The Sardaukar Outpost | 51 | 14 |
| 4P - 128x128 - Moshpit with Garbages | 50 | 12 |
| 2P - 64x64 - Broken Mountains | 48 | 5 |
| 6P - 64x64 - Fertile Basin | 48 | 8 |
| 2P - 128x64 - 1v1 - Ergun-Sahij | 47 | 12 |
| 8P - 128x128 - city seige | 46 | 13 |
| 3P - 128x128 - Wezowe Pola | 44 | 14 |
| 2P - 128x31 - 1v1 - Tuono-Servalan | 43 | 16 |
| 4P - 128x128 - Equilibrium | 43 | 27 |
| 4P - 128x128 - Habbanya-Archer | 43 | 8 |
| 4P - 128x128 - Sihaya-Bowie | 43 | 9 |
| 2P - 64x64 - Great Divide | 42 | 10 |
| 4P - 128x128 - 4 corners | 42 | 18 |
| 4P - 128x128 - Ergsun-Odenkirk | 41 | 22 |
| 2P - 64x128 - 1v1 - Sihaya-Roxy | 40 | 11 |
| 2P - 128x64 - 1v1 - Habbanya-Marlin | 39 | 14 |
| 4P - 192x192 - Metropolis | 39 | 9 |
| 2P - 32x32 - X-Factor | 38 | 18 |
| 4P - 64x64 - 3 vs 1 | 37 | 10 |
| 5P - 128x128 - Hellvetika | 37 | 3 |
| 2P - 51x128 - 1v1 - Tuono-Stannis | 36 | 9 |
| 3P - 192x192 - 3waysplit | 36 | 11 |
| 2P - 128x32 - 1v1 - Sihaya-Chicane | 35 | 8 |
| 5P - 128x128 - Kragetam | 35 | 1 |
| 6P - 128x64 - 3v3 - Habbanya-Koji | 34 | 19 |
| 3P - 64x32 - Middle Man | 33 | 14 |
| 5P - 128x128 - Fortress | 32 | 15 |
| 2P - 51x128 - 1v1 - Habbanya-Libby | 31 | 10 |
| 4P - 128x128 - Snake Pass | 31 | 9 |
| 4P - 128x128 - Spicestorm | 30 | 16 |
| 6P - 64x128 - 3v3 - Habbanya-Emilie | 30 | 13 |
| 5P - 128x128 - Fremen homebase | 29 | 2 |
| 6P - 128x128 - 3v3 - Habbanya-Bubbles | 29 | 13 |
| 4P - 192x192 - New Beginning | 28 | 10 |
| 4P - 64x64 - Vast Armies Have Arrived | 28 | 4 |
| 2P - 192x192 - City | 27 | 10 |
| 2P - 64x128 - 1v1 - Sihaya-Tatu | 27 | 7 |

## Non-shipped names in the 90-day top 100

These complete the top-100 table above. “Non-shipped name” does not mean new
content: see duplicate and generator verdicts.

| Map | Starts | Identified humans |
| --- | ---: | ---: |
| 2P - 192x192 - SimCity | 166 | 64 |
| Civilization Wars 1v1 - 129x96 - 1 | 139 | 98 |
| 2P - 128x128 - Random 1v1 Vanilla T9 307263071 | 87 | 1 |
| 12P - 256x256 - Emperor of Dune | 86 | 2 |
| 2P - 64x64 - North vs | 46 | 14 |
| 4P - 128x128 - New Map | 42 | 2 |
| 4P - 320x320 - New Mapmega mapa | 41 | 1 |
| P3kozo II 1 | 41 | 1 |
| 2P - 128x128 - New Map 2 | 40 | 1 |
| 5P - 256x256 - Random 2v3 FFA Vanilla T9 495234678 | 39 | 1 |
| Vela proba 256x256 | 38 | 1 |
| 5P - 256x256 - Random 2v3 FFA Vanilla T9 638537612 | 32 | 1 |
| Ralph Test | 30 | 1 |
| 8P - 256x256 - New Map GMD | 28 | 1 |

## Repeat the review

```sh
# Uses the existing authorised SSH agent/target; no credentials in this script.
SSH_AUTH_SOCK="$HOME/.ssh/agent-operator.sock" \
python3 scripts/review-community-maps.py \
  --ssh dunelegacy-deploy@192.81.217.88 \
  --at 2026-12-04T12:31:03+00:00 --period 90 --output /tmp/map-review

# Recompute from the saved aggregate/catalogue snapshots; downloads are explicit.
python3 scripts/review-community-maps.py \
  --usage-snapshot /tmp/map-review/statistics.json \
  --catalogue-snapshot /tmp/map-review/catalogue.json \
  --period 90 --download d7d1f58864ceef856f3ac31abb8053ac \
  --output /tmp/map-download-review
```

The default without SSH is the public top-15 report; it cannot establish the
90-day identified-human rule, so eligibility remains unknown. Output stays outside
the source tree. The script has **no bundle/install step**. After a candidate
crosses the rule, a reviewer must record its author/grant, duplicate/content/start
review, mirrored two-player QuantBot results where applicable, picker enumeration,
load and short all-AI startup before separately importing exact bytes and credits.

**Monthly automation would need only a scheduled read-only SSH run without `--at`,
a comparison of qualified item/name identities with the previous report, and a
notification for newly qualified candidates; manual review remains mandatory.**
No schedule, automatic import or website change is installed by this work.

## Compatibility and verification scope

No assets are added, so desktop/browser/mobile pickers and package contents are
unchanged. Future accepted INI maps follow the existing multiplayer/singleplayer
data directories and packaging paths, not a parallel workshop-only bundle.
The current network receive path sends the selected custom map bytes and exact
manifest/dependency in game settings: `GamePayloadRouter::storeReceivedMap`
validates the map name/size, revision manifest and matching mod revision, then calls
`Workshop::receiveMap` and `installMap`. A guest need not already own the selected
map. Matching game/protocol/rules remain required; adding a data file alone does
not change existing map hashes or require a protocol bump.

`community_map_review` is the bounded offline CTest for this script: selection
boundaries, latest-item pagination, exact verified downloads/cache reuse, corrupt
manifest/blob/cache refusal, unsafe paths/wrong identity, replay output and refusal
to write into source data. No gameplay/GUI/platform package run is represented by
those Python checks. The integrator runs the full real `build-int` configure for
the added CTest registration; this review adds no new map startup workload.
