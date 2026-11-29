# Wounded Infantry Seek Hospital (2026-11-29, protocol 198)

Stefan, 2026-11-29: "we also need badly wounded infantry to request pickup or walk to get repaired".

## Rule

Match rule **Wounded infantry seek hospital** (Game Rules, city games only; hidden in vanilla). It is on for new
Dune City setups. INI key `Wounded Infantry Seek Hospital`, bit 3 of the MOD19 settings byte, set when on. Every
older stream (saves, replays, peers before 198) lacks the bit and plays the rule off. No save layout change.

Every kHospitalRecheckCycles (32), for every house, human and AI, an infantry unit goes to its own nearest Hospital
with a free bed when all of these hold:

- it can be healed (not a Saboteur, not deviated);
- it is below 40% health (`kHospitalSeekHealthPercent`);
- it is not garrisoned or carried;
- it has no explicit order: no forced move or attack, not Hold or Capture, no queued orders, no Carryall request
  or booked carrier;
- no armed enemy has had it in reach for `kHospitalQuietCycles` (500 cycles, about 8 s). The clock restarts at
  any contact or order.

6 or more tiles away it asks for a Carryall (the existing Hospital Care pickup); otherwise it walks. When healed it
**stays beside the Hospital**, in its previous attack mode. It does not walk back. The trip's forced move already
made the bed its guard point, so this needs no new saved state.

If no own Hospital has a free bed (claims include soldiers still on their way), nothing is ordered. The quiet
clock is kept, so the soldier goes at the first recheck after a bed frees.

Interplay:
- A QuantBot house with `HospitalInfantry` on keeps its own rule (60%, same quiet time).
- With the seek rule on, the older engine rule (a human house below half health, only with a Carryall, sent at
  once) is replaced by this one. With the seek rule off it applies as before.
- A QuantBot reserves a soldier on any Hospital trip while either rule is on, so it does not take it back.
- `scripts/air-dev-install.sh` no longer forces `HospitalInfantry` on, so turning this rule off in Game Rules is
  not bypassed on the Air.

## Acceptance

`hospital_care_probe` case `seek` (garrisons on, as Stefan plays). Every earlier case runs with the rule off
because they test Hospital Care's own rules.

Job 20261129T112303-seek-v2-7ca596, cycles from placement:

| Check | Result |
|---|---|
| Human Soldier at 30%, 3 tiles away, walks and heals | sent 513, healed 1485, then stays |
| Human Soldier at 30%, 18 tiles away, flown by the Carryall | sent 513, healed 1089 |
| AI house's Soldier at 30% goes to its own Hospital | sent 513, healed 1065 |
| Soldier at 50% never moves | still in place after 2485 |
| Every bed claimed: no trip or order, then the first free bed | 6541 cycles idle, sent 16 cycles after a bed freed |
| Rule off: stays | still in place after 3000 |

Settings: `CoopGameSettingsTestCase` "Wounded Infantry Seek Hospital ..." covers the hash, the bit, the round
trip, and released or older streams playing it off.
