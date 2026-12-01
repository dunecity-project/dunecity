# Wounded Infantry Seek Hospital (2026-11-29, protocol 198)

Stefan, 2026-11-29: "we also need badly wounded infantry to request pickup or walk to get repaired".

## Rule

Match rule **Wounded infantry seek hospital** (Game Rules, city games only; hidden in vanilla). It is on for new
Dune City setups. INI key `Wounded Infantry Seek Hospital`, bit 3 of the MOD19 settings byte, set when on. Every
older stream (saves, replays, peers before 198) lacks the bit and plays the rule off. No save layout change.

Every kHospitalRecheckCycles (32), for every house, human and AI, an infantry unit goes to its own nearest Hospital
with a free bed when all of these hold:

- it can be healed (not a Saboteur, not deviated);
- it is below half health, a yellow or red health bar (`kHospitalSeekHealthPercent`, 50; it was 40% until
  protocol 241, see below);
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

## Below half health (protocol 241)

Stefan, 2026-11-29, from a save on the MacBook Air (`hospital-20261129.dls`, an all-QuantBot Brutal Metropolis
game at minute 34): "the infantry are not getting healed". Hospital Care and the seek rule were both on, and the
134 Hospitals had free beds, with no patients. Of the 309 wounded infantry, only 11 were below 40%. 208 were at
40–49%, idle on Area Guard, out of contact, mostly 5–30 tiles from their own Hospital. 192 of those were
Troopers at 22 of 45 HP. A collapsing garrison does 50% damage (`garrisonCollapseDamagePercent`), which leaves a
full Trooper at 22/45 (48.9%). The Air log for that game counts 4358 soldiers ejected by collapse. With 40%, none
of them were ever sent: after 10 more minutes of play, 174 of the 208 were still at the same health. Sent by hand
(Repair), 226 of 226 got a trip and 207 healed. So healing itself, at 1 HP per 4 cycles with a rising Healed
count, was working.

The rule now sends infantry below half health. That is the engine's badly-damaged mark (yellow health bar), and
the mark the automatic rule and the Repair Yard rule use. A Soldier at exactly 10/20 still stays. This applies to
every game with the rule on, including saved games. Simulation change only; no save layout change.

- `hospital_care_probe` case `seek_collapse`: a full Trooper of the human house and one of an AI house each come
  out of their own collapsing garrison at 22/45. Each is sent to its own Hospital at the first recheck after the
  quiet time and heals to full, and the Hospital's Healed count rises. With 40% this case fails: never sent.
- `tests/ai/hospital-save-audit.py` replays Stefan's save headlessly. You supply the save as
  `[Hospital Save]` in a game-options file; the save is never committed. Arms: natural play, an explicit Repair
  order for every wounded soldier, a walk-in onto the Hospital, and a move onto it. Its pinned mod revision
  `da3e9252…` is archived under `tests/saves/data/workshop/revisions/`.

## Own house only

Stefan, 2026-11-29: "[h]ealing should only be done of infantry in hospitals owned by the same house as the
infantry". This holds unconditionally, with no switch. Every route to a Hospital, and the heal itself, takes only
the soldier's own house's Hospitals (`usableZone`: `zone->getOwner() == owner`, house not team). That covers the
seek rule, the automatic and QuantBot rules, the Repair order, a move onto a Hospital, and a right-click or Capture
click on it. An ally's Hospital is refused like an enemy's. A Hospital that changes hands ends the old owner's trips
to it (`hospital_lost`) and heals the new owner's men. `hospital_care_probe` case `own_house` covers the ally, and a
Hospital captured from outside; case `garrisons_on` covers the enemy.
