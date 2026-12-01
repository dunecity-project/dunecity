# AiSteadyResearch: AI research at tech 6 (2026-11-30)

Stefan, 2026-11-30, save techbroke-20261130: "tech research is broken. i started at level 6 and no house is
researching".

## Why

Two QuantBot gates held the Research Lab and every study (`economyReadyForCapital`):

- Fighting at the base. In a four-way city war an enemy is shooting one of each house's buildings or
  harvesters in almost every build pass (`defendingEconomy`), and that vetoed the Lab and studies.
- Income. The economy counted as ready only with spice or tax income and full base power. On his tech-6
  Metropolis start the houses had about 1M credits but no spice and no tax for 15 minutes (their lots were
  unpowered), so they never built a Lab.

The engine and the human Research button were fine.

## Change (switch `AiSteadyResearch`, default 0, on in the Air dev switches)

In a Custom game with the Research Lab rule, a house below tech 9:

- treats research as required technology; `CityResearchOrder` and `CityCapitalPacing` never hold it;
- is not vetoed by fighting at its base;
- counts as economy-ready when cash covers the Lab still to be built, the next study and the research reserve
  (`max(300, city working reserve)`), with or without income (Main's decision);
- needs power only for the Lab itself: `buildResearchLab` builds a windtrap first when the Lab would be short;
  the base's overall power no longer blocks research, and a study draws none;
- with Technology Installments, starts a study as soon as it owns an active Lab, with nothing up front.

Off: orders unchanged. Protocol 256, no save change.

## Acceptance

| Check | OFF | ON |
|---|---|---|
| `quantbot_research_lab_tech6`: tax-only tech-6 city, a soldier shooting a windtrap on every build pass | no Lab, no study in 8 min | Lab after 24 s, study started under fire with 0 paid, tech 7 |
| Same match, human presses Research on its own Lab | tech 7 | tech 7 |
| `quantbot_research_lab_tech6_no_income_vanilla`: 500000 credits, no spice, no windtrap | never ready, no study in 5 min | windtrap, then Lab, study at 36 s |
| `quantbot_research_lab_tech6_no_income_dunecity`: same with empty unpowered lots (Lab power short) | not ready at start; study at 135 s once its city paid tax | ready at start from cash; 2 windtraps, then Lab, study at 71 s |
| Fresh tech-6 Metropolis, Stefan's options and seed, 4 brutal AIs, 15 min | 1 study started (Rebels, 46 s), its Lab destroyed, none finished | all 4 houses started studies within 28 s; Atreides and Ordos reached tech 7 and started 7→8 |
| His save, 10 min after load (switch forced on by play style for this run only) | 0 studies | Atreides, Ordos, Rebels started 6→7 within 2 s, all reached tech 7 and started 7→8; Harkonnen rebuilt its Lab and started 7→8 twice, losing the Lab both times |

Targeted set at test commit c48a93b6e (on a12c11dd7), job `20261130T022718-aisteady-d2431e`, 17/17 passed on
aws: `research_lab_probe`, `quantbot_research_lab_*` (vanilla/dunecity × 4 difficulties, crime policy, the three
tech-6 tests), `quantbot_air-defense_{vanilla,dunecity,Dune2R}`, `genome_registry_contract`.
`scripts/tests/test_air_dev_install.py` 14/14 locally.

The fresh-start and save runs used a local build of the same change (tests/ai/run-campaign-balance.py with a
diagnostic per-minute research sampler, never committed). His save's frozen mod revision 87ad8bd9 keeps the
switch off, so his existing game is unchanged even on the Air dev build; new games get it.

## Not verified

- Human-visible play on the Air.
- Whether houses keep their Labs: in both his save and the fresh start, Labs are destroyed in the war and
  some studies are cancelled with them.
- With the default Tuned unit mix, `CityResearchOrder=2` never sees planned units and stops research from
  tech 6 on spice maps. AiSteadyResearch skips that rule; it is not fixed on its own.
