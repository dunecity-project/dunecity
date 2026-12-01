# Required AI Silo recovery — 2026-11-29

Stefan, playing a shared house on the Air (build 202/203): "the ai needs to build silos when it is
at capacity. it doesn't seem to - i manually built them". Main asked for a game rule, not a switch:
with income flowing, earned storage at 80% of capacity queues a Silo ahead of pacing holds, and the
AI keeps doing so until storage is below 60%.

Protocol 226, SAVEGAMEVERSION 9920 (a one-byte QuantBot tail after the PlaneSpam window).

## Cause

Before this change, a full bank was relieved only by optional rules:
- `StorageCapacity` (default on) bought storage only when the forecast receipts over the Silo's
  lead time exceeded the free space, after subtracting active production spending. A house that
  spends roughly what it earns can sit near capacity and never qualify.
- With `StorageCapacity` off, the rule waited for the production core (Heavy Factory and city
  core infrastructure).
- Any pending vault, even one too small to help, blocked another order.

Stefan's save (`stefan-saves/infantry-20261129.dls`, SHA-256 `0132b1a6…d602a4`) shows house 3
shared by the human and a qBotBrutal partner with role Both. The partner was building. At the
moment of the save the store was only 27% full (52,115 of 190,080), so the save does not capture
the full-bank episode. The cause above is the code path, not a replay of his game.

## Rule

- `QuantBot::planStorageRecovery` runs every build pass, right after the income forecast.
  `storageOverflowRecovery` turns on when earned credits (refined spice plus city tax; starting
  cash is exempt) reach 80% of capacity and spice or tax income is forecast. It turns off below
  60%, at zero capacity, or at the absolute credit ceiling.
- While the latch is on, `storageExpansionItem` orders a Silo if all of these hold:
  - no Silo is already pending in any yard;
  - the bank is still at or above 60% of the capacity already on order (a pending refinery that
    restores the headroom is waited for; one too small to help is not);
  - the Silo is buildable, affordable and has a safe site.
- `buildProducer` queues that founded Silo before tech savings, `reserveBuilderCash`, yard
  upgrades and capital or pacing holds. Holds bypassed:
  - EconomyFirst
  - CityCapitalPacing
  - VanillaBoom
  - CampaignHelperBeeline
  - the infantry-squad reserve (spending emergency)
  - the city population cap (`cityAdmitsStructure`)
- If no Silo can be ordered (locked at tech 1, unaffordable, or no site), the ordinary rules keep
  their other vaults, such as a tech-1 refinery.
- Campaign opponents get the rule too (Stefan, 2026-11-29, asked "Should campaign enemies get the
  silo rule?": "yes"). Their authored difficulty storage (`siloFillPercent`) still applies otherwise.
  Originally (protocol 226) campaign opponents were excluded.
- The latch is saved, restored and mixed into the house digest. Older saves load unlatched and
  consume no byte.

## Native evidence

New CTests: `quantbot_silo_recovery_{vanilla,dunecity}` (campaign, Easy partner) and
`quantbot_silo_recovery_custom_{vanilla,dunecity}` (Habbanya-Penny, Brutal partner). Every
measured house is shared by a HumanPlayer and a QuantBot, as in Stefan's game.

| Check | Observation (all four tests) |
|---|---|
| 70% start does not latch; 90% latches and orders one Silo | pass |
| 60–80% band continues after latching (one Silo); below 60% clears; 70% from clear stays off | pass |
| StorageCapacity off, EconomyFirst A (Air dev switch), CityCapitalPacing 1/0 arms each order a Silo | 4/4 arms |
| Two yards order one recovery Silo between them | 1 order |
| Real updates from 90%: latched and ordered on the first pass, Silo placed by the AI | placed 800–2,163 cycles after the start (bound 15,000 cycles = 4 game minutes) |
| Capacity rise / full 700 harvester load banked | 1,005→11,005 (vanilla), 3,005→13,005 (Dune City); 700 of 700 banked |
| Save: latch restored from a current stream; a 9919 stream reads none; digest changes with the latch | pass |

Changed expectations (in Stefan's words above, never loosened):
- `opening-economy-probe.inc`: StorageCapacity=false at 99.99% with a missing production core now
  requires the Silo (previously it required none).
- `opening-economy-probe.inc`: a queued refinery that leaves the bank above 60% no longer holds
  the Silo back.
- Added `opening-economy-probe.inc` cases:
  - a pending bay that does restore the headroom still blocks a duplicate;
  - a nearly empty bank clears the latch;
  - the optional rule's pending-bay accounting below 80% is unchanged.
- `no-spice-city-probe.inc`: the StorageCapacity controls start unlatched. A new storage-off arm
  with city tax flowing requires the Silo.

Targeted green: test commit `6f6edd7c41d3a64d11f501fd78951314d48d56a6` (parent `95209690b`,
protocol 226, save 9920). Job `20261129T154250-silo-recovery-226-ad07b2` passed 19/19 on aws. It
includes the four silo probes, plus:
- `quantbot_opening-economy_{vanilla,dunecity,Dune2R}` and `quantbot_no_spice_city`;
- `house_credit_storage_*` and `quantbot_mcv_deployment`;
- `garrison_hold_probe`, `plane_spam_probe` (save 9920, PlaneSpam block still 28 bytes) and
  `save_roundtrip_probe`;
- `quantbot_strategy` (save-tail guard), `quantbot_campaign_pacing` and `dunelegacy_tests`.

`plane-spam-probe.inc` now measures the PlaneSpam block as the tails after 9917 minus the tails
after 9918, so a newer tail does not change its 28-byte check.

## Not verified

- No replay of Stefan's actual full-bank episode; his save is 27% full.
- No whole-suite or AWS qualification.
- No multiplayer desync run.
- No measurement of balance impact on AI-vs-AI win rates.

## Campaign opponents (follow-up, 2026-11-29)

Stefan, asked "Should campaign enemies get the silo rule?": "yes". `planStorageRecovery` no longer
skips `isCampaignEnemy`. `silo-recovery-probe.inc` now also measures the campaign opponent QuantBot
in the two campaign tests:
- vanilla: from 90% the opponent's own game latches, orders and places a Silo; capacity rises by one
  Silo. The test requires a free Silo site here, so this path is always exercised.
- Dune City campaign: the opponent latches, but its authored base has no free Silo footprint (its
  telemetry reports `base_free_footprints=1`, `base_production_room_blocked=1`), so no order is
  possible; the test requires the latch and logs `SILO_RECOVERY_CAMPAIGN_NO_SITE`.
- Custom games have no campaign opponent; the test requires that.
