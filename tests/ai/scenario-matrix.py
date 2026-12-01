#!/usr/bin/env python3
"""AI scenario matrix (docs/ai-scenario-matrix.md): many kinds of game, one driver, one table.

Every game is a real match played headless to its end by the balance probe (run-campaign-balance.py
--scenario, tests/ai/scenario-match.inc). Categories:

  skirmish  Random Skirmish multiplayer maps, 2-8 houses, free-for-all and teams, starting bases
            MCV only / small / medium / fortress, starting armies none / small / large, vanilla and
            DuneCity, QuantBot difficulties mixed with the AI Player.
  cy        Random Skirmish Construction Yard only starts (each MCV deployed before the first cycle,
            no army, the menu's default 3,000 credits), vanilla and DuneCity.
  aaa       5P - 128x128 - All against Atreides: Stefan's vanilla setup (Atreides QuantBot Brutal
            against four AI Player Hard, his Game Options, the quantbot_all_against_atreides seeds),
            the same in the DuneCity mod, and the reverse sanity check (Atreides QuantBot Medium
            against four QuantBot Hard must lose).
  campaign  Vanilla: all 22 authored missions for Atreides, Harkonnen and Ordos, one fixed
            seed each; an idle human with Brutal QuantBot support against QuantBot enemies
            at --enemy-difficulty (default Easy), with native mission victory including quotas.
            --campaign-mode single exercises Single mission; default full uses Full campaign.
  ladder    QuantBot against QuantBot 1v1, every adjacent pair (Brutal v Hard, Hard v Medium, Medium v
            Easy) plus Brutal v Medium and Hard v Easy. Decided on long games: Random Skirmish 128x128
            and 160x160, vanilla and DuneCity, medium bases, 75/90 minutes; the short maps (96x96,
            Habbanya-Penny, a CY start) are reported. Full tier: every seed twice, the houses swapped
            (the same starts), so neither the house nor the start decides: the stronger must win.
  mp        The most-played bundled multiplayer maps (dunelegacy.com usage statistics, 2026-10-18)
            1v1, 2v2 and 3v3: QuantBot Hard teams against QuantBot Hard teams, and against AI
            Player Hard teams (which they must beat).

Tiers: --tier smoke (one fast representative per category with pass/fail checks, plus a replay
of one game that must reproduce its final state digest; ctest scenario_matrix_smoke) or --tier full
(the whole matrix, enough games per cell for intervals). --shard K/N plays every N-th game, so a
full run splits across machines; --report reads one or more results directories and prints the
summary table. Games already in games.csv are skipped; each game's run directory is deleted as
soon as its rows are written. Smoke timeouts retain their engine log in timeout-*.log;
--attack-events keeps raw engine logs under diagnostics/; --keep-telemetry additionally retains
the complete events.jsonl. --cases filters game IDs. The vanilla campaign gate plays the way the
game is played: an idle human seat with the Brutal QuantBot as its AI support, which therefore has
to carry the whole campaign (IDs end #human-partner, win expectation unchanged).
--campaign-ai-only is the diagnostic without the human seat. Enemy tier and campaign mode
have distinct IDs, so historical CampaignAIPlayer games cannot stand in for this gate. Scores use
tests/ai/match_score.py placement scores.
"""
import argparse
import configparser
import csv
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import threading
import time
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
sys.path.insert(0, str(root / 'tests/ai'))
from probe_profile import finish_game, headless_asset_arguments, probe_binary, remove_tree, require_free_space, scratch_dir  # noqa: E402
import match_score  # noqa: E402
import genome_qualification  # noqa: E402
from fleet_observer import FLEET_VALUES, REFINERY_VALUES, fleet_observations  # noqa: E402

MP = root / 'data/maps/multiplayer'
AAA_MAP = root / 'data/maps/singleplayer/5P - 128x128 - All against Atreides.ini'
AAA_OPTIONS = root / 'tests/ai/all-against-atreides-options.ini'
AAA_DUNE2R_OPTIONS = root / 'tests/ai/all-against-atreides-dune2r-options.ini'
# The mandatory six seeds, followed by Stefan's 2026-11-04 saved regression.
AAA_SEEDS = (1756374161, 906213928, 41562270, 1841712204, 1430976924, 1804669015, 1702260251)
HOUSE_NUMBERS = {'harkonnen': 0, 'atreides': 1, 'ordos': 2, 'fremen': 3, 'sardaukar': 4, 'mercenary': 5,
                 'neutral': 6, 'rebels': 7}
# Houses for N players, in this order (the 7th and 8th custom-game houses last).
HOUSES = ('harkonnen', 'atreides', 'ordos', 'sardaukar', 'fremen', 'mercenary', 'rebels', 'neutral')
CLASSES = {'QX': 'qBotEasiest', 'QE': 'qBotEasy', 'QM': 'qBotMedium', 'QH': 'qBotHard', 'QB': 'qBotBrutal',
           'AE': 'AIPlayerEasy', 'AM': 'AIPlayerMedium', 'AH': 'AIPlayerHard',
           'CA': 'CampaignAIPlayer'}
QUANTBOT_ORDER = ('QB', 'QH', 'QM', 'QE')
DIFFICULTY = {'QX': 'easiest', 'QE': 'easy', 'QM': 'medium', 'QH': 'hard', 'QB': 'brutal'}
QUANTBOT_CODE = {name: code for code, name in DIFFICULTY.items()}
CATEGORIES = ('skirmish', 'cy', 'aaa', 'campaign', 'citycampaign', 'ladder', 'mp', 'team', 'controls')
GAME_FIELDS = ('id', 'category', 'cell', 'seed', 'mod', 'map', 'sides', 'expect', 'outcome', 'winner_team',
               'winner', 'end_s', 'minutes', 'limit', 'eliminations', 'triggers', 'fired', 'win_flags', 'quota',
               'city_pop', 'win_type', 'digest', 'wall_s', 'error', 'endgame_audit', 'source_commit', 'source_fingerprint',
               'style_seats', 'control_diagnostics', 'campaign_mode', 'partner', 'enemy_ai',
               'enemy_difficulty', 'helper_style', 'ai_configs', 'setup_identity', 'objectives') + genome_qualification.FIELDS
HOUSE_FIELDS = ('id', 'category', 'cell', 'house', 'team', 'code', 'players', 'alive', 'eliminated_s',
                'kill_value', 'loss_value', 'structures', 'army_value', 'army_units', 'away_peak',
                'sortie_minutes', 'place', 'score', 'drawn', 'start', 'crush_kills', 'credits', 'population',
                'land_value', 'switch_activity')
SAMPLE_FIELDS = ('id', 'category', 'cell', 'seed', 'minute', 'cycle', 'house', 'team', 'alive', 'credits',
                 'army_value', 'army_units', 'harvesters', 'structures', 'factories', 'kill_value', 'loss_value',
                 'power', 'need', 'population', 'tax', 'demand', 'built', 'structures_lost', 'base_hp', 'yards',
                 'yard_level', 'queue', 'upgrading', 'waiting', 'fronts', 'gun', 'rocket', 'radar', 'starport',
                 'heavy', 'ix', 'fighters', 'moving', 'targeting', 'enemies', 'enemy_value', 'covered_enemies',
                 'spice', 'spice_gross', 'tax_gross', 'starting_cash', 'spice_cash', 'city_cash', 'capacity',
                 'police_funding', 'army_target', 'spent_total', 'power_spent', 'police_charged', 'storage_lost',
                 'ledger_enabled', 'refineries', 'power_required', 'storage_full_cycles', 'storage_overflow_cycles',
                 'storage_income_lost', 'power_deficit_cycles', 'required_power_deficit_cycles',
                 'palace', 'palace_built', 'stadium', 'stadium_built', 'nuclear', 'nuclear_built', 'windtrap',
                 'windtrap_built') + FLEET_VALUES
REFINERY_FIELDS = ('id', 'category', 'cell', 'seed') + REFINERY_VALUES
WAVE_FIELDS = ('id', 'category', 'cell', 'seed', 'house', 'event', 'cycle', 'members', 'value')
# The engine's CAMPAIGN_AI game-log lines (trigger, openings, waves with caps, deferrals), verbatim.
CAMPAIGN_LOG_FIELDS = ('id', 'category', 'cell', 'seed', 'line')
# A house is idle when it survives (or lasts) this many game minutes without a sortie or a kill.
IDLE_MINUTES = 20
# Full-tier seeds per long ladder cell (short cells: half). Each seed is played twice with the houses
# swapped, so 18 seeds on the four long maps give 144 games per pair (and 72 on the short maps).
LADDER_SEEDS = 18
# Full-tier seeds per team cell (2v2 and 3v3 Hard v Medium, two mods, every seed played from both
# sets of starts): 12 seeds give 48 games per format.
TEAM_SEEDS = 12
lock = threading.Lock()


# ---- The matrix -------------------------------------------------------------------------

def mp_map(name):
    path = MP / f'{name}.ini'
    if not path.is_file():
        raise SystemExit(f'Missing bundled map {path}')
    return path


def match(category, name, mod, slots, *, skirmish=None, path=None, houses=None, minutes=60, options=None,
          expect=None, smoke=0, full=4, rotate=True, repeat=False, both_sides=False, swap_teams=False):
    """A match cell. slots: [(class code, team)] in slot order; houses: fixed houses (map-named),
    else the first len(slots) of HOUSES, rotated by the seed's index so every code plays every house.
    expect: ('wins', team[, within minutes]) or ('loses', team): that team must win / another must.
    both_sides (full tier): every seed is played a second time ('#swap') with the houses rotated by
    one more; the slots keep their order, so in a 1v1 each side keeps its start and swaps its house.
    swap_teams (full tier): every seed is played a second time ('#swap') with the two teams' controllers
    exchanged, so each team plays from the other's starts (expect: the same controllers must win)."""
    return dict(category=category, name=name, kind='match', mod=mod, slots=slots, skirmish=skirmish, path=path,
                houses=houses, minutes=minutes, options=options, expect=expect, smoke=smoke, full=full,
                rotate=rotate, repeat=repeat, both_sides=both_sides, swap_teams=swap_teams)


def team_slots(*teams):
    """team_slots(['QH', 'QE'], ['QM', 'QM']) -> [(QH, 1), (QE, 1), (QM, 2), (QM, 2)]"""
    return [(code, index) for index, team in enumerate(teams, 1) for code in team]


def ffa(*codes):
    return [(code, index) for index, code in enumerate(codes, 1)]


def skirmish_spec(size, base, army, **extra):
    return ','.join([f'size={size}', f'base={base}', f'army={army}'] + [f'{k}={v}' for k, v in extra.items()])


def control_cells():
    """Mandatory fixed controls; two seeds rotate houses/starts as in other match cells."""
    maps = (
        '2P - 64x64 - Bottle Neck',
        '2P - 128x31 - 1v1 - Sihaya-Pip',
        '2P - 192x192 - Kleiner Lvl',
        '4P - 64x128 - 2v2 - Tuono-Blake',
        '4P - 128x128 - Mountain Pass',
        '4P - 128x128 - Wormhole',
        '4P - 128x128 - Habbanya-Froiud',
        '5P - 128x128 - Fortress',
        '6P - 64x64 - Fertile Basin',
        '6P - 128x128 - Enclaves',
        '6P - 256x256 - Alkozeltser 4',
        '4P - 192x192 - DuneCity',
        '4P - 128x128 - The Sardaukar Outpost',
    )
    cells = []
    for number, name in enumerate(maps, 1):
        players = int(name[0])
        slots = ffa(*('QB', 'QH', 'QM', 'QE', 'AH', 'AM')[:players])
        if number == 4:
            # Standard stronger-v-weaker team cell, with one Brutal candidate.
            slots = team_slots(['QB', 'QH'], ['QM', 'QM'])
        named = ['harkonnen', 'atreides', 'ordos', 'fremen', 'sardaukar', 'mercenary'] if players == 6 else None
        minutes = 80 if '192x192' in name or '256x256' in name else 60
        if number == 13:
            # These are the map's four playable starts, not its unoccupied Sardaukar outpost.
            named = ['harkonnen', 'mercenary', 'atreides', 'ordos']
            # Stefan 2026-11-09: every 60-minute Outpost game was a four-house draw; at 120 minutes
            # native 7ebe1906 decides seed 11810 (QH at 65.52 min).
            minutes = 120
        short = name.rsplit(' - ', 1)[-1].lower().replace(' ', '-')
        cells.append(match('controls', f'{number:02d}-{short}', 'dunecity' if number == 12 else 'vanilla',
                           slots, path=mp_map(name), houses=named, full=2, minutes=minutes))
    return cells


def matrix(ladder_seeds=LADDER_SEEDS, team_seeds=TEAM_SEEDS, enemy_difficulty='easy'):
    cells = []
    # 1. Random Skirmish, mixed: players, teams, bases, armies (kArmyBudgets index: 0 none, 2 = 2,500
    # small, 5 = 20,000 large), mods, QuantBot difficulties and the AI Player.
    s = lambda name, mod, slots, spec, **kw: cells.append(match('skirmish', name, mod, slots, skirmish=spec, **kw))
    s('2p-small-smallarmy', 'vanilla', ffa('QH', 'AH'), skirmish_spec(64, 'small', 2), expect=('wins', 1))
    s('2p-medium-noarmy', 'dunecity', ffa('QB', 'QM'), skirmish_spec(96, 'medium', 0), expect=('wins', 1))
    s('3p-ffa-mcv-smallarmy', 'vanilla', ffa('QH', 'QM', 'AH'), skirmish_spec(128, 'none', 2))
    s('4p-ffa-medium-smallarmy', 'vanilla', ffa('QB', 'QH', 'QM', 'QE'), skirmish_spec(128, 'medium', 2), smoke=2)
    s('4p-ffa-small-largearmy', 'dunecity', ffa('QH', 'QM', 'AH', 'AM'), skirmish_spec(128, 'small', 5))
    s('2v2-fortress-largearmy', 'vanilla', team_slots(['QH', 'QH'], ['QE', 'QE']), skirmish_spec(128, 'fortress', 5),
      expect=('wins', 1))
    s('2v2-medium-noarmy', 'dunecity', team_slots(['QH', 'AH'], ['QM', 'AM']), skirmish_spec(128, 'medium', 0),
      expect=('wins', 1))
    s('5p-ffa-small-noarmy', 'vanilla', ffa('QB', 'QH', 'QM', 'QE', 'AH'), skirmish_spec(160, 'small', 0))
    s('3v3-medium-smallarmy', 'vanilla', team_slots(['QH', 'QH', 'QH'], ['QM', 'QM', 'QM']),
      skirmish_spec(160, 'medium', 2), expect=('wins', 1))
    s('6p-ffa-small-smallarmy', 'dunecity', ffa('QB', 'QH', 'QM', 'QE', 'AH', 'AM'), skirmish_spec(160, 'small', 2))
    s('7p-ffa-mcv-noarmy', 'vanilla', ffa('QH', 'QH', 'QM', 'QM', 'QE', 'AH', 'AM'), skirmish_spec(192, 'none', 0),
      minutes=80)
    s('8p-ffa-medium-smallarmy', 'vanilla', ffa('QB', 'QH', 'QH', 'QM', 'QM', 'QE', 'AH', 'AM'),
      skirmish_spec(192, 'medium', 2), minutes=80)
    s('4v4-fortress-largearmy', 'dunecity', team_slots(['QH'] * 4, ['QM'] * 4), skirmish_spec(192, 'fortress', 5),
      expect=('wins', 1), minutes=80)
    # Stefan's no-spice city lobby (save nobuildup, 2026-11-21): four QuantBot Brutal, free-for-all
    # on a symmetric 128x128 map, Fortress bases, no army, city 40,000, no spice, sand/rock/mountain
    # 30/40/30, tech 5, 20,000 credits. Only with --cells; for seat-only screens (--seat-style).
    cells.append(dict(match('skirmish', '4p-ffa-fortress-nospice-city40k', 'dunecity', ffa('QB', 'QB', 'QB', 'QB'),
                            skirmish=skirmish_spec(128, 'fortress', 0, city=4, spice=0, sand=30, rock=40,
                                                   mountain=30, tech=5, credits=20000, symmetric=1),
                            minutes=120, full=24), opt_in=True, measured=True))
    # Weak seat (directed waves, 2026-11-21): the candidate first seat is the weaker QuantBot - Hard
    # against Brutal 1v1 from both starts, and one Hard house in a free-for-all of three Brutal.
    # Only with --cells; for seat-only screens (--seat-style).
    for mod in ('vanilla', 'dunecity'):
        cells.append(dict(match('skirmish', 'weak-1v1-qh-v-qb-rs128', mod, ffa('QH', 'QB'),
                                skirmish=skirmish_spec(128, 'medium', 0), minutes=75, full=48, both_sides=True),
                          opt_in=True, measured=True))
        cells.append(dict(match('skirmish', 'weak-4p-ffa-qh-v-3qb', mod, ffa('QH', 'QB', 'QB', 'QB'),
                                skirmish=skirmish_spec(128, 'medium', 2), minutes=90, full=48),
                          opt_in=True, measured=True))
    # The weak seat at tech 5 (no Palace until research reaches tech 8; Stefan's lobby is tech 5).
    # 48 seeds since 2026-11-22 (the first 16 are the economy screen's; --seeds-per-cell 16 replays it).
    cells.append(dict(match('skirmish', 'weak-1v1-qh-v-qb-rs128-tech5', 'dunecity', ffa('QH', 'QB'),
                            skirmish=skirmish_spec(128, 'medium', 0, tech=5), minutes=90, full=48, both_sides=True),
                      opt_in=True, measured=True))
    cells.append(dict(match('skirmish', 'weak-4p-ffa-qh-v-3qb-tech5', 'dunecity', ffa('QH', 'QB', 'QB', 'QB'),
                            skirmish=skirmish_spec(128, 'medium', 2, tech=5), minutes=105, full=48),
                      opt_in=True, measured=True))
    # The same weak seat on larger generated DuneCity maps (economy confirmation, 2026-11-21).
    cells.append(dict(match('skirmish', 'weak-1v1-qh-v-qb-rs160', 'dunecity', ffa('QH', 'QB'),
                            skirmish=skirmish_spec(160, 'medium', 0), minutes=90, full=24, both_sides=True),
                      opt_in=True, measured=True))
    cells.append(dict(match('skirmish', 'weak-4p-ffa-qh-v-3qb-rs160', 'dunecity', ffa('QH', 'QB', 'QB', 'QB'),
                            skirmish=skirmish_spec(160, 'medium', 2), minutes=105, full=24),
                      opt_in=True, measured=True))
    # The same lobby played to 240 minutes (its 120-minute games nearly all time out with every
    # house alive, so placement cannot separate a candidate from the control).
    cells.append(dict(match('skirmish', '4p-ffa-fortress-nospice-city40k-long', 'dunecity', ffa('QB', 'QB', 'QB', 'QB'),
                            skirmish=skirmish_spec(128, 'fortress', 0, city=4, spice=0, sand=30, rock=40,
                                                   mountain=30, tech=5, credits=20000, symmetric=1),
                            minutes=240, full=48), opt_in=True, measured=True))
    # Fortress 1v1 mirror (default-change check, 2026-11-22): the Fortress duel of formation-duel.py
    # (Random Skirmish 1v1, Fortress bases, 20,000-credit armies) as a scenario cell, so a play style
    # can go on the first seat (--seat-style). Hard and Brutal mirrors, both starts. Only with --cells.
    for mod in ('vanilla', 'dunecity'):
        for code in ('QH', 'QB'):
            for size in (128, 160, 192):
                cells.append(dict(match('skirmish', f'fortress-1v1-{code.lower()}-mirror-rs{size}', mod, ffa(code, code),
                                        skirmish=skirmish_spec(size, 'fortress', 5), minutes=45, full=8,
                                        both_sides=True), opt_in=True, measured=True))
    # QuantBot Easiest (2026-11-22; docs/campaign-ai-difficulty-matrix.md): the weakest opponents
    # we have as player proxies - the AI Player at each difficulty - against QuantBot Easy and
    # against QuantBot Easiest from even starts, on the most-played 1v1 map and a generated one,
    # both starts; and Easy against Easiest. Only with --cells.
    for proxy in ('AE', 'AM', 'AH', 'QE'):
        for enemy in ('QE', 'QX'):
            if proxy == enemy:
                continue
            label = f'{proxy.lower()}-v-{enemy.lower()}'
            cells.append(dict(match('skirmish', f'easy-1v1-{label}-habbanya-penny', 'vanilla', ffa(proxy, enemy),
                                    path=mp_map('2P - 128x128 - 1v1 - Habbanya-Penny'), minutes=60, full=12,
                                    both_sides=True), opt_in=True, measured=True))
            cells.append(dict(match('skirmish', f'easy-1v1-{label}-rs128', 'vanilla', ffa(proxy, enemy),
                                    skirmish=skirmish_spec(128, 'medium', 0), minutes=60, full=12, both_sides=True),
                              opt_in=True, measured=True))
    # 2. Construction Yard only, default credits.
    c = lambda name, mod, slots, size, **kw: cells.append(
        match('cy', name, mod, slots, skirmish=skirmish_spec(size, 'cy', 0), **kw))
    c('1v1-qh-v-ah', 'vanilla', ffa('QH', 'AH'), 96, expect=('wins', 1))
    c('1v1-qh-v-qm', 'dunecity', ffa('QH', 'QM'), 96, expect=('wins', 1))
    c('1v1-qb-v-qe', 'dunecity', ffa('QB', 'QE'), 64, expect=('wins', 1, 40), smoke=1, repeat=True)
    c('1v1-qh-mirror', 'vanilla', ffa('QH', 'QH'), 96)
    c('4p-ffa', 'vanilla', ffa('QH', 'QM', 'QE', 'AH'), 128)
    c('4p-ffa', 'dunecity', ffa('QB', 'QH', 'QM', 'QE'), 128)
    c('2v2-mirror', 'dunecity', team_slots(['QH', 'QM'], ['QH', 'QM']), 128)
    # 3. All against Atreides (map-named houses; Atreides alone on team 2 as in Stefan's lobby).
    aaa_houses = ['harkonnen', 'atreides', 'ordos', 'fremen', 'sardaukar']
    aaa = lambda name, mod, codes, **kw: cells.append(match(
        'aaa', name, mod, [(code, 2 if house == 'atreides' else 1) for house, code in zip(aaa_houses, codes)],
        path=AAA_MAP, houses=aaa_houses, rotate=False, **kw))
    aaa('qb-v-4ah', 'vanilla', ['AH', 'QB', 'AH', 'AH', 'AH'], options=AAA_OPTIONS, minutes=51,
        expect=('wins', 2, 50), full=6)
    # Stefan's 50-minute recovery rule is for vanilla; in DuneCity Atreides must win within the cap.
    aaa('qb-v-4ah', 'dunecity', ['AH', 'QB', 'AH', 'AH', 'AH'], options=AAA_OPTIONS, minutes=60,
        expect=('wins', 2), full=6)
    aaa('qb-v-4ah-saved', 'Dune2R', ['AH', 'QB', 'AH', 'AH', 'AH'], options=AAA_DUNE2R_OPTIONS,
        minutes=40, expect=('wins', 2, 40), full=7)
    aaa('reverse-qm-v-4qh', 'vanilla', ['QH', 'QM', 'QH', 'QH', 'QH'], options=AAA_OPTIONS, minutes=60,
        expect=('loses', 2), smoke=1, full=6)
    # 4. Authored campaign missions, with the selected QuantBot enemy tier in both menu modes.
    # The old CampaignAIPlayer fixture is not QuantBot difficulty evidence.
    cells.append(dict(category='campaign', name=f'player-brutal-v-quantbot-{enemy_difficulty}',
                      kind='campaign', mod='vanilla', partner='brutal', enemy_ai='quantbot',
                      enemy_difficulty=enemy_difficulty, ai_only=True, minutes=80, full=1, smoke=0))
    for partner in ('brutal', 'hard', 'medium', 'easy'):
        if partner != 'brutal':
            cells.append(dict(category='campaign', name=f'partner-{partner}-v-quantbot-{enemy_difficulty}',
                              kind='campaign', mod='dunecity', partner=partner, enemy_ai='quantbot',
                              enemy_difficulty=enemy_difficulty, minutes=80,
                              full=2 if partner == 'hard' else 1, smoke=0))
        # Vanilla difficulty calibration (idle human, QuantBot Both support). Only with --cells,
        # so the fixed full-tier gate keeps its schedule.
        cells.append(dict(category='campaign', name=f'partner-{partner}-v-quantbot-{enemy_difficulty}',
                          kind='campaign', mod='vanilla', partner=partner, enemy_ai='quantbot',
                          enemy_difficulty=enemy_difficulty, minutes=80, full=1, smoke=0,
                          opt_in=True, measured=True))
        # Diagnostic (docs/original-campaign-ai.md), only with --cells: the campaign menu's
        # "Campaign AI" enemy (CampaignAIPlayer) against the same idle human with QuantBot support.
        # -original and -legacy force OriginalCampaignAI on and off; -release plays whatever the
        # build defaults to, the only form a release older than the switch can play.
        for rules, flag in (('original', 'on'), ('legacy', 'off'), ('release', None)):
            cells.append(dict(category='campaign', name=f'partner-{partner}-v-campaign-ai-{rules}',
                              kind='campaign', mod='vanilla', partner=partner, enemy_ai='campaign',
                              enemy_difficulty=enemy_difficulty, original_rules=flag, minutes=80,
                              full=1, smoke=0, opt_in=True, measured=True))
    # DuneCity campaign (docs/city-campaign.md), only with --categories citycampaign: the ten
    # DCITY missions as Atreides, an idle human with a QuantBot helper one tier above the enemy
    # QuantBots. The missions' native objectives (city goals, deadlines, conquest) end the game;
    # 120 minutes, because a Medium helper clearing four Easy houses (mission 10) can take 90+.
    # Two gradients (Stefan, 2026-11-19): one tier above the enemies the helper must win, and against
    # its own tier it must lose at least 60% of games (helper-X-v-X).
    for partner, enemy in (('brutal', 'hard'), ('hard', 'medium'), ('medium', 'easy'),
                           ('brutal', 'brutal'), ('hard', 'hard'), ('medium', 'medium')):
        cells.append(dict(category='citycampaign', name=f'helper-{partner}-v-{enemy}', kind='campaign',
                          mod='dunecity', partner=partner, enemy_ai='quantbot', enemy_difficulty=enemy,
                          minutes=120, full=4, smoke=0, city=True, measured=True))
    # Reworked campaign (docs/reworked-campaign.md), only with --cells: a reworked- twin of every vanilla
    # campaign cell above plays the 22 RWRK_ missions of every house with a complete reworked set on the
    # same seeds, reported against the originals
    # (--cells '^campaign/(reworked-)?player-brutal-v-quantbot-easy/vanilla$' --cases 'harkonnen|ordos').
    cells.extend(dict(cell, name=f'reworked-{cell["name"]}', reworked=True,
                      houses=('atreides', 'harkonnen', 'ordos'), opt_in=True, measured=True)
                 for cell in [c for c in cells if c['category'] == 'campaign' and c['mod'] == 'vanilla'])
    # 5. Difficulty ladder: the stronger QuantBot must win. Every adjacent pair, plus Brutal v Medium and
    # Hard v Easy; in the full tier both houses of every seed (each side keeps its start).
    # Long maps (the decision, Stefan 2026-10-20: "don't test on such short timelines"): Random
    # Skirmish 128x128 and 160x160, vanilla and DuneCity, medium bases and no army, 75/90 minutes - long
    # enough for the difficulty's harvester and military limits to matter. Short maps (96x96 small bases,
    # Habbanya-Penny, a CY start; mostly decided in 15-35 minutes) are reported with half the seeds.
    long_maps = tuple((f'long-rs{size}-{mod}', mod, dict(skirmish=skirmish_spec(size, 'medium', 0), minutes=minutes))
                      for size, minutes in ((128, 75), (160, 90)) for mod in ('vanilla', 'dunecity'))
    short_maps = (('rs-vanilla', 'vanilla', dict(skirmish=skirmish_spec(96, 'small', 2))),
                  ('rs-dunecity', 'dunecity', dict(skirmish=skirmish_spec(96, 'small', 2))),
                  ('habbanya-penny', 'vanilla', dict(path=mp_map('2P - 128x128 - 1v1 - Habbanya-Penny'))),
                  ('cy', 'vanilla', dict(skirmish=skirmish_spec(96, 'cy', 0))))
    for strong, weak in (('QB', 'QH'), ('QH', 'QM'), ('QM', 'QE'), ('QB', 'QM'), ('QH', 'QE')):
        for maps, seeds in ((long_maps, ladder_seeds), (short_maps, ladder_seeds // 2)):
            for map_name, mod, where in maps:
                smoke = 2 if (strong, weak, map_name) == ('QH', 'QE', 'rs-vanilla') else 0
                cells.append(match('ladder', f'{strong}-v-{weak}-{map_name}', mod, ffa(strong, weak),
                                   expect=('wins', 1), smoke=smoke, full=seeds, both_sides=True, **where))
    # Opt-in (--cells): compact DuneCity maps, where the difficulties' map-size limits (64x64: army
    # Easy 8,000 / Medium 12,000 / Hard 20,000, Brutal rolling; city Easy 10,000 ... Hard 40,000)
    # bind inside the first 15 minutes (docs/city-campaign.md, "Map size and the ladder").
    for strong, weak in (('QB', 'QH'), ('QH', 'QM'), ('QM', 'QE')):
        for size, minutes in ((64, 45), (80, 45)):
            cells.append(dict(match('ladder', f'{strong}-v-{weak}-compact-rs{size}-dunecity', 'dunecity',
                                    ffa(strong, weak), expect=('wins', 1), smoke=0, full=ladder_seeds // 2,
                                    both_sides=True, skirmish=skirmish_spec(size, 'small', 0), minutes=minutes),
                              opt_in=True, measured=True))
    # 6. Most-played bundled multiplayer maps (dunelegacy.com/usage.html, all time, 2026-10-18).
    for name, players in (('2P - 128x128 - 1v1 - Habbanya-Penny', 1), ('2P - 128x128 - 1v1 - Tuono-Orac', 1),
                          ('2P - 128x128 - 1v1 - Sihaya-Chvrches', 1), ('4P - 128x64 - 2v2 - Sihaya-Toto', 2),
                          ('4P - 128x128 - Deserted', 2), ('4P - 192x192 - DuneCity', 2),
                          ('6P - 128x128 - 3v3 - Sihaya-Lenka', 3), ('6P - 128x128 - Full Wormage', 3),
                          ('6P - 256x256 - Alkozeltser 4', 3)):
        mod = 'dunecity' if name.endswith('DuneCity') else 'vanilla'
        named = None
        if players == 3:   # every 6P map names Fremen (Sihaya-Lenka all six houses)
            named = ['harkonnen', 'atreides', 'ordos', 'fremen', 'sardaukar', 'mercenary']
        short = name.rsplit(' - ', 1)[-1].lower().replace(' ', '-')
        size = f'{players}v{players}'
        big = '256x256' in name
        cells.append(match('mp', f'{size}-{short}-qh-mirror', mod, team_slots(['QH'] * players, ['QH'] * players),
                           path=mp_map(name), houses=named, minutes=80 if big else 60, full=2 if big else 4,
                           smoke=1 if short == 'sihaya-toto' else 0))
        if players > 1 and not big:
            cells.append(match('mp', f'{size}-{short}-qh-v-ah', mod, team_slots(['QH'] * players, ['AH'] * players),
                               path=mp_map(name), houses=named, expect=('wins', 1), full=4))
    # 7. Team games, Hard v Medium (the Hard team must win): 2v2 on 128x128 and 3v3 on 160x160 Random
    # Skirmish maps, medium bases and small armies (the 3v3 cell of the skirmish category), vanilla and
    # DuneCity, every seed from both sets of starts.
    for players, size, minutes in ((2, 128, 75), (3, 160, 90)):
        for mod in ('vanilla', 'dunecity'):
            cells.append(match('team', f'{players}v{players}-qh-v-qm-rs{size}', mod,
                               team_slots(['QH'] * players, ['QM'] * players),
                               skirmish=skirmish_spec(size, 'medium', 2), minutes=minutes, expect=('wins', 1),
                               full=team_seeds, swap_teams=True))
    return cells


def campaign_missions():
    """Every real mission ID once: L1=1, L2–7=three each, L8=20/21, L9=22.

    The former first/second-only enumeration silently skipped 4/7/10/13/16/19.
    Mission 22 is the final mission, not a third level-8 branch.
    """
    out = [(1, 1)]
    for level in range(2, 9):
        first = (level - 1) * 3 - 1
        out.extend((level, mission) for mission in range(first, min(first + 3, 22)))
    return out + [(9, 22)]


def seeds_for(category, cell_name, count):
    base = {'skirmish': 5101, 'cy': 6203, 'ladder': 7307, 'mp': 8411, 'campaign': 42, 'team': 9513, 'aaa': 9517,
            'citycampaign': 20261119}[category]
    offset = sum(ord(ch) for ch in cell_name) % 97
    return [base + 1009 * (i + offset) for i in range(count)]


def aaa_seeds(count):
    """All against Atreides: the six fixed seeds of the mandatory test, then generated ones."""
    return list(AAA_SEEDS[:count]) + seeds_for('aaa', 'extra', max(0, count - len(AAA_SEEDS)))


def schedule(args):
    if getattr(args, 'seat_style', None) and (getattr(args, 'style', None) or getattr(args, 'helper_style', None) or getattr(args, 'genome', None)):
        raise ValueError('Seat-only treatment cannot combine with another style or genome')
    if getattr(args, 'case_manifest', None):
        import campaign_research
        if getattr(args, 'style', None) or getattr(args, 'seat_style', None) or getattr(args, 'genome', None) or getattr(args, 'campaign_ai_only', False):
            raise ValueError('Campaign research deck cannot change all controllers or remove the human')
        games = campaign_research.schedule(args.case_manifest, campaign_game)
        if getattr(args, 'shard', None):
            k, n = args.shard
            games = games[k - 1::n]
        return games
    diagnostic = getattr(args, 'control_diagnostics', False)
    if diagnostic and (args.tier != 'controls' or getattr(args, 'check', False)):
        raise SystemExit('--control-diagnostics requires --tier controls and cannot be a --check gate')
    control_seeds = getattr(args, 'control_seeds', None)
    control_mod = getattr(args, 'control_mod', None)
    if (control_seeds or control_mod) and not diagnostic:
        raise SystemExit('--control-seeds/--control-mod require --control-diagnostics')
    if control_seeds and (len(set(control_seeds)) != len(control_seeds)
                          or any(not 0 <= seed <= 0xffffffff for seed in control_seeds)):
        raise SystemExit('--control-seeds must be distinct unsigned 32-bit seeds')
    if args.tier == 'controls' and (getattr(args, 'genome', None) or getattr(args, 'game_options', None)
                                   or (getattr(args, 'economy_samples', False) and not diagnostic)):
        raise SystemExit('Control gates are unobserved native matches: no --economy-samples, --genome '
                         'or --game-options; use --control-diagnostics for a separate observed study')
    games = []
    campaign_mode = getattr(args, 'campaign_mode', 'full')
    enemy_difficulty = getattr(args, 'enemy_difficulty', 'easy')
    cells = control_cells() if args.tier == 'controls' else matrix(
        getattr(args, 'ladder_seeds', LADDER_SEEDS), getattr(args, 'team_seeds', TEAM_SEEDS), enemy_difficulty)
    for cell in cells:
        if diagnostic and control_mod:
            cell = dict(cell, mod=control_mod)
        if args.categories and cell['category'] not in args.categories:
            continue
        if getattr(args, 'cells', None) and not re.search(args.cells, f'{cell["category"]}/{cell["name"]}/{cell["mod"]}'):
            continue
        if cell.get('opt_in') and not getattr(args, 'cells', None):
            continue
        if cell.get('city') and 'citycampaign' not in (args.categories or ()):
            continue
        # A reworked- twin only when --cells asks for reworked missions: an unanchored pattern for an
        # original cell ('player-brutal-v-quantbot-easy/vanilla') must not also schedule its twin.
        if cell.get('reworked') and 'reworked' not in args.cells:
            continue
        count = cell['smoke'] if args.tier == 'smoke' else cell['full']
        if args.seeds_per_cell is not None and args.tier == 'full':
            count = min(count, args.seeds_per_cell)
        if cell['category'] == 'aaa' and getattr(args, 'aaa_seeds', None) and args.tier == 'full':
            count = args.aaa_seeds
        if count <= 0:
            continue
        if cell['kind'] == 'campaign' and cell.get('city'):
            specs = [f's{s:g}' for s in (getattr(args, 'city_strength', None) or [])]
            specs += getattr(args, 'city_variant', None) or []
            for spec in (specs or [None]):
                variant = dict(cell, name=f'{cell["name"]}-{spec}') if spec else cell
                for mission in (getattr(args, 'city_missions', None) or range(1, 11)):
                    seeds = getattr(args, 'campaign_seeds', None)
                    if seeds is None:
                        seeds = seeds_for('citycampaign', f'm{mission}', count)
                    for seed in dict.fromkeys(seeds):
                        # The probe's --level is a 1-9 campaign level; the mission picks the map.
                        game = campaign_game(variant, 'atreides', min(mission, 9), mission, seed, 'full')
                        if spec:
                            game['city_variant'] = spec
                        games.append(game)
            continue
        if cell['kind'] == 'campaign':
            for house in cell.get('houses', ('atreides', 'harkonnen', 'ordos')):
                for level, mission in campaign_missions():
                    seeds = getattr(args, 'campaign_seeds', None)
                    if seeds is None:
                        seeds = seeds_for('campaign', f'{house}{mission}', count)
                    for seed in dict.fromkeys(seeds):
                        games.append(campaign_game(cell, house, level, mission, seed, campaign_mode))
            continue
        seeds = ((control_seeds or (10801, 11810)) if cell['category'] == 'controls' else
                 aaa_seeds(count) if cell['category'] == 'aaa' else seeds_for(cell['category'], cell['name'], count))
        for index, seed in enumerate(seeds):
            game = match_game(cell, index, seed)
            games.append(game)
            if cell['repeat'] and index == 0 and args.tier == 'smoke':
                games.append(dict(match_game(cell, index, seed), id=match_game(cell, index, seed)['id'] + '#replay'))
            if cell['both_sides'] and args.tier == 'full':
                games.append(match_game(cell, index + 1, seed, '#swap'))
            if cell['swap_teams'] and args.tier == 'full':
                games.append(match_game(cell, index, seed, '#swap'))
    for cell in (smoke_campaigns(enemy_difficulty, campaign_mode)
                 if args.tier == 'smoke' and (not args.categories or 'campaign' in args.categories) else ()):
        games.append(cell)
    if not getattr(args, 'campaign_ai_only', False):
        for game in games:
            if game['kind'] == 'campaign' and game.get('ai_only'):
                game['ai_only'] = False
                game['id'] += '#human-partner'
                name, mod = game['cell'].split('/')
                game['cell'] = f'{name}#human-partner/{mod}'
    if getattr(args, 'cases', None):
        games = [game for game in games if re.search(args.cases, game['id'])]
    if args.shard:
        k, n = args.shard
        games = [g for i, g in enumerate(games) if i % n == k - 1]
    if getattr(args, 'minutes', None) is not None:
        for game in games:
            game['minutes'] = args.minutes
    genome_qualification.validate_schedule(args, games)
    if getattr(args, 'qualification_smoke', False):
        games = games[:1]  # Diagnostic only; the receipt reader still requires all six plus seven.
    return games


def smoke_campaigns(enemy_difficulty='easy', campaign_mode='full'):
    """Two quick authored missions and a level 9 one, with Hard QuantBot support."""
    cell = dict(category='campaign', name=f'partner-hard-v-quantbot-{enemy_difficulty}', kind='campaign',
                partner='hard', enemy_ai='quantbot', enemy_difficulty=enemy_difficulty, minutes=60)
    return [campaign_game(dict(cell, mod='vanilla'), 'atreides', 1, 1, 42, campaign_mode),
            campaign_game(dict(cell, mod='vanilla'), 'ordos', 4, 5, 42, campaign_mode),
            campaign_game(dict(cell, mod='dunecity'), 'harkonnen', 9, 22, 42, campaign_mode)]


def match_game(cell, index, seed, suffix=''):
    n = len(cell['slots'])
    houses = list(cell['houses'] or HOUSES[:n])
    if cell['rotate']:
        shift = index % n
        houses = houses[shift:] + houses[:shift]
    slots, expect = cell['slots'], cell['expect']
    if cell.get('swap_teams') and suffix == '#swap':
        # Team 1's controllers take team 2's slots (starts) and the other way round.
        codes = {team: [code for code, t in slots if t == team] for team in (1, 2)}
        slots = [(codes[3 - team][i], team) for team in (1, 2) for i in range(len(codes[team]))]
        if expect and expect[0] == 'wins':
            expect = ('wins', 3 - expect[1]) + tuple(expect[2:])
    sides = [(house, team, code) for house, (code, team) in zip(houses, slots)]
    where = f'skirmish:{cell["skirmish"]},seed={seed}' if cell['skirmish'] else Path(cell['path']).stem
    return dict(id=f'{cell["category"]}/{cell["name"]}/{cell["mod"]}/{seed}{suffix}', category=cell['category'],
                cell=f'{cell["name"]}/{cell["mod"]}', kind='match', seed=seed, mod=cell['mod'], map=where,
                sides=sides, minutes=cell['minutes'], options=cell['options'], expect=expect,
                skirmish=f'{cell["skirmish"]},seed={seed}' if cell['skirmish'] else None, path=cell['path'])


def campaign_game(cell, house, level, mission, seed, campaign_mode='full'):
    enemy = 'CA' if cell['enemy_ai'] == 'campaign' else QUANTBOT_CODE[cell['enemy_difficulty']]
    mode = '#single-mission' if campaign_mode == 'single' else '#full-campaign'
    rules = {'original_rules': cell['original_rules']} if cell.get('original_rules') else {}
    if cell.get('reworked'):
        rules['reworked'] = True
    if cell.get('city'):
        rules['city_campaign'] = True
    # Campaign research decks (campaign_research.schedule) build cells without a category.
    category = cell.get('category', 'campaign')
    return dict(**rules, id=f'{category}/{cell["name"]}/{cell["mod"]}/{house}-m{mission}/{seed}{mode}', category=category,
                cell=f'{cell["name"]}{mode}/{cell["mod"]}', kind='campaign', seed=seed, mod=cell['mod'],
                map=f'{house} level {level} mission {mission}', house=house, level=level, mission=mission,
                partner=cell['partner'], enemy_ai=cell['enemy_ai'], enemy_difficulty=cell['enemy_difficulty'],
                campaign_mode=campaign_mode, ai_only=cell.get('ai_only', False), minutes=cell['minutes'],
                sides=[(house, 1, 'Q' + cell['partner'][0].upper()), ('enemies', 2, enemy)],
                expect=('campaign_won',) if (cell.get('ai_only') or cell['partner'] == 'hard')
                and not cell.get('measured') else None)


# ---- Playing ----------------------------------------------------------------------------

def parse(line, marker):
    return dict(part.split('=', 1) for part in line.split(marker, 1)[1].split() if '=' in part)


def read(path):
    if not path.exists():
        return []
    with path.open(newline='') as handle:
        return list(csv.DictReader(handle))


def append(path, fields, rows):
    with lock:
        new = not path.exists()
        if not new:
            # A results directory from before a column change (e.g. the retired economic_threshold)
            # is rewritten with the current columns, so appended rows stay aligned.
            old = read(path)
            with path.open(newline='') as handle:
                header = next(csv.reader(handle), [])
            if tuple(header) != tuple(fields):
                with path.open('w', newline='') as handle:
                    writer = csv.DictWriter(handle, fieldnames=fields, extrasaction='ignore')
                    writer.writeheader()
                    writer.writerows(old)
        with path.open('a', newline='') as handle:
            writer = csv.DictWriter(handle, fieldnames=fields, extrasaction='ignore')
            if new:
                writer.writeheader()
            writer.writerows(rows)


def command(args, binary, game, out):
    cmd = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
           '--prebuilt-probe', str(binary), '--output-dir', str(out), '--scenario', '--mod', game['mod'],
           '--seed', str(game['seed']), '--minutes', str(game['minutes']), '--capture-mib', '256',
           '--wall-timeout', str(args.wall_timeout), '--path-workers', '1']
    cmd += headless_asset_arguments()
    if not (getattr(args, 'attack_events', False) or getattr(args, 'keep_telemetry', False)):
        cmd += ['--no-ai-telemetry']
    if getattr(args, 'style', None) and args.tier != 'controls':
        cmd += ['--scenario-style', args.style]
    if getattr(args, 'helper_style', None):
        if game['kind'] != 'campaign' or game.get('ai_only') or getattr(args, 'style', None):
            raise ValueError('Helper treatment requires an authored human/support campaign')
        cmd += ['--helper-style', args.helper_style]
    options_path = game.get('options')
    if getattr(args, 'genome', None):
        options_path = out.with_suffix('.candidate') / 'game-options.ini'
    if getattr(args, 'game_options', None):
        options = configparser.ConfigParser(strict=False, interpolation=None)
        options.optionxform = str
        for path in (options_path, args.game_options):
            if path:
                with Path(path).open() as handle:
                    options.read_file(handle)
        out.parent.mkdir(parents=True, exist_ok=True)
        options_path = out.with_suffix('.game-options.ini')
        with options_path.open('w') as handle:
            options.write(handle)
    if options_path:
        cmd += ['--game-options', str(options_path)]
    if game['kind'] == 'campaign':
        cmd += ['--house', game['house'], '--level', str(game['level']), '--mission', str(game['mission']),
                '--partner-difficulty', game['partner'], '--enemy-ai', game['enemy_ai'],
                '--enemy-difficulty', game['enemy_difficulty'], '--campaign-mode', game['campaign_mode']]
        if game.get('ai_only'):
            cmd += ['--campaign-ai-only']
        if game.get('original_rules'):
            cmd += ['--original-campaign-rules', game['original_rules']]
        if game.get('reworked'):
            cmd += ['--reworked']
        if game.get('city_campaign'):
            cmd += ['--city-campaign']
        if game.get('city_variant'):
            cmd += ['--city-campaign-map', str(out.with_suffix('.city.ini'))]
        return cmd
    sides = ','.join(f'{house}:{team}:{CLASSES[code]}' for house, team, code in game['sides'])
    cmd += ['--house', game['sides'][0][0], '--scenario-sides', sides, '--local-spectator']
    if getattr(args, 'genome', None):
        cmd += ['--genome-phase-dir', str(out.with_suffix('.candidate'))]
    elif directory := control_style_inputs(args, game, out):
        cmd += ['--genome-phase-dir', str(directory)]
    cmd += ['--skirmish', game['skirmish']] if game['skirmish'] else ['--custom-map', str(game['path'])]
    return cmd


def control_style_inputs(args, game, out):
    """Controls: --style overlays only the candidate seat (slot 0, the Brutal QuantBot) through the
    per-house genome-phase transport of dunecity-audit.py --candidate-style. Every other seat,
    including a QuantBot ally, keeps the native config."""
    style = getattr(args, 'seat_style', None) or (getattr(args, 'style', None) if args.tier == 'controls' else None)
    if not style:
        return None
    if getattr(args, 'seat_style', None) and (getattr(args, 'style', None) or getattr(args, 'genome', None) or game['kind'] == 'campaign'):
        raise ValueError('Seat-only controls require a non-campaign game without another treatment')
    source = root / 'tests/ai/play-styles' / f'{style}.ini'
    if Path(style).name != style or not source.is_file():
        raise SystemExit(f'Unknown play style: {style}')
    payload = source.read_bytes()
    if re.search(rb'^\s*\[\s*Play Style\s*\]', payload, re.IGNORECASE | re.MULTILINE):
        raise SystemExit('Candidate-only control styles must be config overlays (no [Play Style] section)')
    house, _, code = game['sides'][0]
    if code not in DIFFICULTY:
        raise SystemExit(f'Control candidate seat is not QuantBot: {game["id"]}')
    directory = out.with_suffix('.candidate')
    remove_tree(directory)
    directory.mkdir(parents=True)
    number = HOUSE_NUMBERS[house]
    for phase in ('opening', 'mid', 'late'):
        (directory / f'{number}-{phase}.ini').write_bytes(payload)
    (directory / 'schedule.ini').write_text('[Schedule]\nopening=0\nmid=9999\nlate=10000\n\n[Genomes]\n'
                                            f'{number}=candidate-{style}\n', encoding='utf-8')
    return directory


def style_seats(lines):
    """Seats whose QuantBot config differs from the native config, with the genome that changed it
    ('config' without one); 'none' when every QuantBot played native. A global style is 'style=NAME'."""
    setup = next((parse(l, 'SCENARIO_SETUP:') for l in lines if 'SCENARIO_SETUP:' in l), {})
    native = setup.get('config_hash', '')
    configs = {row['house']: row.get('config_hash', '') for l in lines if 'SCENARIO_AI_CONFIG:' in l
               for row in [parse(l, 'SCENARIO_AI_CONFIG:')]}
    genomes = {row['house']: row.get('genome', '') for l in lines if 'GENOME_PHASE:' in l
               for row in [parse(l, 'GENOME_PHASE:')]}
    if not native or not configs:
        return ''
    seats = sorted({h for h, c in configs.items() if c != native} | set(genomes), key=int)
    parts = [f'{h}={genomes.get(h, "config")}' for h in seats]
    if setup.get('style', 'default') != 'default':
        parts.insert(0, f'style={setup["style"]}')
    return ' '.join(parts) or 'none'


def expected_style_seats(args, game):
    style = getattr(args, 'seat_style', None) or getattr(args, 'style', None)
    if not style:
        return 'none'
    return f'{HOUSE_NUMBERS[game["sides"][0][0]]}=candidate-{style}'


def campaign_roster_error(game, houses):
    """Reject a mislabeled enemy fixture using the engine's actual controller roster."""
    player = next((row for row in houses if int(row['house']) == HOUSE_NUMBERS[game['house']]), None)
    expected_player = {CLASSES['Q' + game['partner'][0].upper()]}
    if not game['ai_only']:
        expected_player.add('HumanPlayer')
    if player is None or set(player['players'].split('+')) != expected_player:
        return 'campaign player roster does not match the requested human/support setup'
    expected_enemy = CLASSES['CA' if game['enemy_ai'] == 'campaign' else QUANTBOT_CODE[game['enemy_difficulty']]]
    enemies = [row for row in houses if row['team'] != player['team']]
    if not enemies or any(row['players'] != expected_enemy for row in enemies):
        return f'campaign enemies are not all {expected_enemy}'
    return ''


def win_type(result, houses, campaign, lines=()):
    if not result or result.get('outcome') != 'won' or not campaign:
        return ''
    if any('MISSION_OBJECTIVES met' in line for line in lines):
        return 'objectives'
    if int(result.get('win_flags') or 0) & 8 and any(h['alive'] == '1' for h in houses if h['team'] != '1'):
        return 'survival'
    if int(result.get('quota') or 0) > 0 and int(result.get('win_flags') or 0) & 4 and \
            any(h['alive'] == '1' for h in houses if h['team'] != '1'):
        return 'quota'
    return 'conquest'


CITY_VARIANT_KEYS = {'s': '--strength', 'g': '--goals', 'w': '--grace', 'c': '--compact'}


def city_variant_args(spec):
    """'s1.5g2w1.5' -> ['--strength', '1.5', '--goals', '2', '--grace', '1.5'] (scripts/gen_city_campaign.py)."""
    parts = re.findall(r'([sgwc])([0-9.]+)', spec)
    if not parts or ''.join(k + v for k, v in parts) != spec:
        raise SystemExit(f'Bad --city-variant {spec!r}: letters s (strength), g (goals), w (grace), c (compact 1) and numbers')
    return [arg for key, value in parts for arg in (CITY_VARIANT_KEYS[key], value)]


def play(args, scratch, binary, game):
    out = scratch / f'g{abs(hash(game["id"])) % 10**10}'
    remove_tree(out)
    variant = out.with_suffix('.city.ini')
    if game.get('city_variant'):
        # A variant of the shipped mission, generated from the committed generator.
        subprocess.run([sys.executable, str(root / 'scripts/gen_city_campaign.py'), '--mission', str(game['mission']),
                        *city_variant_args(game['city_variant']), '--out', str(variant)],
                       cwd=root, check=True, capture_output=True, text=True)
    started = time.time()
    env = dict(os.environ)
    env.pop('BALANCE_ARMY_DEPLOYS_REGRESSION_OBSERVER', None)
    env.pop('BALANCE_DUNECITY_AUDIT', None)
    env.pop('DUNECITY_TECH_SAVINGS_AUDIT', None)
    if args.tier == 'controls' or getattr(args, 'seat_style', None) or getattr(args, 'helper_style', None):
        # Native means no inherited experiment; a --style reaches the candidate seat only.
        for key in ('BALANCE_SCENARIO_STYLE', 'BALANCE_HELPER_STYLE', 'BALANCE_GENOME_PHASE_DIR', 'DUNECITY_QUANTBOT_OVERLAY'):
            env.pop(key, None)
    candidate_dir = out.with_suffix('.candidate')
    if getattr(args, 'genome', None):
        # Explicit, candidate-only transport; never inherit a style or another run's overlays.
        env.pop('BALANCE_SCENARIO_STYLE', None)
        env.pop('BALANCE_GENOME_PHASE_DIR', None)
        env.pop('DUNECITY_QUANTBOT_OVERLAY', None)
        remove_tree(candidate_dir)
        genome_qualification.prepare(args, game, candidate_dir)
        env['BALANCE_SCENARIO_DUMP_MAP'] = str(candidate_dir / 'map.ini')
    if getattr(args, 'economy_samples', False) or getattr(args, 'control_diagnostics', False):
        env['BALANCE_DUNECITY_AUDIT'] = '1'
    cmd = command(args, binary, game, out)
    assert '--army-deploys-regression-observer' not in cmd
    assert 'BALANCE_ARMY_DEPLOYS_REGRESSION_OBSERVER' not in env
    outcome = subprocess.run(cmd, cwd=root, capture_output=True, text=True, env=env)
    variant.unlink(missing_ok=True)
    wall = round(time.time() - started)
    log = out / 'run.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    result = next((parse(l, 'SCENARIO_RESULT:') for l in lines if 'SCENARIO_RESULT:' in l), {})
    houses = [parse(l, 'SCENARIO_HOUSE:') for l in lines if 'SCENARIO_HOUSE:' in l]
    # Per-house redevelopment switch counters (QuantBotRedevelop.cpp), kept as 'key=value;...'.
    activity = {}
    for l in lines:
        if 'SCENARIO_SWITCH_ACTIVITY:' in l:
            fields = parse(l, 'SCENARIO_SWITCH_ACTIVITY:')
            activity[fields.pop('house', '')] = ';'.join(f'{k}={v}' for k, v in fields.items())
    digest = next((parse(l, 'PROBE_DIGEST:').get('digest', '') for l in lines if 'PROBE_DIGEST:' in l and 'final=1' in l), '')
    endgame_audit = {row['house']: row for line in lines if 'CAMPAIGN_ENDGAME_AUDIT:' in line
                     for row in [parse(line, 'CAMPAIGN_ENDGAME_AUDIT:')]}
    summary_path = out / 'summary.json'
    summary = json.loads(summary_path.read_text()) if summary_path.exists() else {}
    campaign = game['kind'] == 'campaign'
    code_of = {HOUSE_NUMBERS[h]: code for h, _, code in game['sides'] if h in HOUSE_NUMBERS}
    row = {'id': game['id'], 'category': game['category'], 'cell': game['cell'], 'seed': game['seed'],
           'mod': game['mod'], 'map': game['map'], 'limit': game['minutes'],
           'sides': ' '.join(f'{h}:{t}:{c}' for h, t, c in game['sides']),
           'expect': ':'.join(str(x) for x in game['expect']) if game['expect'] else '',
           'outcome': result.get('outcome', ''), 'winner_team': result.get('winner_team', ''),
           'end_s': result.get('end_s', ''), 'minutes': result.get('minutes', ''),
           'eliminations': sum(1 for h in houses if h.get('alive') == '0'),
           'triggers': result.get('triggers', ''), 'fired': result.get('fired', ''),
           'win_flags': result.get('win_flags', ''), 'quota': result.get('quota', ''),
           'city_pop': result.get('city_pop', ''),
           'win_type': win_type(result, houses, campaign, lines), 'digest': digest, 'wall_s': wall,
           'error': '' if outcome.returncode == 0 and result else f'rc={outcome.returncode}',
           'endgame_audit': json.dumps(endgame_audit, sort_keys=True, separators=(',', ':')),
           'source_commit': summary.get('sourceCommit', ''),
           'source_fingerprint': summary.get('sourceFingerprint', ''),
           'style_seats': style_seats(lines),
           'helper_style': next((parse(l, 'SCENARIO_HELPER_STYLE:').get('style', '') for l in lines if 'SCENARIO_HELPER_STYLE:' in l), ''),
           'ai_configs': json.dumps({r['house']: r.get('config_hash', '') for l in lines if 'SCENARIO_AI_CONFIG:' in l for r in [parse(l, 'SCENARIO_AI_CONFIG:')]}, sort_keys=True),
           'setup_identity': json.dumps(next((parse(l, 'SCENARIO_SETUP:') for l in lines if 'SCENARIO_SETUP:' in l), {}), sort_keys=True),
           'control_diagnostics': int(getattr(args, 'control_diagnostics', False)),
           # DuneCity campaign goals: minute -> [population, credits, crime, land value, enemies left].
           'objectives': json.dumps({r['minute']: [int(r['population']), int(r['credits']), int(r['crime']), int(r['land']),
                                                    int(r['enemies'])]
                                     for l in lines if 'MISSION_OBJECTIVES_SAMPLE:' in l
                                     for r in [parse(l, 'MISSION_OBJECTIVES_SAMPLE:')]}, separators=(',', ':')),
           **{key: game.get(key, '') for key in ('campaign_mode', 'partner', 'enemy_ai', 'enemy_difficulty')}}
    if campaign and not row['error']:
        row['error'] = campaign_roster_error(game, houses)
    if getattr(args, 'helper_style', None) and not row['error']:
        configs = json.loads(row['ai_configs'])
        native = json.loads(row['setup_identity']).get('config_hash')
        helper = str(HOUSE_NUMBERS[game['house']])
        if (row['helper_style'] != args.helper_style or not native or helper not in configs or len(configs) < 2
                or any(value != native for house, value in configs.items() if house != helper)):
            row['error'] = 'Helper treatment missing or enemy configuration changed'
    if args.tier == 'controls' or getattr(args, 'seat_style', None):
        remove_tree(candidate_dir)
        if not row['error'] and row['style_seats'] != expected_style_seats(args, game):
            row['error'] = f'style seats {row["style_seats"] or "unrecorded"} != {expected_style_seats(args, game)}'
    winner = result.get('winner_team', '')
    row['winner'] = '+'.join(sorted({code_of.get(int(h['house']), '?') for h in houses if h['team'] == winner})) \
        if winner not in ('', '0', '-1') and not campaign else ''
    results = Path(args.results)
    if getattr(args, 'genome', None):
        row.update(genome_qualification.capture(args, game, candidate_dir, lines, result, houses, binary, row, summary))
        remove_tree(candidate_dir)
    if row['error']:
        (results / f'failed-{out.name}.txt').write_text(game['id'] + '\n' + outcome.stdout[-4000:] + '\n'
                                                       + outcome.stderr[-4000:] + '\n' + '\n'.join(lines[-80:]))
        append(results / 'games.csv', GAME_FIELDS, [row])
        finish_game(scratch, out, True)
        return row
    if getattr(args, 'attack_events', False) or getattr(args, 'keep_telemetry', False):
        diagnostic = results / 'diagnostics' / out.name / 'run.log'
        diagnostic.parent.mkdir(parents=True, exist_ok=True)
        diagnostic.write_text('\n'.join(lines) + '\n')
        if getattr(args, 'keep_telemetry', False):
            events = next(out.rglob('events.jsonl'), None)
            if events:
                shutil.copyfile(events, diagnostic.with_name('events.jsonl'))
    elif args.tier == 'smoke' and row['outcome'] == 'time_limit':
        (results / f'timeout-{out.name}.log').write_text('\n'.join(lines) + '\n')
    elif args.tier == 'smoke' and expectation(row) is False:
        (results / f'unexpected-{out.name}.log').write_text('\n'.join(lines) + '\n')
    # Placement scores (match_score): teams are entrants; in a campaign only the partner's side counts.
    ids = [int(h['house']) for h in houses]
    eliminated = {int(h['house']): float(h['eliminated_s']) for h in houses if h['alive'] == '0'}
    teams = {int(h['house']): int(h['team']) for h in houses}
    placing = match_score.score_game(ids, eliminated, args.draw_score, teams) if len(set(teams.values())) > 1 else {}
    house_rows = []
    for h in houses:
        number = int(h['house'])
        p = placing.get(number)
        house_rows.append({'id': game['id'], 'category': game['category'], 'cell': game['cell'],
                           'house': number, 'team': h['team'], 'code': code_of.get(number, 'enemy' if campaign else '?'),
                           'players': h['players'], 'alive': h['alive'], 'eliminated_s': h['eliminated_s'],
                           'kill_value': h['kill_value'], 'loss_value': h['loss_value'], 'structures': h['structures'],
                           'army_value': h['army_value'], 'army_units': h['army_units'], 'away_peak': h['away_peak'],
                           'sortie_minutes': h['sortie_minutes'],
                           'place': p.place if p else '', 'score': round(p.score, 4) if p else '',
                           'drawn': int(p.drawn) if p else '', 'start': h.get('start', ''),
                           'crush_kills': h.get('crush_kills', ''), 'credits': h.get('credits', ''),
                           'population': h.get('population', ''), 'land_value': h.get('land_value', ''),
                           'switch_activity': activity.get(h['house'], '')})
    samples = {}
    for line in lines:
        for marker in ('ELIMINATION_SAMPLE:', 'DUNECITY_AUDIT:', 'DUNECITY_ECONOMY:', 'DUNECITY_LANDMARKS:'):
            if marker in line:
                sample = parse(line, marker)
                sample.update(json.loads(sample.pop('economy', '{}')))
                samples.setdefault((sample['house'], sample['cycle']), {}).update(sample)
    metadata = {key: game[key] for key in ('id', 'category', 'cell', 'seed')}
    fleet_samples, refinery_samples = fleet_observations(lines)
    for key, sample in fleet_samples.items():
        samples.setdefault((str(key[0]), str(key[1])), {}).update(sample)
    append(results / 'refinery-samples.csv', REFINERY_FIELDS,
           [dict(metadata, **sample) for sample in refinery_samples])
    append(results / 'samples.csv', SAMPLE_FIELDS, [dict(metadata, **sample) for sample in samples.values()])
    if getattr(args, 'attack_events', False) or getattr(args, 'keep_telemetry', False):
        events = next(out.rglob('events.jsonl'), None)
        waves = []
        if events:
            for line in events.open(errors='replace'):
                event = json.loads(line)
                if event['event'] in ('ground_hunt', 'defence_response', 'base_scramble', 'army_recall'):
                    waves.append(dict(metadata, house=event['house'], event=event['event'], cycle=event['cycle'],
                                      members=event['data'].get('members', ''), value=event['data'].get('value', '')))
        append(results / 'waves.csv', WAVE_FIELDS, waves)
        append(results / 'campaign-ai.csv', CAMPAIGN_LOG_FIELDS,
               [dict(metadata, line=line[len('CAMPAIGN_AI: '):]) for line in lines if line.startswith('CAMPAIGN_AI: ')])
    append(results / 'houses.csv', HOUSE_FIELDS, house_rows)
    append(results / 'games.csv', GAME_FIELDS, [row])
    finish_game(scratch, out, False)
    return row


def build_probe(args, scratch):
    probe = scratch / 'probe'
    remove_tree(probe)
    subprocess.run([sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
                    '--output-dir', str(probe), '--scenario', '--skirmish', skirmish_spec(64, 'cy', 0),
                    '--scenario-sides', 'harkonnen:1:qBotEasy,atreides:2:qBotEasy', '--house', 'harkonnen',
                    '--local-spectator', '--minutes', '1', '--capture-mib', '256', '--no-ai-telemetry', '--build-only'],
                   cwd=root, check=True, capture_output=True, text=True)
    remove_tree(probe / 'profile')
    return probe_binary(probe)


def run(args):
    results = Path(args.results)
    if args.fresh:
        remove_tree(results)
    results.mkdir(parents=True, exist_ok=True)
    done = {r['id'] for r in read(results / 'games.csv') if not r['error']}
    if (results / 'games.csv').exists():
        # Failed games are retried: keep only the successful rows.
        kept = [r for r in read(results / 'games.csv') if not r['error']]
        (results / 'games.csv').unlink()
        append(results / 'games.csv', GAME_FIELDS, kept)
    todo = [g for g in schedule(args) if g['id'] not in done]
    print(f'{len(todo)} games to play ({len(done)} already in games.csv)', flush=True)
    if todo:
        require_free_space()
        with scratch_dir('scenario-matrix', args.scratch) as scratch:
            binary = build_probe(args, scratch)
            started = time.time()
            with ThreadPoolExecutor(max_workers=args.jobs) as pool:
                futures = [pool.submit(play, args, scratch, binary, g) for g in todo]
                for count, future in enumerate(as_completed(futures), 1):
                    row = future.result()
                    print(f'[{count}/{len(todo)} {round(time.time() - started)} s] {row["id"]} -> '
                          f'{outcome_label(row)} {row["winner"]} ({row["minutes"]} min, {row["wall_s"]} s wall)'
                          f'{" " + row["error"] if row["error"] else ""}', flush=True)
    if getattr(args, 'genome', None) and not genome_qualification.check_run(args):
        sys.exit(1)
    if args.tier == 'controls':
        rows = {row['id']: row for row in read(results / 'games.csv')}
        problems = [game['id'] for game in schedule(args)
                    if game['id'] not in rows or rows[game['id']]['error'] or not rows[game['id']]['digest']]
        if problems:
            raise SystemExit('Incomplete control games: ' + ', '.join(problems))
        return  # Time limits, especially no-spice #13, are compared with native, not smoke failures.
    if args.tier == 'smoke' or getattr(args, 'check', False):
        sys.exit(0 if smoke_checks(args, results) else 1)


# ---- Checks and report ------------------------------------------------------------------

def outcome_label(row):
    # An observed match has no house of its own: its outcome is "decided" (older rows: the
    # anchor house's raw "lost"), so the winning team is the result.
    if row['category'] != 'campaign' and row['winner_team'] not in ('', '0', '-1'):
        return f'team {row["winner_team"]} won'
    return row['outcome'] or '?'


def expectation(game_row):
    """True / False if the game has an expected result, None otherwise."""
    expect = game_row['expect'].split(':') if game_row['expect'] else []
    if not expect or game_row['error']:
        return None
    if expect[0] == 'campaign_won':
        return game_row['outcome'] == 'won'
    if expect[0] == 'exhausted':
        audit = json.loads(game_row.get('endgame_audit') or '{}')
        expected_houses = {str(HOUSE_NUMBERS[side.split(':')[0]]) for side in game_row['sides'].split()}
        return (game_row['outcome'] == 'time_limit' and set(audit) == expected_houses
                and all(row.get('exhausted') == '1' and row.get('idle_ready') == '0'
                        and row.get('held_repairs') == '0' for row in audit.values()))
    team = expect[1]
    if expect[0] == 'wins':
        within = float(expect[2]) if len(expect) > 2 else None
        return game_row['winner_team'] == team and (within is None or float(game_row['minutes']) <= within)
    if expect[0] == 'loses':
        return game_row['winner_team'] not in ('', '0', '-1', team)
    raise ValueError(game_row['expect'])


def flags(game, houses):
    """Problems of one game: crash, time-out, no elimination, idle houses, campaign not finished."""
    out = []
    if game['error']:
        return [f'crash ({game["error"]})']
    minutes = float(game['minutes'] or 0)
    if game['category'] == 'campaign':
        if game['outcome'] == 'time_limit':
            out.append('campaign not finished')
        elif game['outcome'] == 'lost':
            out.append('campaign lost')
        partner = [h for h in houses if h['team'] == '1']
        if game['outcome'] != 'won' and minutes >= IDLE_MINUTES and partner and all(
                h['sortie_minutes'] == '0' and h['kill_value'] == '0' for h in partner):
            out.append('partner idle')
        return out
    if game['winner_team'] == '0' and game['expect'] != 'exhausted':
        out.append('time-out')
    if game['expect'] == 'exhausted' and expectation(game) is not True:
        out.append('not a genuine audited exhaustion')
    if len(houses) > 2 and game['eliminations'] == '0':
        out.append('nobody eliminated')
    for h in houses:
        lasted = minutes if h['alive'] == '1' else float(h['eliminated_s']) / 60
        if lasted >= IDLE_MINUTES and h['sortie_minutes'] == '0' and h['kill_value'] == '0':
            out.append(f'{h["code"]} idle')
    return out


def wilson(k, n):
    if n == 0:
        return (0.0, 0.0)
    z = 1.96
    p = k / n
    centre = (p + z * z / (2 * n)) / (1 + z * z / n)
    half = z * ((p * (1 - p) / n + z * z / (4 * n * n)) ** 0.5) / (1 + z * z / n)
    return (max(0.0, centre - half), min(1.0, centre + half))


def load(dirs):
    games, houses = {}, defaultdict(list)
    for d in dirs:
        for row in read(Path(d) / 'games.csv'):
            if row['id'] not in games or games[row['id']]['error']:
                games[row['id']] = row
        for row in read(Path(d) / 'houses.csv'):
            houses[row['id']].append(row)
    # A replayed game appears once per run; houses rows of the latest run only.
    for key, rows in houses.items():
        seen = {}
        for row in rows:
            seen[row['house']] = row
        houses[key] = list(seen.values())
    # Expectations as the matrix defines them now (a row keeps the one it was played with).
    current = {}
    for tier in ('smoke', 'full'):
        plan = argparse.Namespace(tier=tier, categories=None, seeds_per_cell=None, shard=None, ladder_seeds=LADDER_SEEDS,
                                  team_seeds=TEAM_SEEDS)
        current.update({g['id']: ':'.join(str(x) for x in g['expect']) if g['expect'] else '' for g in schedule(plan)})
    for gid, row in games.items():
        row['expect'] = current.get(gid, row['expect'])
    return games, houses


def replay_problem(original, replay):
    """Why a '#replay' game fails to prove determinism, or None when both final digests match.

    A game that never printed its final digest records an empty one, and two empty digests
    must not pass as a reproduced game."""
    if original is None:
        return 'replay has no original game'
    if not original['digest'] or not replay['digest']:
        return (f'replay check has no final digest (original {original["digest"] or "missing"}, '
                f'replay {replay["digest"] or "missing"})')
    if original['digest'] != replay['digest']:
        return f'replay diverged: final digest {replay["digest"]} != {original["digest"]}'
    return None


def smoke_checks(args, results):
    games, houses = load([results])
    ok = True
    print('\nScenario matrix smoke checks:')
    for gid, game in sorted(games.items()):
        hs = houses.get(gid, [])
        problems = []
        if game['error']:
            problems.append(f'crash ({game["error"]})')
        else:
            if expectation(game) is False:
                problems.append(f'expected {game["expect"]}, got winner team {game["winner_team"]} '
                                f'({outcome_label(game)}, {game["minutes"]} min)')
            if game['category'] == 'campaign':
                if game['outcome'] != 'won' and float(game['minutes']) < 5:
                    problems.append('campaign ended before 5 minutes without a win')
            else:
                if game['winner_team'] == '0' and game['expect'] != 'exhausted':
                    problems.append('nobody won (time-out)')
                if len(hs) > 2 and game['eliminations'] == '0':
                    problems.append('nobody eliminated')
                sortied = sum(1 for h in hs if h['sortie_minutes'] != '0' or h['kill_value'] != '0')
                if sortied < 2:
                    problems.append(f'only {sortied} house(s) left base or killed anything')
        if gid.endswith('#replay'):
            problem = replay_problem(games.get(gid[:-len('#replay')]), game)
            if problem:
                problems.append(problem)
        ok &= not problems
        print(f'  {"PASS" if not problems else "FAIL"} {gid}: {outcome_label(game)} {game["winner"]} '
              f'{game["minutes"]} min{"; " + "; ".join(problems) if problems else ""}')
    expected = len(schedule(args))
    if len(games) != expected:
        print(f'  FAIL: {len(games)} games recorded, {expected} scheduled')
        ok = False
    print('scenario matrix smoke: ' + ('PASS' if ok else 'FAIL'))
    return ok


def fmt_ci(values, seed=1):
    if not values:
        return '-'
    low, high = match_score.bootstrap(values, seed)
    return f'{statistics.mean(values):+.2f} [{low:+.2f}, {high:+.2f}]'


def report(args):
    games, houses = load(args.report_dirs)
    if not games:
        raise SystemExit('No games in ' + ', '.join(args.report_dirs))
    print(f'# AI scenario matrix: {len(games)} games\n')
    print(match_score.describe('placement', args.draw_score, 0) + '\n')
    problems = []
    for category in CATEGORIES:
        rows = [g for g in games.values() if g['category'] == category]
        if not rows:
            continue
        print(f'## {category}\n')
        if category == 'campaign':
            campaign_report(rows, houses, problems)
            continue
        print('| Cell | Games | Decided | Winners (team codes) | Mean min | Expected | Check | Flags |')
        print('|---|---|---|---|---|---|---|---|')
        by_cell = defaultdict(list)
        for g in rows:
            by_cell[g['cell']].append(g)
        for cell, gs in by_cell.items():
            ok = [g for g in gs if not g['error']]
            decided = [g for g in ok if g['winner_team'] not in ('', '0', '-1')]
            winners = defaultdict(int)
            for g in decided:
                winners[f'T{g["winner_team"]} {g["winner"]}'] += 1
            checks = [expectation(g) for g in ok]
            checks = [c for c in checks if c is not None]
            expect = gs[0]['expect']
            if checks:
                k, n = sum(checks), len(checks)
                low, high = wilson(k, n)
                check = f'{k}/{n} [{low:.2f}-{high:.2f}]'
                if high < 0.5:
                    problems.append(f'{category} {cell}: expectation {expect} inverted ({k}/{n})')
                elif k < n:
                    problems.append(f'{category} {cell}: expectation {expect} missed in {n - k}/{n}')
            else:
                check = '-'
            game_flags = defaultdict(int)
            for g in gs:
                for f in flags(g, houses.get(g['id'], [])):
                    game_flags[f] += 1
            if len(decided) == 0 and ok:
                problems.append(f'{category} {cell}: every game a time-out')
            for f, count in game_flags.items():
                if f.startswith('crash') or f.endswith('idle'):
                    problems.append(f'{category} {cell}: {f} in {count}/{len(gs)}')
            mean_min = statistics.mean(float(g['minutes']) for g in ok) if ok else 0
            print(f'| {cell} | {len(gs)} | {len(decided)}/{len(ok)} | '
                  f'{", ".join(f"{w} {c}" for w, c in sorted(winners.items())) or "-"} | {mean_min:.1f} | '
                  f'{expect.replace(":", " ") or "-"} | {check} | '
                  f'{", ".join(f"{f} {c}" for f, c in sorted(game_flags.items())) or "-"} |')
        print()
        if category in ('skirmish', 'cy', 'mp', 'team'):
            class_table(rows, houses)
        if category == 'ladder':
            ladder_table(rows, houses, problems)
        if category == 'team':
            team_table(rows, houses, problems)
    print('## Problems\n')
    for p in problems or ['none']:
        print(f'- {p}')


def class_table(rows, houses):
    scores = defaultdict(list)
    for g in rows:
        if g['error']:
            continue
        for h in houses.get(g['id'], []):
            if h['score'] != '':
                scores[h['code']].append(float(h['score']))
    print('Placement score by controller (all games of the category; teams are entrants):\n')
    print('| Controller | Houses | Mean score [95% CI] |')
    print('|---|---|---|')
    for code in sorted(scores, key=lambda c: -statistics.mean(scores[c])):
        print(f'| {code} ({CLASSES.get(code, code)}) | {len(scores[code])} | {fmt_ci(scores[code])} |')
    means = {c: statistics.mean(v) for c, v in scores.items() if c in QUANTBOT_ORDER}
    order = [c for c in QUANTBOT_ORDER if c in means]
    holds = all(means[a] >= means[b] for a, b in zip(order, order[1:]))
    print(f'\nQuantBot order {" > ".join(order)} by mean score: {"holds" if holds else "INVERTED"}\n')


def ladder_table(rows, houses, problems):
    print('Ladder (stronger side\'s placement score; the order holds when the interval is above 0). The '
          'interval resamples seeds: the two games of a seed (houses swapped) count as one mean. The long '
          'maps (`long-*`: 128x128 and 160x160, 75/90 minutes) decide; the short maps are reported only.\n')
    print('| Pair | Map | Games | Strong W-L-T | Strong score [95% CI] | Order | Mean / max minutes '
          '| Strong wins as Harkonnen / Atreides |')
    print('|---|---|---|---|---|---|---|---|')
    by_pair = defaultdict(list)
    for g in rows:
        if g['error']:
            continue
        name = g['cell'].split('/')[0]
        strong, _, weak, map_name = name.split('-', 3)
        by_pair[(f'{strong} v {weak}', map_name)].append(g)
        by_pair[(f'{strong} v {weak}', 'long maps' if map_name.startswith('long-') else 'short maps')].append(g)
    for (pair, map_name), gs in sorted(by_pair.items()):
        strong = pair.split()[0]
        per_seed = defaultdict(list)
        as_house = defaultdict(lambda: [0, 0])
        for g in gs:
            for h in houses.get(g['id'], []):
                if h['code'] != strong:
                    continue
                per_seed[(g['cell'], g['seed'])].append(float(h['score']))
                house = next((key for key, number in HOUSE_NUMBERS.items() if str(number) == h['house']), h['house'])
                as_house[house][1] += 1
                as_house[house][0] += g['winner_team'] == '1'
        scores = [statistics.mean(s) for s in per_seed.values()]
        w = sum(1 for g in gs if g['winner_team'] == '1')
        t = sum(1 for g in gs if g['winner_team'] == '0')
        low, _ = match_score.bootstrap(scores, 1) if scores else (0, 0)
        holds = 'holds' if low > 0 else ('INVERTED' if statistics.mean(scores) < 0 else 'not shown') if scores else '-'
        if map_name == 'long maps' and holds != 'holds':
            problems.append(f'ladder {pair}: order {holds} on the long maps (strong score {fmt_ci(scores)})')
        minutes = [float(g['minutes']) for g in gs if g['minutes']]
        length = f'{statistics.mean(minutes):.1f} / {max(minutes):.0f}' if minutes else '-'
        sides = ' / '.join(f'{as_house[h][0]}/{as_house[h][1]}' for h in ('harkonnen', 'atreides'))
        print(f'| {pair} | {map_name} | {len(gs)} | {w}-{len(gs) - w - t}-{t} | {fmt_ci(scores)} | {holds} '
              f'| {length} | {sides} |')
    print()


def team_table(rows, houses, problems):
    print('Team games (the Hard team\'s placement score; the interval resamples seeds: the two games of a seed, '
          'one from each set of starts, count as one mean):\n')
    print('| Format | Games | Hard W-L-T | Hard score [95% CI] | Order | Mean minutes |')
    print('|---|---|---|---|---|---|')
    groups = defaultdict(list)
    for g in rows:
        if g['error']:
            continue
        name, mod = g['cell'].split('/')
        fmt = name.split('-')[0]
        groups[(fmt, mod)].append(g)
        groups[(fmt, 'all')].append(g)
    for (fmt, mod), gs in sorted(groups.items()):
        per_seed = defaultdict(list)
        w = t = 0
        for g in gs:
            hard = [h for h in houses.get(g['id'], []) if h['code'] == 'QH']
            if not hard:
                continue
            per_seed[(g['cell'], g['seed'])].append(float(hard[0]['score']))
            w += g['winner_team'] == hard[0]['team']
            t += g['winner_team'] == '0'
        scores = [statistics.mean(s) for s in per_seed.values()]
        if not scores:
            continue
        low, _ = match_score.bootstrap(scores, 1)
        holds = 'holds' if low > 0 else 'INVERTED' if statistics.mean(scores) < 0 else 'not shown'
        if mod == 'all' and holds != 'holds':
            problems.append(f'team {fmt}: Hard team {holds} against Medium (score {fmt_ci(scores)})')
        minutes = [float(g['minutes']) for g in gs if g['minutes']]
        print(f'| {fmt} {mod} | {len(gs)} | {w}-{len(gs) - w - t}-{t} | {fmt_ci(scores)} | {holds} '
              f'| {statistics.mean(minutes) if minutes else 0:.1f} |')
    print()


def subject_score(game, houses, draw_score=match_score.DRAW_SCORE):
    """The A/B subject's score: the stronger ladder side, the team category's Hard team,
    or the campaign partner (mission win/loss and the same negative draw as other duels)."""
    if game['error']:
        return None
    if game['category'] == 'campaign':
        return match_score.duel(game['outcome'] == 'won', game['outcome'] == 'lost', draw_score)[0].score
    name = game['cell'].split('/')[0]
    code = name.split('-')[0] if game['category'] == 'ladder' else 'QH' if game['category'] == 'team' else None
    scores = [float(h['score']) for h in houses if h['code'] == code and h['score'] != '']
    return scores[0] if code and scores else None


def compare(args):
    """Paired A/B (AGENTS.md "AI test games"): the same game ids in a control and a candidate run
    (e.g. --style); each seed's games (both sides or both sets of starts) count as one mean, and the
    candidate is better where the 95% interval of the paired difference is above 0."""
    control, candidate = (load([d]) for d in args.compare_dirs)
    groups = defaultdict(lambda: defaultdict(lambda: [[], []]))
    timeouts = defaultdict(lambda: [0, 0])
    for gid, game in candidate[0].items():
        if gid not in control[0]:
            continue
        a = subject_score(control[0][gid], control[1].get(gid, []), args.draw_score)
        b = subject_score(game, candidate[1].get(gid, []), args.draw_score)
        if a is None or b is None:
            continue
        name, mod = game['cell'].split('/')
        if game['category'] == 'ladder':
            strong, _, weak, map_name = name.split('-', 3)
            pair = f'{strong} v {weak}'
            labels = (f'{game["category"]} {pair} {map_name} {mod}',
                      f'{game["category"]} {pair} {"long" if map_name.startswith("long-") else "short"} maps')
        elif game['category'] == 'team':
            labels = (f'team {name.split("-")[0]} {mod}', f'team {name.split("-")[0]}')
        else:
            labels = (f'{game["category"]} {mod}', game['category'])
        # Campaign seeds can repeat across different houses and missions; those are independent
        # games, not the two starting sides of one seed as in the ladder/team categories.
        seed_key = (game['cell'], game['seed'], game['map'] if game['category'] == 'campaign' else '')
        for label in labels:
            groups[label][seed_key][0].append(a)
            groups[label][seed_key][1].append(b)
            timeouts[label][0] += control[0][gid]['outcome'] == 'time_limit'
            timeouts[label][1] += game['outcome'] == 'time_limit'
    print(f'# Paired A/B: control {args.compare_dirs[0]}, candidate {args.compare_dirs[1]}\n')
    print('| Group | Games | Seeds | Control | Candidate | Difference [95% CI] | Verdict | Time-outs control / candidate |')
    print('|---|---|---|---|---|---|---|---|')
    for label in sorted(groups):
        seeds = groups[label]
        ctl = [statistics.mean(v[0]) for v in seeds.values()]
        cnd = [statistics.mean(v[1]) for v in seeds.values()]
        diff = [b - a for a, b in zip(ctl, cnd)]
        low, high = match_score.bootstrap(diff, 1)
        verdict = 'better' if low > 0 else 'worse' if high < 0 else 'not shown'
        games = sum(len(v[0]) for v in seeds.values())
        print(f'| {label} | {games} | {len(seeds)} | {statistics.mean(ctl):+.2f} | {statistics.mean(cnd):+.2f} | '
              f'{statistics.mean(diff):+.2f} [{low:+.2f}, {high:+.2f}] | {verdict} | '
              f'{timeouts[label][0]} / {timeouts[label][1]} |')


def campaign_report(rows, houses, problems):
    print('| Mod | Mode | Player/support | Enemy | Missions | Won | Lost | Not finished | Crash | Win by conquest/quota '
          '| Mean min (won) | Triggers fired |')
    print('|---|---|---|---|---|---|---|---|---|---|---|---|')
    by_cell = defaultdict(list)
    for g in rows:
        by_cell[g['cell']].append(g)
    for cell, gs in sorted(by_cell.items()):
        _, mod = cell.split('/')
        sides = [side.rsplit(':', 1)[-1] for side in gs[0]['sides'].split()]
        partner = CLASSES.get(sides[0], sides[0])
        enemy = CLASSES.get(sides[-1], sides[-1])
        if enemy == 'CampaignAIPlayer':
            enemy += {'on': ' (original rules', 'off': ' (legacy controller'}.get(
                'on' if '-campaign-ai-original' in cell else 'off' if '-campaign-ai-legacy' in cell else '',
                ' (build default') + '; not QuantBot)'
        mode = gs[0].get('campaign_mode') or 'full (historical)'
        ok = [g for g in gs if not g['error']]
        won = [g for g in ok if g['outcome'] == 'won']
        types = defaultdict(int)
        for g in won:
            types[g['win_type']] += 1
        fired = sum(int(g['fired'] or 0) for g in ok)
        mean_won = statistics.mean(float(g['minutes']) for g in won) if won else 0
        print(f'| {mod} | {mode} | {partner} | {enemy} | {len(gs)} | {len(won)} | {sum(g["outcome"] == "lost" for g in ok)} | '
              f'{sum(g["outcome"] == "time_limit" for g in ok)} | {len(gs) - len(ok)} | '
              f'{types["conquest"]}/{types["quota"]} | {mean_won:.1f} | {fired} |')
        for g in gs:
            if g['error']:
                problems.append(f'campaign {g["id"]}: crash ({g["error"]})')
            elif g['expect'] == 'campaign_won' and g['outcome'] != 'won':
                problems.append(f'campaign {g["id"]}: {partner} {g["outcome"]} at {g["minutes"]} min')
    print()
    # Per required mission: losses and unfinished games are never counted as wins.
    print('Required campaign missions (W won, L lost, T not finished, X crash; q = quota win):\n')
    grid = defaultdict(str)
    for g in rows:
        cell = g['cell']
        if g['expect'] != 'campaign_won':
            continue
        house, mission = g['id'].split('/')[3].split('-m')
        mark = 'X' if g['error'] else {'won': 'W', 'lost': 'L', 'time_limit': 'T'}.get(g['outcome'], '?')
        if mark == 'W' and g['win_type'] == 'quota':
            mark += g['win_type'][0]
        grid[(cell, house, int(mission))] += mark
    missions = sorted({m for _, _, m in grid})
    if missions:
        print('| Cell | House | ' + ' | '.join(f'm{m}' for m in missions) + ' |')
        print('|---|---|' + '---|' * len(missions))
        for cell in sorted({cell for cell, _, _ in grid}):
            for house in ('atreides', 'harkonnen', 'ordos'):
                if any((cell, house, m) in grid for m in missions):
                    print(f'| {cell} | {house} | ' + ' | '.join(grid.get((cell, house, m), '') for m in missions) + ' |')
        print()


def shard(text):
    k, n = (int(x) for x in text.split('/'))
    if not 1 <= k <= n:
        raise argparse.ArgumentTypeError('--shard K/N with 1 <= K <= N')
    return k, n


parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument('--tier', choices=('smoke', 'full', 'controls'), default='full')
parser.add_argument('--build-dir', default=str(root / 'build-int'))
parser.add_argument('--results', help='Directory for games.csv and houses.csv (games already there are skipped)')
parser.add_argument('--scratch', help='Directory for the probe binary and the (deleted) run directories '
                                      '(default: leased agent scratch, removed after a successful batch)')
parser.add_argument('--categories', nargs='+', choices=CATEGORIES, help='Only these categories')
parser.add_argument('--seeds-per-cell', type=int, help='Full tier: at most this many seeds per cell')
parser.add_argument('--city-strength', nargs='+', type=float,
                    help='citycampaign: also play each mission at these enemy-strength multipliers (generated '
                         'variants of the shipped map: enemy credits x S, grace period / S); cells gain -sS')
parser.add_argument('--city-variant', nargs='+',
                    help='citycampaign: also play each mission as these generated variants, e.g. s1.5g2w1.5: enemy '
                         'strength x1.5, population/treasury goals x2, grace period x1.5; cells gain -SPEC')
parser.add_argument('--city-missions', nargs='+', type=int, choices=range(1, 11),
                    help='citycampaign: only these DuneCity campaign missions (default all ten)')
parser.add_argument('--campaign-seeds', nargs='+', type=int,
                    help='Explicit fresh campaign seeds, shared across selected missions; default retains '
                         'the fixed campaign gate seeds. Does not alter non-campaign games.')
parser.add_argument('--enemy-difficulty', choices=tuple(DIFFICULTY.values()), default='easy',
                    help='Campaign enemy QuantBot difficulty, explicit in commands, rosters and result IDs')
parser.add_argument('--campaign-mode', choices=('full', 'single'), default='full',
                    help='Authored missions through the Full campaign or Single mission setup; objectives stay native')
parser.add_argument('--minutes', type=int, choices=range(1, 481),
                    help='Diagnostic duration override for selected games; normal cell limits stay unchanged')
parser.add_argument('--cells', help='Only cells whose category/name/mod matches this regular expression')
parser.add_argument('--cases', help='Only scheduled game IDs matching this regular expression (diagnostic subset)')
parser.add_argument('--case-manifest', type=Path, help='Frozen authored campaign research cases (no schedule expansion)')
parser.add_argument('--helper-style', help='Apply a treatment only to the human house QuantBot helper')
parser.add_argument('--seat-style', help='Non-campaign control experiment: config overlay on the first QuantBot seat only')
parser.add_argument('--control-diagnostics', action='store_true',
                    help='Observed handmade-map study, never a controls gate; every comparison arm must use it')
parser.add_argument('--control-seeds', type=int, nargs='+',
                    help='Diagnostic controls only: explicit fresh seeds instead of fixed gate seeds')
parser.add_argument('--control-mod', choices=('vanilla', 'dunecity'),
                    help='Diagnostic controls only: play the selected handmade maps in this mod')
parser.add_argument('--campaign-ai-only', action='store_true',
                    help='Diagnostic: play the vanilla campaign cell without the idle human seat, so its '
                         'Brutal QuantBot is the only player-side house; never gate evidence. The default '
                         'is the real setup, an idle human with QuantBot AI support (#human-partner IDs)')
parser.add_argument('--game-options', type=Path,
                    help='Overlay this INI after each cell\'s own game options; use a distinct results '
                         'directory for each comparison arm')
parser.add_argument('--ladder-seeds', type=int, default=LADDER_SEEDS,
                    help='Full tier: seeds per long ladder cell (4 long maps, both houses; 18 = 144 games per '
                         'pair; the short maps get half)')
parser.add_argument('--team-seeds', type=int, default=TEAM_SEEDS,
                    help='Full tier: seeds per team cell (2v2/3v3 Hard v Medium, two mods, both sets of starts; '
                         '12 = 48 games per format)')
parser.add_argument('--aaa-seeds', type=int,
                    help='Full tier: seeds per All against Atreides cell (the mandatory six, then generated ones)')
parser.add_argument('--shard', type=shard, help='K/N: play every N-th scheduled game starting with the K-th')
parser.add_argument('--jobs', type=int, default=3, help='Games played in parallel')
parser.add_argument('--wall-timeout', type=int, default=1800, help='Wall seconds per game')
parser.add_argument('--fresh', action='store_true', help='Delete --results first (ctest)')
parser.add_argument('--check', action='store_true', help='Enforce per-game expectations for the selected full-tier cells')
parser.add_argument('--economy-samples', action='store_true',
                    help='Retain read-only city economy diagnostics in samples.csv')
parser.add_argument('--attack-events', action='store_true',
                    help='Retain ground attack/defence events in waves.csv and raw engine logs in diagnostics/')
parser.add_argument('--keep-telemetry', action='store_true',
                    help='Retain the complete AI events.jsonl alongside --attack-events diagnostics')
parser.add_argument('--list', action='store_true', help='Print the scheduled games and exit')
parser.add_argument('--list-json', action='store_true', help='Print the exact scheduled setup as JSON and exit')
parser.add_argument('--report', dest='report_dirs', nargs='+', metavar='RESULTS',
                    help='Print the summary table of these results directories')
parser.add_argument('--draw-score', type=match_score.check_draw_score, default=match_score.DRAW_SCORE)
parser.add_argument('--style', help='A play style (tests/ai/play-styles/<style>.ini): the on arm of a candidate config '
                                    'switch; compare with a run without it (same seeds). Every QuantBot plays by it, '
                                    'except in --tier controls, where only the Brutal candidate seat does')
parser.add_argument('--compare', dest='compare_dirs', nargs=2, metavar=('CONTROL', 'CANDIDATE'),
                    help='Paired A/B of two results directories over their common game ids (ladder: the stronger '
                         'side; team: the Hard team; campaign: the required player/partner won)')
parser.add_argument('--manifest-b64', help='Inline genome manifest for candidate-specific mandatory AllAgainst gates')
parser.add_argument('--genome', help='Actual candidate id; overrides only the Brutal Atreides, never allied Hard opponents')
parser.add_argument('--qualification-source', help='Exact full candidate source SHA; stale/default receipts cannot qualify')
parser.add_argument('--qualification-smoke', action='store_true',
                    help='Exercise one original native seed without qualifying; resume full gates without this flag')
parser.add_argument('--phase-minutes', type=int, nargs=3, default=[0, 10, 20], metavar=('OPEN', 'MID', 'LATE'))
args = parser.parse_args()
if args.compare_dirs:
    compare(args)
elif args.report_dirs:
    report(args)
elif args.list_json:
    print(json.dumps(schedule(args), default=str))
elif args.list:
    plan = schedule(args)
    for g in plan:
        print(g['id'], g['map'], ' '.join(f'{h}:{t}:{c}' for h, t, c in g['sides']))
    counts = defaultdict(int)
    for g in plan:
        counts[g['category']] += 1
    print(f'{len(plan)} games: ' + ', '.join(f'{c} {n}' for c, n in counts.items()))
elif not args.results:
    parser.error('--results is required to play games')
else:
    run(args)
