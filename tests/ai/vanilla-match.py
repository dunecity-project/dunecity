#!/usr/bin/env python3
"""Vanilla matches from a Construction Yard start (docs/formations.md, "Scenario tests").

The game Stefan plays: the vanilla mod, a bundled multiplayer map file started as the custom-game
lobby starts it (the map's own MCV or Construction Yard, starting units and credits, its tech
level, the lobby's default game options), every house on its own team. Each house is a QuantBot
of --difficulty with a duel label's test-only force flags (none = the rules before protocol 78,
none+BWFCQ = the 1.0.844 default; formation-duel.py lists the flags) or, with the label "ai", the
classic AI Player (Hard). The engine assigns the start positions from the match seed, so a 1v1
plays every seed twice with the two labels swapped between the same two houses: house, start
and map differences cancel within the pair.

Modes:
  --pairs x:y        1v1 on every --maps entry and seed (house pair cycled by seed, or
                     --all-houses), both label assignments.
  --ffa x,y          free-for-all: half the houses per label, every balanced assignment per seed.
  --ffa a,b,c,d      one label per house: rotations so each label plays every house.
  --ffa x            one label for every house: one self-play game per map and seed.
  --houses H [...]   with --ffa: these playing houses, in slot order (default Harkonnen, Atreides,
                     Ordos, Sardaukar). All six houses give genuine six-player self-play.
  --tech N [N ...]   1v1 at each of these tech levels: a copy of every map with [BASIC] TechLevel=N
                     (the lobby starts a map at its own tech level; games.csv names it <map>@t<N>).

Maps: a bundled multiplayer map (MAPS or a file stem), or rs<size>-<mod> (e.g. rs160-dunecity,
rs160-vanilla): a generated multiplayer Random Skirmish map with one start per house, each a
Fortress with a 20,000-credit army and in DuneCity a 40,000 city (Rock High, Spice Medium) -
Stefan's 4P DuneCity free-for-all - from the seed (map seed and match seed), played in that mod
with --game-options (default his options, tests/performance/data/stefan-game-options.ini).
A bundled map plays the harness default mod (vanilla, no city) unless --map-mod names one:
--map-mod dunecity --houses harkonnen sardaukar neutral --maps 3waysplit is Stefan's 3P city game.

Army role metrics may be unavailable in observer-only samples (roles_measured=0 or negative
role values). Reports show those reserve metrics as unmeasured, retaining raw position statistics.

Labels: as formation-duel.py, plus "default" (the configured rules), a test-only play style
suffix @style (tests/ai/play-styles/<style>.ini, docs/ai-play-styles.md), e.g. default@rush, and a
strategy suffix #random or #<Mix>-<Tempo>[-fixed], e.g. default#QuadMass-Swarm (houses.csv records
the strategy each house played).
The harness-only suffix default@infantry-vN selects ObjectData before map objects exist:
0 preserves loaded data (current Soldier30), 7 is the Soldier60 control, 1/2/3/6 are candidates.
Every seat must name its arm. One candidate and three controls rotate through all four
Air houses for every seed9461-9484, paired with same-seed all-v7 games. Startup tables,
actual combat/movement effects and exact native/source/options/map identities are retained
in infantry-balance-data.csv and infantry-balance.csv. Current Air switches and city
All Units/Garrisoning and Capturing defaults remain enabled, identical in every arm.

Each game appends a row to games.csv, its houses to houses.csv (with the starting mix each QuantBot
played, start_mix, from its QUANTBOT_STRATEGY line), a per-minute sample of every house (credits,
army, harvesters, structures, factories, kill and loss value) to samples.csv, where each house's
army stands each minute (FFA_ARMY_SAMPLE: inside or outside its base, per QuantBot role, at the
bundle or perimeter, the outnumbered verdict) to army.csv, its waves to waves.csv and the
composition per unit-mix slot every 10 game minutes and at the end (value built, lost and
standing, combat reward; docs/ai-play-styles.md, section 8) to mix.csv and every Saboteur's release,
sabotage or loss to saboteurs.csv, every building a QuantBot placed (with the gap to the nearest
enemy building) to placements.csv, and InfantryBeachhead's per-minute rock and beachhead counts
(INFANTRY_BEACHHEAD_STATE) to beachhead_state.csv and its missions and orders (INFANTRY_BEACHHEAD) to
beachhead.csv; the run directory is
deleted straight away and games already in games.csv are skipped. --report prints the tables
used in docs/formations.md, scored by tests/ai/match_score.py (placement score, time-outs
negative, verdict on the paired difference; --scoring legacy for the old rule).
"""
import argparse
import configparser
import csv
import itertools
import hashlib
import json
import re
import shutil
import statistics
import subprocess
import os
import sys
import threading
import time
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import finish_game, probe_binary, require_free_space, scratch_dir  # noqa: E402
sys.path.insert(0, str(root / 'tests/menu'))
from probe_fixture import file_hash  # noqa: E402
import activation  # noqa: E402
import match_score  # noqa: E402

MAP_DIR = root / 'data/maps/multiplayer'
# Short names of the bundled maps used by the scenario tests (any other file stem in MAP_DIR
# also works: the part after the last ' - ', lower case, spaces as hyphens, e.g. face-off).
MAPS = {
    'habbanya-penny': '2P - 128x128 - 1v1 - Habbanya-Penny.ini',
    'ergun-sahij': '2P - 128x64 - 1v1 - Ergun-Sahij.ini',
    'tuono-soolin': '2P - 51x128 - 1v1 - Tuono-Soolin.ini',
    'sihaya-pip': '2P - 128x31 - 1v1 - Sihaya-Pip.ini',
    'x-factor': '2P - 32x32 - X-Factor.ini',
}
HOUSE_NUMBERS = {'harkonnen': 0, 'atreides': 1, 'ordos': 2, 'fremen': 3, 'sardaukar': 4, 'mercenary': 5,
                 'neutral': 6, 'rebels': 7}
HOUSE_PAIRS = (('atreides', 'harkonnen'), ('ordos', 'atreides'), ('harkonnen', 'ordos'))
FFA_HOUSES = ('harkonnen', 'atreides', 'ordos', 'sardaukar')
KEY = ('tag', 'difficulty', 'map', 'seed', 'sides')
GAME_FIELDS = KEY + ('players', 'winner', 'winner_label', 'end_s', 'waves', 'wall_s', 'error', 'probe_hash')
DUEL_HOUSE_FIELDS = ('alive', 'kill_value', 'loss_value', 'structures_destroyed', 'units_destroyed', 'structures',
                     'army_value', 'army_units', 'home_kill', 'home_loss', 'focus', 'converges', 'bundle_orders',
                     'gate_holds', 'gate_timeouts', 'raid_orders', 'turret_targets', 'press_on_orders',
                     'finish_waves', 'fortified_holds', 'sonic_retargets', 'surplus_peak', 'siege_orders',
                     'siege_holds', 'assault_holds', 'assault_waves',
                     'airlift_rear', 'airlift_flank', 'airlift_retreats', 'airlift_retreat_units', 'airlift_rescues', 'airlift_strikes',
                     'airlift_ordered', 'airlift_lifted', 'airlift_landed', 'airlift_lost', 'airlift_lost_waiting', 'airlift_cancelled', 'carryalls',
                     'carryalls_built', 'carryalls_lost', 'airlift_no_front', 'airlift_no_trip', 'airlift_no_carryalls', 'airlift_no_group', 'airlift_no_point',
                'airlift_defeat_passes', 'airlift_retreat_no_carryall', 'airlift_retreat_no_fighter', 'airlift_rescues_damaged',
                'airlift_rescues_alone', 'airlift_ferried', 'airlift_squad_retreats', 'airlift_harvester_raids', 'airlift_perimeter_raids',
                'airlift_raid_units', 'airlift_raid_retargets', 'airlift_raid_no_target', 'airlift_raid_no_group',
                'airlift_raid_no_carryall', 'airlift_base_defence', 'airlift_harvester_defence',
                'waves_launched', 'wave_limit_bps', 'strike_holds', 'strike_threshold', 'strike_caps', 'strike_timeouts',
                'strikes_scored', 'strike_successes', 'strike_size', 'military_limit', 'strategy')
HOUSE_ROW_FIELDS = KEY + ('slot', 'house', 'label', 'eliminated_s', 'place') + DUEL_HOUSE_FIELDS + ('start_mix',)
SAMPLE_FIELDS = ('minute', 'credits', 'army_value', 'army_units', 'harvesters', 'structures', 'factories',
                 'kill_value', 'loss_value', 'alive', 'crush_kills')
MIX_FIELDS = ('minute', 'final', 'built', 'lost', 'army', 'reward')
MIX_ROW_FIELDS = KEY + ('house', 'label') + MIX_FIELDS
SAMPLE_ROW_FIELDS = KEY + ('house', 'label') + SAMPLE_FIELDS
WAVE_FIELDS = ('house', 'launched', 'members', 'engaged', 'arrived', 'lost', 'contact_s', 'shots30', 'loss60',
               'kill60', 'survivors', 'lost_before_contact', 'together_at_contact', 'engaged10')
WAVE_ROW_FIELDS = KEY + ('label',) + WAVE_FIELDS
ARMY_FIELDS = ('minute', 'roles_measured', 'army_value', 'inside_value', 'outside_value', 'on_road_value', 'wave_value', 'defence_value',
               'free_value', 'free_inside_value', 'at_bundle_value', 'at_perimeter_value', 'stuck_value', 'outnumbered',
               'garrisoned', 'own_estimate', 'enemy_sum', 'enemy_strongest', 'bundle_base_tiles', 'perimeter_base_tiles')
ARMY_ROW_FIELDS = KEY + ('house', 'label') + ARMY_FIELDS
# One row per Saboteur event the engine logs: its Palace release, the object it blew up, or its
# loss with nothing sabotaged (tests/ai/saboteur-effect-report.py).
# 'order' rows are an AI player's army orders addressed to a Saboteur (the first six of each, with
# the function that gave them; refused=1 when the Saboteur kept its own hunt) and 'mode' rows its
# attack-mode changes. hit and lost rows carry its totals (orders, overwrites, refused).
# 'target' rows are each new target (the first eight a Saboteur), with garrison (soldiers inside a target
# zone, -1 for anything else) and own (1: its own choice, 0: an order); zone_skip / zone_drop /
# zone_violation are the match rule Saboteurs Skip City Zones acting, giving up an evacuated zone, and
# the in-game check's failure (tests/units/saboteur-zone-report.py reads them).
SABOTEUR_EVENTS = (('SABOTEUR_RELEASED:', 'released'), ('SABOTEUR_HIT:', 'hit'), ('SABOTEUR_LOST:', 'lost'),
                   ('SABOTEUR_ORDER:', 'order'), ('SABOTEUR_MODE:', 'mode'), ('SABOTEUR_TARGET:', 'target'),
                   ('SABOTEUR_ZONE_SKIP:', 'zone_skip'), ('SABOTEUR_ZONE_DROP:', 'zone_drop'),
                   ('SABOTEUR_ZONE_RULE:', 'zone_violation'))
SABOTEUR_FIELDS = ('house', 'object', 'ai', 'target_house', 'target_item', 'vehicle', 'price', 'cycle', 'age_s',
                   'orders', 'overwrites', 'refused', 'killer', 'killer_item', 'killer_house', 'target_dist', 'mode',
                   'order', 'caller', 'busy', 'from', 'to', 'garrison', 'own', 'zone_item', 'picked_item', 'next_item')
SABOTEUR_ROW_FIELDS = KEY + ('event',) + SABOTEUR_FIELDS
# One row per Fremen Palace worm event the engine logs (match rule Fremen Palace Worm): summoned,
# bloom_order, hunt (QuantBot's order to eat PREY), ate (one per meal, with the victim's item and
# price), redirected (another controller's ORDER to it, BY which function), bloom_cancelled, spice
# (a burst's SPICE_TILES and its REFINERY_DIST to the nearest own refinery), and how it ended:
# bloom, expired, sated or beaten.
WORM_FIELDS = ('house', 'object', 'x', 'y', 'kills', 'cycles_left', 'item', 'price', 'victim_house', 'palace',
               'aim_x', 'aim_y', 'cycle', 'prey', 'order', 'by', 'spice_tiles', 'refinery_dist')
WORM_ROW_FIELDS = KEY + ('event',) + WORM_FIELDS
# One row per Hospital trip event (match rule Hospital Care, dunecity/HospitalCare.h): a soldier
# sent (why: order, auto, redirect), healed, or ended early (why: lost, hospital_lost, left_bed,
# reordered, stalled).
HOSPITAL_FIELDS = ('house', 'object', 'item', 'hp', 'max_hp', 'hospital', 'why', 'cycle')
HOSPITAL_ROW_FIELDS = KEY + ('event',) + HOSPITAL_FIELDS
# One row per Zone Garrisons event (docs/zone-garrisons.md, ZONE_GARRISON: lines): QuantBot orders
# (event=order why=defend|take|raid|levy|reinforce|front|chain), their ends (order_ended why=no_zone|
# held_by_other|no_progress), soldiers in (entered, taken=1 for an enemy zone), out (exit: low_health,
# destroyed, hurt), captured zones handed back (returned), releases, levy training, shots at aircraft
# from a garrison (fired_air) and other controllers' refused orders (redirect_refused).
GARRISON_FIELDS = ('house', 'why', 'unit', 'item', 'zone', 'zone_house', 'occupants', 'taken', 'previous_house',
                   'holder', 'deployed', 'remaining', 'destroyed', 'low_health', 'hurt', 'health', 'max_health',
                   'target_item', 'order', 'by', 'price', 'soldiers', 'shots', 'air_shots', 'men', 'cycle')
GARRISON_FIELDS += ('killed', 'living', 'source', 'destination', 'holder_house', 'health_raw', 'moving', 'stayed')
GARRISON_FIELDS += ('raid_eligible', 'raid_in_range', 'raid_distance10', 'raid_unit_guarded', 'raid_turret_guarded')
GARRISON_ROW_FIELDS = KEY + ('event',) + GARRISON_FIELDS
# One row per infantry-squads line (docs/infantry-squads.md): foot-soldier orders (INFANTRY_ORDER), squads
# delivered (INFANTRY_SQUAD), the measured infantry share (INFANTRY_MIX), Barracks/WOR lanes (INFANTRY_LANE),
# QuantBot's infantry purchases with their reason (INFANTRY_BUY) and the Barracks/WOR tax census
# (CITY_INFANTRY_HOUSING).
INFANTRY_KINDS = ('INFANTRY_ORDER', 'INFANTRY_SQUAD', 'INFANTRY_MIX', 'INFANTRY_LANE', 'INFANTRY_BUY',
                  'INFANTRY_DELIVERY', 'INFANTRY_MIX_DELIVERED', 'INFANTRY_SQUAD_POLICY', 'CITY_INFANTRY_HOUSING')
INFANTRY_FIELDS = ('house', 'event', 'builder', 'builder_item', 'item', 'men', 'expected', 'price', 'squad_offered',
                   'ai', 'share_bps', 'opening_bps', 'learning', 'reward_milli', 'loss_milli', 'score', 'type',
                   'infantry_value', 'military_value', 'on_share', 'producer', 'have', 'busy', 'deficit', 'credits',
                   'count', 'reason', 'year', 'buildings', 'housed', 'population', 'tax_eighths',
                   'reserve', 'required_deficit', 'sustain_cycles',
                   'squad_item', 'squad_price', 'forecast_credits', 'wait_seconds', 'hostile_aircraft', 'air_engaged', 'cycle')
INFANTRY_ROW_FIELDS = KEY + ('kind',) + INFANTRY_FIELDS
# One row per city house a city year (CITY_ZONE_CHURN, CityEffectsRuntime.cpp): its zone counts and
# how often its zones changed density, population and Hospital/Church overlay that year.
ZONE_FIELDS = ('house', 'year', 'cycle', 'days', 'r', 'c', 'i', 'hospitals', 'churches', 'hospital_days',
               'hosp_on', 'hosp_off', 'church_on', 'church_off', 'grew', 'declined', 'pop_changes')
ZONE_ROW_FIELDS = KEY + ZONE_FIELDS
# Rocket Turrets at the front (include/players/TurretFrontPolicy.h): every city house's turret count,
# upkeep and population every two minutes (ledger), each front order (front: rule front_reinforce,
# turret_creep or turret_advance) and each rear turret retired (retire). tests/ai/turret-front-report.py.
TURRET_EVENTS = (('TURRET_LEDGER:', 'ledger'), ('TURRET_FRONT:', 'front'), ('TURRET_RETIRE:', 'retire'),
                 ('TURRET_FRONT_PLACED:', 'placed'), ('TURRET_FRONT_ENGAGED:', 'engaged'),
                 ('TURRET_FRONT_MISSED:', 'missed'), ('TURRET_FRONT_STATE:', 'state'))
TURRET_FIELDS = ('house', 'rocket_turrets', 'gun_turrets', 'police_stations', 'funding', 'turret_upkeep_milli_per_min',
                 'credits', 'population', 'rule', 'x', 'y', 'cost', 'cover', 'goal', 'attack_value', 'forward', 'edge',
                 'army_lead', 'object', 'enemy_dist', 'sold', 'refund', 'standing', 'keep', 'delay', 'target',
                 'army_units', 'mode', 'reinforce', 'creep', 'advance', 'drill', 'retired', 'cycle')
# One row per house-game whose label plays a play style with declared activation events
# (tests/ai/activation-events.json): how often it fired and reached its effect (tests/ai/activation.py).
ACTIVATION_ROW_FIELDS = KEY + ('house', 'label') + activation.FIELDS
TURRET_ROW_FIELDS = KEY + ('event', 'label') + TURRET_FIELDS
# Lessons from Stefan's Metropolis save (include/players/CityLessonsPolicy.h): every stats pass
# CityLauncherArmy held the vehicle mix (kind launcher_army) and every LowValuePalaces plan, placement,
# effect and expiry (kind low_value_palace, its event). tests/ai/city-lessons-report.py.
# CITY_LOTS (kind city_lots): every 3 game minutes each QuantBot house's R/C lots, low-value lots and mean
# land value, so an arm's low-lot share compares with the control's.
LESSON_EVENTS = (('LAUNCHER_ARMY:', 'launcher_army'), ('LOW_VALUE_PALACE:', 'low_value_palace'),
                 ('FRONT_PALACE:', 'front_palace'), ('CITY_LOTS:', 'city_lots'),
                 # EconomyFirst (Stefan's Air game, 2026-11-28): tests/ai/economy-first-report.py.
                 ('ECONOMY_FIRST:', 'economy_first'), ('ECONOMY_STATE:', 'economy_state'), ('BUILD_ORDER:', 'build_order'),
                 ('MCV_DEPLOYED:', 'mcv_deployed'), ('MCV_LOST:', 'mcv_lost'), ('MCV_LIFECYCLE:', 'mcv_lifecycle'), ('COLONIST:', 'colonist'))
LESSON_FIELDS = ('house', 'event', 'passes', 'launcher_bps', 'ornithopter_bps', 'launchers', 'ornithopters',
                 'launcher_value', 'vehicle_value', 'x', 'y', 'low_lots', 'lots_standing', 'lv_before', 'lv_now',
                 'lv_after', 'rise', 'palace_stands', 'palaces', 'credits', 'wait_s', 'met', 'enemy_tiles',
                 'turrets_ahead', 'lots', 'price', 'project_passes', 'pending_passes', 'saving_passes',
                 'preempted_passes', 'ordered_passes', 'held_passes', 'blocked', 'reason', 'turrets', 'allowed_tiles',
                 'yards', 'mcvs', 'yard_target', 'was', 'capacity', 'refinery_bays', 'yard_refineries', 'zones_r',
                 'zones_c', 'zones_i', 'nuclear', 'windtraps', 'police', 'rocket_turrets', 'heavy_factories',
                 'population', 'tax_per_min', 'power', 'unit_built', 'structure_built', 'hold', 'threat', 'producer',
                 'item', 'rule', 'hold_passes', 'threat_passes', 'zones', 'spice', 'houses', 'ordered', 'half_his', 'yards_lost', 'mcvs_lost', 'choice', 'home', 'start_x', 'start_y', 'travelled', 'target_x', 'target_y', 'to_target',
                 'escorts', 'hit_by', 'hit_s', 'age_s', 'footprints', 'free_footprints', 'pacing', 'paced', 'spent', 'allowance', 'orders', 'cycle', 'mcv', 'air', 'supplier', 'drops', 'ready', 'yard_tiles', 'yard_enemy_tiles', 'delay_s', 'away')
LESSON_ROW_FIELDS = KEY + ('kind', 'label') + LESSON_FIELDS
# One row per city airplane event the engine logs: an Airport launching one, a bomb dropped, a
# building a bomb destroyed, a plane shot down, an Ornithopter an Airport sent out on
# patrol, and a plane an Airport sold (tests/ai/city-plane-report.py).
PLANE_EVENTS = (('CITY_PLANE_LAUNCHED:', 'launched'), ('CITY_PLANE_BOMB:', 'bomb'), ('CITY_PLANE_KILL:', 'kill'),
                ('CITY_PLANE_DOWN:', 'down'), ('CITY_PLANE_PATROL:', 'patrol'), ('CITY_PLANE_BOUGHT:', 'bought'),
                ('CITY_AIR_DEFENCE:', 'air_defence'), ('CITY_PLANE_CRASH:', 'crash'),
                ('CITY_PLANE_CRASH_KILL:', 'crash_kill'), ('CITY_FIRST_BOMB:', 'first_bomb'),
                ('CITY_HOUSE_OUT:', 'house_out'), ('CITY_AIRPORT_COVER:', 'airport_cover'),
                ('CITY_PLANE_NEAR_AIRPORT:', 'near_airport'), ('CITY_AIRPORT_GUARD:', 'airport_guard'),
                ('CITY_PLANE_UNIT_KILL:', 'unit_kill'), ('CITY_PLANE_LEFT:', 'left'),
                ('CITY_AIRPORT_EXTRA:', 'airport_extra'))
PLANE_FIELDS = ('house', 'object', 'target_house', 'target_item', 'target_name', 'price', 'killer_house',
                'killer_item', 'bombs', 'released', 'bought', 'cycle', 'enemy_destroyed', 'enemy_credits', 'enemy_hp',
                'own_destroyed', 'own_credits', 'own_rocket_turrets', 'threat', 'rocket_turrets', 'gun_turrets',
                'structures_lost', 'item', 'x', 'y', 'airport', 'airport_house', 'airport_dist', 'stage', 'dist',
                'ring', 'reach', 'powered', 'health', 'turret_at', 'own', 'source', 'airports',
                'flights_ended', 'value_per_flight', 'build_cycles')
PLANE_ROW_FIELDS = KEY + ('event',) + PLANE_FIELDS
# One row per building a QuantBot placed (not slabs or roads): the clear tiles to the nearest enemy
# building (enemy_gap 0 = touching, -1 = none standing), the tactical danger on the site and
# whether a held building took it (protocol 141, "build right up to enemy buildings"); the seconds
# from its order to its placement (order_s, -1 unknown) and whether the yard built the AI's plan (plan).
PLACED_FIELDS = ('house', 'item', 'x', 'y', 'enemy_gap', 'enemy_item', 'threat', 'tolerated', 'old_spacing', 'order_s',
                 'plan', 'cycle')
PLACED_ROW_FIELDS = KEY + ('label',) + PLACED_FIELDS
# One row per house and unit/structure type at the end of a game (UNIT_ECONOMY, House::logUnitEconomy):
# built, lost, price and the combat record's damage value, for tests/ai/unit-economy-report.py.
UNIT_ECONOMY_FIELDS = ('phase', 'house', 'item', 'name', 'kind', 'price', 'built', 'lost', 'damage_value', 'kill_bonus',
                       'kills', 'hits', 'cycle')
UNIT_ECONOMY_ROW_FIELDS = KEY + UNIT_ECONOMY_FIELDS
# Each QuantBot house's power stock and building room once a game minute (QUANTBOT_ROOM), and every Wind
# Trap it retired with the room it had then (WIND_TRAP_RETIRED): room.csv and windtraps.csv.
ROOM_FIELDS = ('minute', 'house', 'wind_traps', 'nuclear', 'zones', 'free_rock', 'footprints', 'room_blocked',
               'built_out', 'produced', 'required')
ROOM_ROW_FIELDS = KEY + ROOM_FIELDS
WIND_TRAP_FIELDS = ('house', 'object', 'cycle', 'wind_traps', 'nuclear', 'lots_near', 'free_rock', 'footprints',
                    'room_blocked', 'built_out', 'produced', 'required')
WIND_TRAP_ROW_FIELDS = KEY + WIND_TRAP_FIELDS
# One row per AI_STUCK_BUILD line (QuantBot AiCancelStuckBuild, docs/handover/2026-11-29-ai-cancel-stuck-build.md):
# a yard's finished building that waited AiCancelStuckBuildSeconds to be placed (held, counted with the switch
# off too), its cancel and refund (cancelled, switch on), or how a counted wait ended (placed, ended).
STUCK_FIELDS = ('house', 'event', 'builder', 'item', 'wait_s', 'reason', 'switch', 'refund', 'credits_before',
                'credits_after', 'freed', 'next_item', 'tolerated', 'cycle')
STUCK_ROW_FIELDS = KEY + STUCK_FIELDS
# One row per PARALLEL_YARDS and ROCK_EXPANSION line (QuantBot AiParallelYards and AiRockExpansion,
# docs/handover/2026-11-29-ai-city-expansion.md). PARALLEL_YARDS: the yard target every 30 s (target), each MCV
# the switch ordered or could not (ordered, runway, refused, upgrade, unavailable; mcv=1 when an MCV was
# ordered) and each yard deployed at home (deployed: mcv is the unit, beyond=1 past the base rules' target).
# ROCK_EXPANSION: the zone-room trigger firing (due), a colonist sent (own=1 when no other rule would have
# sent it), its colony founded (deployed) and each zone or Rocket Turret placed on a colony (placed).
PARALLEL_YARDS_FIELDS = ('house', 'event', 'income', 'backlog', 'target', 'base', 'yards', 'capacity', 'hold', 'cap',
                         'credits', 'mcv', 'x', 'y', 'home', 'beyond', 'cycle')
PARALLEL_YARDS_ROW_FIELDS = KEY + PARALLEL_YARDS_FIELDS
ROCK_EXPANSION_FIELDS = ('house', 'event', 'reason', 'own', 'mcv', 'item', 'zone', 'x', 'y', 'target_x', 'target_y',
                         'colony_x', 'colony_y', 'distance', 'zones', 'stall_s', 'no_zone_site', 'free_footprints',
                         'site_open', 'colonies', 'yards', 'cycle', 'site', 'lost', 'defence', 'allowed', 'mcvs', 'limit',
                         'mcv_due', 'owned', 'small', 'unreachable', 'reserved', 'room', 'enemy', 'eligible', 'refused',
                         'only_owned', 'only_small', 'only_unreachable', 'only_reserved', 'only_room', 'only_enemy',
                         'danger_route', 'starts', 'near0', 'near1', 'near3', 'own_far', 'own_far_eligible',
                         'own_far_small', 'own_far_unreachable', 'own_far_reserved', 'own_far_room', 'own_far_enemy')
ROCK_EXPANSION_ROW_FIELDS = KEY + ROCK_EXPANSION_FIELDS
# One row per AI_PLAN line (QuantBot AiPlanBuilding, docs/handover/2026-11-29-ai-plan-building.md): a building
# the AI planned on its site (planned; refused when the engine would not take the plot), a plan adopted after a
# load, built on its plot, gone (cancelled by the engine) or dropped when it went stale (with its refund).
PLAN_FIELDS = ('house', 'event', 'builder', 'item', 'x', 'y', 'queue', 'money', 'rule', 'verdict', 'order_s', 'reason',
               'stale_s', 'refund', 'credits_before', 'credits_after', 'cycle')
PLAN_ROW_FIELDS = KEY + ('label',) + PLAN_FIELDS
# InfantryBeachhead (src/players/QuantBotBeachhead.cpp): every custom-city QuantBot house's rock and beachhead
# counts once a game minute, switch on or off, with where the mission scans stopped and the build-out sites
# the Rocket Turret range rule refused (INFANTRY_BEACHHEAD_STATE: beachhead_state.csv), and every mission,
# capture, abandonment (why, each crew member's fate, where the last one left the way), beachhead made
# (by an order or another tactic) or lost and turret/zone order (INFANTRY_BEACHHEAD: beachhead.csv).
BEACHHEAD_STATE_FIELDS = ('house', 'switch', 'formations', 'formation_tiles', 'rock_tiles', 'beachheads',
                          'beachhead_tiles', 'beachhead_turrets', 'beachhead_zones', 'made', 'lost', 'orders',
                          'captured', 'abandoned', 'turrets_ordered', 'turrets_placed', 'zones_ordered', 'zones_placed',
                          'missed', 'scans', 'crew_unfit', 'no_crew', 'zones_seen', 'off_rock', 'own_rock', 'small_rock',
                          'held', 'retry', 'unreachable', 'no_side', 'turret', 'guarded', 'way_unsafe', 'no_site',
                          'rt_refused', 'cycle')
BEACHHEAD_FIELDS = ('house', 'event', 'zone', 'zone_house', 'zone_item', 'formation', 'formation_tiles', 'unit', 'item',
                    'escort', 'escort_item', 'distance10', 'guards', 'candidates', 'why', 'fate0', 'fate1', 'left10',
                    'health', 'near', 'sand', 'zone_now', 'via', 'delay', 'garrison', 'captured', 'structures', 'x', 'y',
                    'object', 'cost', 'turrets', 'zones', 'cycle')
SKIRMISH_OPTIONS = root / 'tests/performance/data/stefan-game-options.ini'
AIR_OPTIONS = root / 'tests/ai/maps/air-1v3-game-options.ini'
INFANTRY_SETUP_FIELDS = ('config_hash', 'options_hash', 'map_hash', 'map_sha256', 'content_hash', 'data_hash', 'dev_switches',
                         'garrison', 'all_units', 'observing', 'source_sha', 'source_modified', 'probe_hash', 'options_sha256', 'digest')
INFANTRY_BALANCE_FIELDS = ('variant', 'infantry_initial', 'infantry_created', 'infantry_lost', 'infantry_value', 'units_created',
                           'unit_value', 'observed_men', 'shots', 'hits', 'damage_value', 'kills', 'moving_cycles',
                           'move_raw', 'short_view_contacts', 'short_view_fired', 'extended_range_shots', 'extended_range_contacts',
                           'shot_deaths', 'splash_deaths', 'crushed_deaths', 'cycle')
INFANTRY_DATA_FIELDS = ('item', 'name', 'variant', 'price', 'view', 'speed_raw', 'range', 'base_price', 'base_view',
                        'base_speed_raw', 'base_range', 'data_hash')
INFANTRY_BALANCE_ROW_FIELDS = KEY + ('house', 'label') + INFANTRY_SETUP_FIELDS + INFANTRY_BALANCE_FIELDS
INFANTRY_DATA_ROW_FIELDS = KEY + ('house', 'label') + INFANTRY_DATA_FIELDS
lock = threading.Lock()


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
            with path.open(newline='') as handle:
                header = next(csv.reader(handle), [])
            if list(header) != list(fields):
                # Written by an older harness: rewrite it with the current columns (missing ones empty).
                old = read(path)
                with path.open('w', newline='') as handle:
                    writer = csv.DictWriter(handle, fieldnames=fields, extrasaction='ignore')
                    writer.writeheader()
                    writer.writerows(old)
        with path.open('a', newline='') as handle:
            writer = csv.DictWriter(handle, fieldnames=fields, extrasaction='ignore')
            if new:
                writer.writeheader()
            writer.writerows(rows)


def skirmish(name):
    """rs<size>-<mod> -> (size, mod), or None for a bundled map."""
    match = re.fullmatch(r'rs(\d+)-(vanilla|dune2r|dunecity)', name, re.IGNORECASE)
    return (int(match.group(1)), match.group(2).lower()) if match else None


def map_path(name):
    """The map file of a --maps entry; an '@t<N>' suffix (--tech) names the same map."""
    name = name.split('@t', 1)[0]
    if name in MAPS:
        return MAP_DIR / MAPS[name]
    for path in MAP_DIR.glob('*.ini'):
        if path.stem.rsplit(' - ', 1)[-1].lower().replace(' ', '-') == name.lower():
            return path
    # A custom-game map shipped among the single-player maps, e.g. 3waysplit (Stefan's 3P 192x192
    # city game, 2026-11-27): the same file-stem rule.
    for path in (root / 'data/maps/singleplayer').glob('*.ini'):
        if path.stem.rsplit(' - ', 1)[-1].lower().replace(' ', '-') == name.lower():
            return path
    # A test-only map of a game Stefan played, kept out of the game's own map list, e.g. air-1v3 (his last
    # Air game, 2026-11-28; tests/ai/maps).
    for path in (root / 'tests/ai/maps').glob('*.ini'):
        if path.stem.rsplit(' - ', 1)[-1].lower().replace(' ', '-') == name.lower():
            return path
    raise SystemExit(f'Unknown map {name}')


def map_tech(name):
    """The tech level of a scheduled map entry ('<map>@t<N>', --tech), or None for the map's own."""
    return int(name.split('@t', 1)[1]) if '@t' in name else None


def game_map(name, scratch):
    """The map file a game plays: the bundled file, or (--tech) a copy of it with [BASIC] TechLevel=N
    in the scratch directory (the lobby starts the map at its own tech level)."""
    path, tech = map_path(name), map_tech(name)
    if tech is None:
        return path
    copy = Path(scratch) / 'maps' / f't{tech}' / path.name
    with lock:
        if not copy.exists():
            lines = path.read_text(errors='replace').splitlines()
            section, out, done = '', [], False
            for line in lines:
                stripped = line.strip()
                if stripped.startswith('['):
                    if section == 'basic' and not done:
                        out.append(f'TechLevel={tech}')
                        done = True
                    section = stripped.strip('[]').strip().lower()
                elif section == 'basic' and stripped.split('=', 1)[0].strip().lower() == 'techlevel':
                    line, done = f'TechLevel={tech}', True
                out.append(line)
            if not done:
                out.append(f'TechLevel={tech}')
            copy.parent.mkdir(parents=True, exist_ok=True)
            copy.write_text('\n'.join(out) + '\n')
    return copy


def side_list(sides):
    """'harkonnen:none+BWFCQ|atreides:none' -> [(house, label), ...] in slot order."""
    return [tuple(side.split(':', 1)) for side in sides.split('|')]


def schedule(args):
    games = []
    if args.ffa:
        labels = args.ffa.split(',')
        houses = tuple(args.houses) if args.houses else FFA_HOUSES
        if len(labels) == 1:
            # One label for every house: one game per map and seed.
            for seed in args.seeds:
                for name in args.maps:
                    games.append((args.tag, args.difficulty, name, str(seed),
                                  '|'.join(f'{h}:{labels[0]}' for h in houses)))
            return games
        if len(labels) == len(houses):
            # One label per house: rotate all assignments, keeping every seed/start paired.
            for seed in args.seeds:
                for name in args.maps:
                    for shift in range(len(houses)):
                        sides = '|'.join(f'{h}:{labels[(i + shift) % len(houses)]}' for i, h in enumerate(houses))
                        games.append((args.tag, args.difficulty, name, str(seed), sides))
            return games
        first, second = labels
        partitions = list(itertools.combinations(houses, len(houses) // 2))
        for seed in args.seeds:
            for name in args.maps:
                for group in partitions:
                    sides = '|'.join(f'{h}:{first if h in group else second}' for h in houses)
                    games.append((args.tag, args.difficulty, name, str(seed), sides))
        return games
    pairs = list(itertools.combinations(args.houses, 2)) if args.houses else HOUSE_PAIRS
    for index, seed in enumerate(args.seeds, args.house_offset):
        houses = pairs if args.all_houses else (pairs[index % len(pairs)],)
        for house_a, house_b in houses:
            for map_index, base in enumerate(args.maps):
                # --seed-per-map: every map its own seed, so a seeded per-house draw differs by map.
                game_seed = seed + map_index * args.seed_per_map
                # --tech: the same map and seed at each tech level ('<map>@t<N>').
                for name in ([f'{base}@t{tech}' for tech in args.tech] if args.tech else [base]):
                    for pair in args.pairs.split(','):
                        x, y = pair.split(':')
                        for la, lb in ((x, y), (y, x)):
                            games.append((args.tag, args.difficulty, name, str(game_seed), f'{house_a}:{la}|{house_b}:{lb}'))
    return games


def build_probe(args, scratch):
    probe = scratch / 'probe'
    if not args.rebuild:
        try:
            binary = probe_binary(probe)
            if binary.exists():
                return binary
        except OSError:
            pass
    shutil.rmtree(probe, ignore_errors=True)
    subprocess.run([sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
                    '--output-dir', str(probe), '--custom-map', str(map_path('x-factor')),
                    '--match-sides', 'harkonnen:none,atreides:none', '--local-spectator', '--enemy-difficulty', 'hard',
                    '--partner-difficulty', 'hard', '--minutes', '1', '--capture-mib', '256', '--no-ai-telemetry',
                    '--build-only', '--headless-assets'],
                   cwd=root, check=True, capture_output=True, text=True)
    shutil.rmtree(probe / 'profile', ignore_errors=True)
    return probe_binary(probe)



def apply_env(args):
    """Set the --env variables for the games this process plays. Called from play() as well as
    after parsing: the cluster loads this file without its command-line dispatch (cluster_unit.py),
    so code after parse_args() never runs on a worker. On 2026-11-23 that made five balance arms
    replay the baseline digit for digit."""
    for item in getattr(args, 'env', None) or []:
        name, _, value = item.partition('=')
        os.environ[name] = value


def play(args, scratch, binary, key):
    apply_env(args)
    binary_hash = file_hash(binary)
    tag, difficulty, name, seed, sides_text = key
    sides = side_list(sides_text)
    # Same rule as vanilla-match.inc: only the infantry-v style is a balance arm; other
    # @infantry-* play styles (e.g. infantry-squads) keep the ordinary harness options.
    infantry_arm = any('@infantry-v' in label for _, label in sides)
    if infantry_arm and any(not re.fullmatch(r'default@infantry-v[071236]', label) for _, label in sides):
        raise ValueError('Every infantry seat needs default@infantry-v0/7/1/2/3/6')
    out = scratch / f'{name}-{seed}-{abs(hash(sides_text)) % 10**8}-{tag}'
    shutil.rmtree(out, ignore_errors=True)
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
               '--prebuilt-probe', str(binary), '--output-dir', str(out),
               '--house', sides[0][0], '--match-sides', ','.join(f'{h}:{l}' for h, l in sides),
               '--local-spectator', '--enemy-difficulty', difficulty, '--partner-difficulty', difficulty,
               '--minutes', str(args.minutes), '--seed', seed, '--capture-mib', '256',
               '--wall-timeout', str(args.wall_timeout), '--path-workers', '1']
    game_options = args.game_options
    if infantry_arm and name == 'air-1v3':
        game_options = game_options or AIR_OPTIONS
    map_sha256 = ''
    if generated := skirmish(name):
        size, mod = generated
        command += ['--skirmish-ffa-size', str(size), '--skirmish-map-seed', seed,
                    '--mod', 'Dune2R' if mod == 'dune2r' else mod]
        game_options = game_options or SKIRMISH_OPTIONS
    else:
        map_input = game_map(name, scratch)
        command += ['--custom-map', str(map_input)]
        map_sha256 = hashlib.sha256(map_input.read_bytes()).hexdigest()
        if args.map_mod:
            command += ['--mod', 'Dune2R' if args.map_mod == 'dune2r' else args.map_mod]
    # Keep historical controls off, but preserve an explicitly chosen global garrison permission.
    options = configparser.ConfigParser(strict=False, interpolation=None)
    options.optionxform = str
    if game_options:
        options.read(game_options)
    if not options.has_section('Game Options'):
        options.add_section('Game Options')
    if not any(key.casefold() == 'garrisoning and capturing' for key in options['Game Options']):
        options.set('Game Options', 'Garrisoning and Capturing', 'true' if infantry_arm else 'false')
    if infantry_arm and not any(key.casefold() == 'all units for all houses' for key in options['Game Options']):
        options.set('Game Options', 'All Units for All Houses', 'true')
    options_path = scratch / (out.name + '-game-options.ini')
    with options_path.open('w') as handle:
        options.write(handle)
    command += ['--game-options', str(options_path)]
    options_sha256 = hashlib.sha256(options_path.read_bytes()).hexdigest()
    if not args.ai_telemetry:
        command.append('--no-ai-telemetry')
    assert '--army-deploys-regression-observer' not in command
    started = time.time()
    outcome = subprocess.run(command, cwd=root, capture_output=True, text=True)
    options_path.unlink(missing_ok=True)
    wall = round(time.time() - started)
    log = out / 'run.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    label_of = {HOUSE_NUMBERS[h]: l for h, l in sides}
    houses = {int(parse(l, 'FORMATION_DUEL_HOUSE:')['house']): parse(l, 'FORMATION_DUEL_HOUSE:')
              for l in lines if 'FORMATION_DUEL_HOUSE:' in l}
    result = next((parse(l, 'FORMATION_DUEL_RESULT:') for l in lines if 'FORMATION_DUEL_RESULT:' in l), {})
    eliminated = {int(e['house']): float(e['end_s']) for e in
                  (parse(l, 'VANILLA_MATCH_ELIMINATED:') for l in lines if 'VANILLA_MATCH_ELIMINATED:' in l)}
    row = dict(zip(KEY, key))
    winner = result.get('winner', '')
    row.update(players=len(sides), winner=winner, winner_label=label_of.get(int(winner), '') if winner not in ('', '-1') else '',
               end_s=result.get('end_s', ''), wall_s=wall, waves=sum('FORMATION_WAVE:' in l for l in lines),
               error='' if outcome.returncode == 0 and result else f'rc={outcome.returncode}',
               probe_hash=binary_hash)
    results = Path(args.results)
    if infantry_arm:
        setup_rows = [parse(line, 'INFANTRY_BALANCE_SETUP:') for line in lines if 'INFANTRY_BALANCE_SETUP:' in line]
        balance_rows = [parse(line, 'INFANTRY_BALANCE_HOUSE:') for line in lines if 'INFANTRY_BALANCE_HOUSE:' in line]
        data_rows = [parse(line, 'INFANTRY_BALANCE_DATA:') for line in lines if 'INFANTRY_BALANCE_DATA:' in line]
        applied = [parse(line, 'INFANTRY_BALANCE_APPLIED:') for line in lines if 'INFANTRY_BALANCE_APPLIED:' in line]
        expected = {HOUSE_NUMBERS[house]: label[-1] for house, label in sides}
        expected_data = {(house, name) for house in expected for name in ('soldier', 'trooper')}
        if (len(setup_rows) != 1 or len(balance_rows) != len(sides) or len(data_rows) != 2 * len(sides)
                or len(applied) != len(sides)
                or {(int(data['house']), data['name']) for data in data_rows} != expected_data
                or any(data['variant'] != expected[int(data['house'])] for data in data_rows)
                or {int(data['house']): data['variant'] for data in balance_rows} != expected
                or {int(data['house']): data['variant'] for data in applied if data.get('before_objects') == '1'} != expected):
            row['error'] = row['error'] or 'missing or mismatched pre-spawn infantry evidence'
        else:
            metadata_path = out / 'summary.json'
            metadata = json.loads(metadata_path.read_text()) if metadata_path.exists() else {}
            setup = dict(setup_rows[0], source_sha=metadata.get('sourceCommit', ''),
                         source_modified=metadata.get('workingTreeModified', ''), probe_hash=metadata.get('probeBinaryHash', ''),
                         options_sha256=options_sha256, map_sha256=map_sha256,
                         digest=next((parse(line, 'PROBE_DIGEST:').get('digest', '') for line in reversed(lines)
                                      if 'PROBE_DIGEST:' in line), ''))
            append(results / 'infantry-balance.csv', INFANTRY_BALANCE_ROW_FIELDS,
                   [{**dict(zip(KEY, key)), 'house': next(h for h, _ in sides if HOUSE_NUMBERS[h] == int(data['house'])),
                     'label': label_of[int(data['house'])], **{f: setup.get(f, '') for f in INFANTRY_SETUP_FIELDS},
                     **{f: data.get(f, '') for f in INFANTRY_BALANCE_FIELDS}} for data in balance_rows])
            append(results / 'infantry-balance-data.csv', INFANTRY_DATA_ROW_FIELDS,
                   [{**dict(zip(KEY, key)), 'house': next(h for h, _ in sides if HOUSE_NUMBERS[h] == int(data['house'])),
                     'label': label_of[int(data['house'])], **{f: data.get(f, '') for f in INFANTRY_DATA_FIELDS}}
                    for data in data_rows])
    if row['error']:
        if infantry_arm:
            append(results / 'games.csv', GAME_FIELDS, [row])
        (results / f'failed-{out.name}.txt').write_text(
            outcome.stdout[-4000:] + '\n' + outcome.stderr[-4000:] + '\n' + '\n'.join(lines[-60:]))
        finish_game(scratch, out, True)
        return row
    numbers = {HOUSE_NUMBERS[h]: h for h, _ in sides}
    place = {h: p.place for h, p in match_score.score_game([HOUSE_NUMBERS[h] for h, _ in sides], eliminated).items()}
    starts = {int(s['house']): s.get('start_mix', '') for s in
              (parse(l, 'QUANTBOT_STRATEGY:') for l in lines if 'QUANTBOT_STRATEGY:' in l)}
    house_rows = []
    for slot, (house, label) in enumerate(sides, 1):
        number = HOUSE_NUMBERS[house]
        data = houses.get(number, {})
        house_rows.append({**dict(zip(KEY, key)), 'slot': slot, 'house': house, 'label': label,
                           'eliminated_s': eliminated.get(number, ''), 'place': place[number],
                           **{f: data.get(f, '') for f in DUEL_HOUSE_FIELDS}, 'start_mix': starts.get(number, '')})
    samples = []
    for l in lines:
        if 'ELIMINATION_SAMPLE:' not in l:
            continue
        sample = parse(l, 'ELIMINATION_SAMPLE:')
        number = int(sample['house'])
        if number not in numbers:
            continue
        samples.append({**dict(zip(KEY, key)), 'house': numbers[number], 'label': label_of[number],
                        **{f: sample.get(f, '') for f in SAMPLE_FIELDS}})
    waves = []
    for l in lines:
        if 'FORMATION_WAVE:' not in l:
            continue
        wave = parse(l, 'FORMATION_WAVE:')
        waves.append({**dict(zip(KEY, key)), 'label': label_of.get(int(wave['house']), ''),
                      **{k: wave.get(k, '') for k in WAVE_FIELDS}})
    army = []
    for l in lines:
        if 'FFA_ARMY_SAMPLE:' not in l:
            continue
        sample = parse(l, 'FFA_ARMY_SAMPLE:')
        number = int(sample['house'])
        if number in numbers:
            army.append({**dict(zip(KEY, key)), 'house': numbers[number], 'label': label_of[number],
                         **{f: sample.get(f, '') for f in ARMY_FIELDS}})
    mixes = []
    for l in lines:
        if 'UNIT_MIX_SAMPLE:' not in l:
            continue
        sample = parse(l, 'UNIT_MIX_SAMPLE:')
        number = int(sample['house'])
        if number in numbers:
            mixes.append({**dict(zip(KEY, key)), 'house': numbers[number], 'label': label_of[number],
                          **{f: sample.get(f, '') for f in MIX_FIELDS}})
    saboteurs = []
    for l in lines:
        for marker, event in SABOTEUR_EVENTS:
            if marker in l:
                data = parse(l, marker)
                saboteurs.append({**dict(zip(KEY, key)), 'event': event,
                                  **{f: data.get(f, '') for f in SABOTEUR_FIELDS}})
    append(results / 'saboteurs.csv', SABOTEUR_ROW_FIELDS, saboteurs)
    worms = []
    for l in lines:
        if 'PALACE_WORM:' in l:
            data = parse(l, 'PALACE_WORM:')
            worms.append({**dict(zip(KEY, key)), 'event': data.get('event', ''),
                          **{f: data.get(f, '') for f in WORM_FIELDS}})
    append(results / 'worms.csv', WORM_ROW_FIELDS, worms)
    hospital = []
    for l in lines:
        if 'HOSPITAL_CARE:' in l:
            data = parse(l, 'HOSPITAL_CARE:')
            hospital.append({**dict(zip(KEY, key)), 'event': data.get('event', ''),
                             **{f: data.get(f, '') for f in HOSPITAL_FIELDS}})
    append(results / 'hospital.csv', HOSPITAL_ROW_FIELDS, hospital)
    garrison = []
    for l in lines:
        if 'ZONE_GARRISON:' in l:
            data = parse(l, 'ZONE_GARRISON:')
            garrison.append({**dict(zip(KEY, key)), 'event': data.get('event', ''),
                             **{f: data.get(f, '') for f in GARRISON_FIELDS}})
    append(results / 'garrison.csv', GARRISON_ROW_FIELDS, garrison)
    infantry = []
    for l in itertools.chain(lines, activation.infantry_mix_deliveries(lines)):
        for kind in INFANTRY_KINDS:
            if kind + ':' in l:
                data = parse(l, kind + ':')
                infantry.append({**dict(zip(KEY, key)), 'kind': kind, **{f: data.get(f, '') for f in INFANTRY_FIELDS}})
                break
    append(results / 'infantry.csv', INFANTRY_ROW_FIELDS, infantry)
    zones = [{**dict(zip(KEY, key)), **{f: d.get(f, '') for f in ZONE_FIELDS}}
             for d in (parse(l, 'CITY_ZONE_CHURN:') for l in lines if 'CITY_ZONE_CHURN:' in l)]
    append(results / 'zones.csv', ZONE_ROW_FIELDS, zones)
    turrets = []
    for l in lines:
        for marker, event in TURRET_EVENTS:
            if marker in l:
                data = parse(l, marker)
                number = int(data.get('house', -1))
                turrets.append({**dict(zip(KEY, key)), 'event': event, 'label': label_of.get(number, ''),
                                **{f: data.get(f, '') for f in TURRET_FIELDS}})
                if number in numbers:
                    turrets[-1]['house'] = numbers[number]
    append(results / 'turrets.csv', TURRET_ROW_FIELDS, turrets)
    lessons = []
    for l in lines:
        for marker, kind in LESSON_EVENTS:
            if marker in l:
                data = parse(l, marker)
                number = int(data.get('house', -1))
                lessons.append({**dict(zip(KEY, key)), 'kind': kind, 'label': label_of.get(number, ''),
                                **{f: data.get(f, '') for f in LESSON_FIELDS}})
                if number in numbers:
                    lessons[-1]['house'] = numbers[number]
    append(results / 'lessons.csv', LESSON_ROW_FIELDS, lessons)
    registry = activation.load_registry()
    styles = {HOUSE_NUMBERS[h]: activation.style_of(l) for h, l in sides}
    counted = activation.count(lines, styles, registry)
    append(results / 'activation.csv', ACTIVATION_ROW_FIELDS,
           [{**dict(zip(KEY, key)), 'house': numbers[n], 'label': label_of[n], 'style': styles[n], 'fired': f, 'succeeded': s}
            for n, (f, s) in sorted(counted.items())])
    planes = []
    for l in lines:
        for marker, event in PLANE_EVENTS:
            if marker in l:
                data = parse(l, marker)
                planes.append({**dict(zip(KEY, key)), 'event': event,
                               **{f: data.get(f, '') for f in PLANE_FIELDS}})
    append(results / 'planes.csv', PLANE_ROW_FIELDS, planes)
    placements = []
    for l in lines:
        if 'AI_PLACED:' in l:
            data = parse(l, 'AI_PLACED:')
            number = int(data['house'])
            placements.append({**dict(zip(KEY, key)), 'label': label_of.get(number, ''),
                               **{f: data.get(f, '') for f in PLACED_FIELDS}})
            if number in numbers:
                placements[-1]['house'] = numbers[number]
    append(results / 'placements.csv', PLACED_ROW_FIELDS, placements)
    plans = []
    for l in lines:
        if 'AI_PLAN:' in l:
            data = parse(l, 'AI_PLAN:')
            number = int(data['house'])
            plans.append({**dict(zip(KEY, key)), 'label': label_of.get(number, ''),
                          **{f: data.get(f, '') for f in PLAN_FIELDS}})
            if number in numbers:
                plans[-1]['house'] = numbers[number]
    append(results / 'plans.csv', PLAN_ROW_FIELDS, plans)
    for marker, name, fields in (('INFANTRY_BEACHHEAD_STATE:', 'beachhead_state.csv', BEACHHEAD_STATE_FIELDS),
                                 ('INFANTRY_BEACHHEAD:', 'beachhead.csv', BEACHHEAD_FIELDS)):
        beachhead = []
        for data in (parse(l, marker) for l in lines if marker in l):
            number = int(data['house'])
            beachhead.append({**dict(zip(KEY, key)), 'label': label_of.get(number, ''),
                              **{f: data.get(f, '') for f in fields}})
            if number in numbers:
                beachhead[-1]['house'] = numbers[number]
        append(results / name, KEY + ('label',) + fields, beachhead)
    for marker, name, fields, row_fields in (('QUANTBOT_ROOM:', 'room.csv', ROOM_FIELDS, ROOM_ROW_FIELDS),
                                             ('WIND_TRAP_RETIRED:', 'windtraps.csv', WIND_TRAP_FIELDS,
                                              WIND_TRAP_ROW_FIELDS),
                                             ('AI_STUCK_BUILD:', 'stuck.csv', STUCK_FIELDS, STUCK_ROW_FIELDS),
                                             ('PARALLEL_YARDS:', 'parallel_yards.csv', PARALLEL_YARDS_FIELDS,
                                              PARALLEL_YARDS_ROW_FIELDS),
                                             ('ROCK_EXPANSION:', 'rock_expansion.csv', ROCK_EXPANSION_FIELDS,
                                              ROCK_EXPANSION_ROW_FIELDS)):
        rows = [{**dict(zip(KEY, key)), **{f: data.get(f, '') for f in fields}}
                for data in (parse(l, marker) for l in lines if marker in l)]
        append(results / name, row_fields, rows)
    economy = []
    for l in lines:
        if 'UNIT_ECONOMY:' in l:
            data = parse(l, 'UNIT_ECONOMY:')
            economy.append({**dict(zip(KEY, key)), **{f: data.get(f, '') for f in UNIT_ECONOMY_FIELDS}})
    append(results / 'units.csv', UNIT_ECONOMY_ROW_FIELDS, economy)
    append(results / 'houses.csv', HOUSE_ROW_FIELDS, house_rows)
    append(results / 'samples.csv', SAMPLE_ROW_FIELDS, samples)
    append(results / 'waves.csv', WAVE_ROW_FIELDS, waves)
    append(results / 'army.csv', ARMY_ROW_FIELDS, army)
    append(results / 'mix.csv', MIX_ROW_FIELDS, mixes)
    append(results / 'games.csv', GAME_FIELDS, [row])
    finish_game(scratch, out, False)
    return row


def run(args):
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    done = {tuple(r[k] for k in KEY) for r in read(results / 'games.csv')}
    todo = [key for key in schedule(args) if key not in done]
    print(f'{len(todo)} games to play ({len(done)} already in games.csv)', flush=True)
    if not todo:
        return
    require_free_space()
    with scratch_dir('vanilla-match', args.scratch) as scratch:
        binary = build_probe(args, scratch)
        started = time.time()
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            futures = [pool.submit(play, args, scratch, binary, key) for key in todo]
            for count, future in enumerate(as_completed(futures), 1):
                row = future.result()
                print(f'[{count}/{len(todo)} {round(time.time() - started)} s] {row["map"]}/{row["seed"]} {row["sides"]} -> '
                      f'{row["winner_label"] or "time-out"} ({row["end_s"]} s game, {row["wall_s"]} s wall)'
                      f'{" " + row["error"] if row["error"] else ""}', flush=True)


# ---- Report ---------------------------------------------------------------------------

def number(value, default=0.0):
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


def by_game(rows):
    grouped = defaultdict(list)
    for row in rows:
        grouped[tuple(row[k] for k in KEY)].append(row)
    return grouped


def placings(game, rows, draw_score):
    """match_score Placing per house row of a game (every house its own team). A decided game's
    houses other than the winner count as eliminated at the end if their elimination line is missing."""
    eliminated = {r['house']: number(r['eliminated_s']) for r in rows if r['eliminated_s'] != ''}
    if game['winner'] not in ('', '-1'):
        for r in rows:
            if HOUSE_NUMBERS[r['house']] != int(game['winner']):
                eliminated.setdefault(r['house'], number(game['end_s']))
    return match_score.score_game([r['house'] for r in rows], eliminated, draw_score)


def pair_scores(games, houses, x, y, args):
    """Per 1v1 game with labels x and y: (game, x's score, strict score, x's house row, y's row,
    y's score, drawn). The score is the placement score, or the old one with --scoring legacy."""
    per_game = by_game(houses)
    out = []
    for game in games:
        if game['error'] or game['players'] != '2':
            continue
        labels = [l for _, l in side_list(game['sides'])]
        if sorted(labels) != sorted([x, y]):
            continue
        house_rows = per_game[tuple(game[k] for k in KEY)]
        rows = {r['label']: r for r in house_rows}
        mine, theirs = rows[x], rows[y]
        score, strict = match_score.legacy_score(game['winner_label'] == x, game['winner_label'] == y,
                                                 number(mine['kill_value']), number(theirs['kill_value']), args.adjudicate)
        other = 1.0 - score
        drawn = not game['winner_label']
        if args.scoring == 'placement':
            placing = placings(game, house_rows, args.draw_score)
            score, other, drawn = placing[mine['house']].score, placing[theirs['house']].score, placing[mine['house']].drawn
        out.append((game, score, strict, mine, theirs, other, drawn))
    return out


def compare(rows, args):
    return match_score.compare([(r[1], r[5], r[6], r[6]) for r in rows], 20261017, args.scoring)


def fmt_ci(rows, args):
    """'score | interval' (legacy) or 'score | opponent's score | difference (interval)' (placement)."""
    c = compare(rows, args)
    if args.scoring == 'legacy':
        return f'{c.candidate:.3f} | {c.low:.2f}-{c.high:.2f}'
    return f'{c.candidate:.3f} | {c.control:.3f} | {c.difference:+.3f} ({c.low:+.2f}..{c.high:+.2f})'


def score_columns(args):
    return 'Score | 95% CI' if args.scoring == 'legacy' else 'Score | Opponent score | Difference (95% CI)'


def write_scores(games, houses, args):
    per_game = by_game(houses)
    rows = []
    for game in games:
        if game['error']:
            continue
        house_rows = per_game[tuple(game[k] for k in KEY)]
        placing = placings(game, house_rows, args.draw_score)
        for r in house_rows:
            p = placing[r['house']]
            rows.append({'game': '/'.join(game[k] for k in KEY), 'side': r['slot'], 'house': r['house'], 'label': r['label'],
                         'eliminated': int(p.eliminated), 'eliminated_s': r['eliminated_s'], 'place': p.place,
                         'score': f'{p.score:.4f}', 'drawn': int(p.drawn), 'end_s': game['end_s'],
                         'decisive': int(game['winner'] not in ('', '-1')), 'kill_value': r['kill_value'],
                         'loss_value': r['loss_value']})
    match_score.write_scores(args.scores, rows)


def baseline_table(args, games, houses):
    """Each pairing x:y against --baseline B: x's side paired with B's side in B's games against the
    same y with the same difficulty, map, seed and houses (e.g. a candidate and the old default, each
    against the old rules)."""
    setup = lambda r, t: (r['difficulty'], r['map'], r['seed'], r['house'], t['house'])
    print(f'\nPaired against {args.baseline} (each side against the same opponent, same difficulty, map, seed and '
          f'houses; difference = own score - {args.baseline}\'s, 95% bootstrap; time-outs own / baseline):\n')
    print(f'| Pairing | Paired games | Score | {args.baseline} score | Difference (95% CI) | Time-outs | Verdict |')
    print('|---|---|---|---|---|---|---|')
    for pair in args.pairs.split(','):
        x, y = pair.split(':')
        if x == args.baseline:
            continue
        base = {}
        for r in pair_scores(games, houses, args.baseline, y, args):
            base.setdefault(setup(r[3], r[4]), r)
        paired = [(r[1], base[setup(r[3], r[4])][1], r[6], base[setup(r[3], r[4])][6])
                  for r in pair_scores(games, houses, x, y, args) if setup(r[3], r[4]) in base]
        c = match_score.compare(paired, 20261017, 'placement')
        if c:
            print(f'| {x} v {y} | {c.n} | {c.candidate:.3f} | {c.control:.3f} | {c.difference:+.3f} '
                  f'({c.low:+.2f}..{c.high:+.2f}) | {100 * c.candidate_draws:.0f}% / {100 * c.control_draws:.0f}% | '
                  f'{activation.verdict(x, f"{c.verdict} {args.baseline}", activation.summarise(houses, args.activation_rows, activation.load_registry()))} |')


def baseline_tag_table(args, games, houses, base_games, base_houses):
    """Each pairing x:y against --baseline-tag T: x's side paired with x's side in T's game of the same
    pairing with the same difficulty, map, seed and houses (the same setup played by another code version)."""
    setup = lambda r, t: (r['difficulty'], r['map'], r['seed'], r['house'], t['house'])
    print(f'\nPaired against tag {args.baseline_tag} (the same pairing and side in the same setup - difficulty, map, '
          f'seed and houses - played by the baseline tag\'s code; difference = own score - baseline\'s, 95% bootstrap; '
          f'time-outs own / baseline):\n')
    print(f'| Pairing | Paired games | Score | Tag {args.baseline_tag} score | Difference (95% CI) | Time-outs | Verdict |')
    print('|---|---|---|---|---|---|---|')
    for pair in args.pairs.split(','):
        x, y = pair.split(':')
        base = {}
        for r in pair_scores(base_games, base_houses, x, y, args):
            base.setdefault(setup(r[3], r[4]), r)
        paired = [(r[1], base[setup(r[3], r[4])][1], r[6], base[setup(r[3], r[4])][6])
                  for r in pair_scores(games, houses, x, y, args) if setup(r[3], r[4]) in base]
        c = match_score.compare(paired, 20261017, 'placement')
        if c:
            print(f'| {x} v {y} | {c.n} | {c.candidate:.3f} | {c.control:.3f} | {c.difference:+.3f} '
                  f'({c.low:+.2f}..{c.high:+.2f}) | {100 * c.candidate_draws:.0f}% / {100 * c.control_draws:.0f}% | '
                  f'{activation.verdict(x, f"{c.verdict} tag {args.baseline_tag}", activation.summarise(houses, args.activation_rows, activation.load_registry()))} |')


def report_pairs(args, games, houses, samples, waves):
    print(f'{match_score.describe(args.scoring, args.draw_score, args.adjudicate)}.\n')
    base_games = [g for g in games if g['tag'] == args.baseline_tag]
    base_houses = [h for h in houses if h['tag'] == args.baseline_tag]
    games = [g for g in games if g['tag'] != args.baseline_tag]
    houses = [h for h in houses if h['tag'] != args.baseline_tag]
    if args.scores:
        write_scores(games, houses, args)
    print(f'| Pairing (first label\'s side) | Games | {score_columns(args)} | Strict | Elim. W-L / time-outs | '
          'Win min (median) | Loss min (median) | Structures lost / destroyed per game | Verdict |')
    print('|---|---|---|---|---|---|---|---|---|---|' + ('' if args.scoring == 'legacy' else '---|'))
    summaries = activation.summarise(houses, args.activation_rows, activation.load_registry())
    if summaries:
        print('\n'.join([''] + activation.table(summaries) + ['']))
    for pair in args.pairs.split(','):
        x, y = pair.split(':')
        rows = pair_scores(games, houses, x, y, args)
        if not rows:
            continue
        strict = [r[2] for r in rows]
        wins = [number(r[0]['end_s']) / 60 for r in rows if r[2] == 1.0]
        losses = [number(r[0]['end_s']) / 60 for r in rows if r[2] == 0.0]
        lost = statistics.mean(number(r[4]['structures_destroyed']) for r in rows)
        destroyed = statistics.mean(number(r[3]['structures_destroyed']) for r in rows)
        print(f'| {x} v {y} | {len(rows)} | {fmt_ci(rows, args)} | {statistics.mean(strict):.3f} | '
              f'{len(wins)}-{len(losses)} / {len(rows) - len(wins) - len(losses)} | '
              f'{statistics.median(wins) if wins else 0:.1f} | {statistics.median(losses) if losses else 0:.1f} | '
              f'{lost:.1f} / {destroyed:.1f} | {activation.verdict(x, f"{compare(rows, args).verdict} {y}", summaries)} |')
    if args.baseline:
        baseline_table(args, games, houses)
    if args.baseline_tag:
        baseline_tag_table(args, games, houses, base_games, base_houses)
    # Per map (and difficulty) breakdown.
    print(f'\n| Pairing | Map | Difficulty | Games | {score_columns(args)} | Elim. W-L / time-outs | Median end min |')
    print('|---|---|---|---|---|---|---|---|' + ('' if args.scoring == 'legacy' else '---|'))
    for pair in args.pairs.split(','):
        x, y = pair.split(':')
        rows = pair_scores(games, houses, x, y, args)
        groups = defaultdict(list)
        for row in rows:
            groups[(row[0]['map'], row[0]['difficulty'])].append(row)
        for (name, difficulty), group in sorted(groups.items()):
            w = sum(r[2] == 1.0 for r in group)
            l = sum(r[2] == 0.0 for r in group)
            print(f'| {x} v {y} | {name} | {difficulty} | {len(group)} | {fmt_ci(group, args)} | {w}-{l} / {len(group) - w - l} | '
                  f'{statistics.median(number(g["end_s"]) / 60 for g, *_ in group):.1f} |')
    economy(args, samples)
    wave_table(args, waves, games)


def economy(args, samples):
    """Mean economy per label at fixed minutes, over the games still running at that minute."""
    minutes = [int(m) for m in args.minutes_shown.split(',')]
    # The end-of-match sample repeats a minute's sample when a match ends on a minute boundary.
    unique = {tuple(s[k] for k in KEY) + (s['house'], s['minute']): s for s in samples}
    by = defaultdict(list)
    for s in unique.values():
        if s['alive'] == '1' or int(s['minute']) == 0:
            by[(s['label'], int(s['minute']))].append(s)
    labels = sorted({s['label'] for s in samples})
    print('\nEconomy (mean per house alive at that minute: credits / army value (units) / harvesters / '
          'structures / factories; n = houses):')
    print('| Label | ' + ' | '.join(f'min {m}' for m in minutes) + ' |')
    print('|---|' + '---|' * len(minutes))
    for label in labels:
        cells = []
        for m in minutes:
            rows = by.get((label, m), [])
            if not rows:
                cells.append('-')
                continue
            mean = lambda f: statistics.mean(number(r[f]) for r in rows)
            cells.append(f'{mean("credits"):.0f} / {mean("army_value"):.0f} ({mean("army_units"):.0f}) / '
                         f'{mean("harvesters"):.1f} / {mean("structures"):.0f} / {mean("factories"):.1f} n={len(rows)}')
        print(f'| {label} | ' + ' | '.join(cells) + ' |')


def wave_table(args, waves, games):
    count = defaultdict(int)
    for g in games:
        if not g['error']:
            for _, label in side_list(g['sides']):
                count[label] += 1
    by = defaultdict(list)
    for w in waves:
        by[w['label']].append(w)
    print('\n| Label | Houses | Waves / house | First wave min (median) | Members | Engaged ≤10 s | Trade 60 s | Contact s |')
    print('|---|---|---|---|---|---|---|---|')
    for label, rows in sorted(by.items()):
        firsts = defaultdict(lambda: 1e9)
        for w in rows:
            game = tuple(w[k] for k in KEY) + (w['house'],)
            firsts[game] = min(firsts[game], number(w['launched']) / 3750)
        members = sum(number(w['members']) for w in rows)
        engaged = sum(max(0.0, number(w['engaged10'])) for w in rows)
        killed = sum(number(w['kill60']) for w in rows)
        lost = sum(number(w['loss60']) for w in rows)
        contact = [number(w['contact_s']) for w in rows if number(w['contact_s'], -1) >= 0]
        print(f'| {label} | {count[label]} | {len(rows) / max(1, count[label]):.1f} | '
              f'{statistics.median(firsts.values()):.1f} | {members / len(rows):.1f} | '
              f'{100 * engaged / max(1, members):.0f}% | {killed / max(1, lost):.2f} | '
              f'{statistics.median(contact) if contact else 0:.0f} |')


def report_ffa(args, games, houses):
    labels = args.ffa.split(',')
    control = args.control or (labels[1] if len(labels) > 1 else labels[0])
    legacy = args.scoring == 'legacy'
    rows = [h for h in houses if h['tag'] in args.tags and h['difficulty'] == args.difficulty]
    valid = {tuple(g[k] for k in KEY): g for g in games if not g['error'] and g['players'] != '2'}
    rows = [h for h in rows if tuple(h[k] for k in KEY) in valid]
    if args.scores:
        write_scores(list(valid.values()), rows, args)
    # Per house: (score, drawn). Legacy: the old place score, 1 first, 0 last; drawn = alive at a time-out.
    scored = {}
    for key, group in by_game(rows).items():
        game = valid[key]
        if legacy:
            for h in group:
                scored[id(h)] = ((len(group) - number(h['place'])) / (len(group) - 1),
                                 not game['winner_label'] and h['eliminated_s'] == '')
        else:
            placing = placings(game, group, args.draw_score)
            for h in group:
                scored[id(h)] = (placing[h['house']].score, placing[h['house']].drawn)
    print(f'{match_score.describe(args.scoring, args.draw_score, args.adjudicate)}.\n')
    print('| Tag | Map | Label | Houses | Mean place | Mean score | Wins (sole survivor) | Eliminated | Alive at a time-out | '
          'Mean elimination min | Kill / loss value per house |')
    print('|---|---|---|---|---|---|---|---|---|---|---|')
    win_label = {key: g['winner_label'] for key, g in valid.items()}
    for tag in sorted(args.tags):
        for name in sorted({h['map'] for h in rows}) + ['all']:
            for label in labels:
                group = [h for h in rows if h['tag'] == tag and h['label'] == label and (name == 'all' or h['map'] == name)]
                if not group:
                    continue
                wins = sum(1 for h in group if win_label[tuple(h[k] for k in KEY)] == label and h['eliminated_s'] == '')
                elim = [number(h['eliminated_s']) / 60 for h in group if h['eliminated_s'] != '']
                print(f'| {tag} | {name} | {label} | {len(group)} | {statistics.mean(number(h["place"]) for h in group):.2f} | '
                      f'{statistics.mean(scored[id(h)][0] for h in group):+.3f} | '
                      f'{wins} | {len(elim)} | {sum(scored[id(h)][1] for h in group)} | {statistics.mean(elim) if elim else 0:.1f} | '
                      f'{statistics.mean(number(h["kill_value"]) for h in group):.0f} / '
                      f'{statistics.mean(number(h["loss_value"]) for h in group):.0f} |')
    if len(labels) == 1:
        report_ffa_tags(args, valid, rows, scored)
        return
    # Per game, each label's mean over its houses; the candidate against the control in the same games.
    per_game = defaultdict(lambda: defaultdict(list))
    for h in rows:
        per_game[tuple(h[k] for k in KEY)][h['label']].append(scored[id(h)])
    mean = lambda values: (statistics.mean(v[0] for v in values), statistics.mean(1.0 if v[1] else 0.0 for v in values))
    print(f'\nPer game (mean over a label\'s houses), against {control} in the same games '
          f'({"interval of the score against 0.5" if legacy else "difference = score - control score, 95% bootstrap"}):\n')
    summaries = activation.summarise(rows, args.activation_rows, activation.load_registry())
    if summaries:
        print('\nActivation (tests/ai/activation.py): an arm whose behaviour reached its effect in fewer than half of '
              'its house-games is NOT TESTED, whatever its score.\n')
        print('\n'.join(activation.table(summaries)))
    print(f'\n| Label | Games | Score | Control score | {"95% CI" if legacy else "Difference (95% CI)"} | '
          'Alive at a time-out (share of houses) own / control | Verdict |')
    print('|---|---|---|---|---|---|---|')
    for label in labels:
        if label == control:
            continue
        pairs = []
        for by_label in per_game.values():
            if label in by_label and control in by_label:
                (a, da), (b, db) = mean(by_label[label]), mean(by_label[control])
                pairs.append((a, b, da, db))
        c = match_score.compare(pairs, 20261017, args.scoring)
        if not c:
            continue
        interval = f'{c.low:.2f}-{c.high:.2f}' if legacy else f'{c.difference:+.3f} ({c.low:+.2f}..{c.high:+.2f})'
        print(f'| {label} | {c.n} | {c.candidate:+.3f} | {c.control:+.3f} | {interval} | '
              f'{100 * statistics.mean(p[2] for p in pairs):.0f}% / {100 * statistics.mean(p[3] for p in pairs):.0f}% | '
              f'{activation.verdict(label, f"{c.verdict} {control}", summaries)} |')
    timeouts = sum(1 for g in valid.values() if not g['winner_label'])
    print(f'\nTime-outs (two or more houses alive at the limit): {timeouts} of {len(valid)}')


def report_ffa_tags(args, valid, rows, scored):
    """One label for every house: each tag's mean house score per game (in a game of equals this is
    the time-out penalty: -0.25 x survivors / houses, 0 when one house is left) paired with the
    control tag's game on the same map and seed."""
    tags = sorted(args.tags)
    control = args.baseline_tag or tags[0]
    per_game = defaultdict(list)
    for h in rows:
        per_game[tuple(h[k] for k in KEY)].append(scored[id(h)])
    by_setup = defaultdict(dict)
    for key, values in per_game.items():
        game = dict(zip(KEY, key))
        by_setup[(game['difficulty'], game['map'], game['seed'])][game['tag']] = (
            statistics.mean(v[0] for v in values), 0.0 if valid[key]['winner_label'] else 1.0)
    print(f'\nPer game (mean house score), each tag against tag {control} on the same map and seed '
          f'(difference = score - control score, 95% bootstrap; time-out = two or more houses alive at the limit):\n')
    print('| Tag | Games | Score | Control score | Difference (95% CI) | Time-outs own / control | Verdict |')
    print('|---|---|---|---|---|---|---|')
    for tag in tags:
        if tag == control:
            continue
        pairs = [(s[tag][0], s[control][0], s[tag][1] > 0, s[control][1] > 0)
                 for s in by_setup.values() if tag in s and control in s]
        c = match_score.compare(pairs, 20261017, args.scoring)
        if not c:
            continue
        print(f'| {tag} | {c.n} | {c.candidate:+.3f} | {c.control:+.3f} | {c.difference:+.3f} ({c.low:+.2f}..{c.high:+.2f}) | '
              f'{sum(p[2] for p in pairs)} / {sum(p[3] for p in pairs)} | {c.verdict} {control} |')
    for tag in tags:
        group = [g for g in valid.values() if g['tag'] == tag]
        print(f'\nTag {tag} time-outs (two or more houses alive at the limit): '
              f'{sum(1 for g in group if not g["winner_label"])} of {len(group)}')


def longest_inside(rows, share):
    """Longest run of consecutive sampled minutes with at least `share` of the army inside the base."""
    best = run_length = 0
    for r in sorted(rows, key=lambda r: int(r['minute'])):
        army = number(r['army_value'])
        inside = army > 0 and number(r['inside_value']) >= share * army
        run_length = run_length + 1 if inside else 0
        best = max(best, run_length)
    return best


def report_ffa_army(args, games, houses, waves, army):
    """Where the armies stand and how the free-for-all goes, per tag and map (docs/formations.md,
    "Free-for-all: the army deploys")."""
    print('\n| Tag | Map | Games | Ended (one left) | Game min | First elimination min | Eliminated per game | '
          'Waves per house | Wave members (median) | Army outside base | Free reserve inside base | '
          'Garrisoned house-minutes | Longest 80%-inside stretch min (median / max) |')
    print('|---|---|---|---|---|---|---|---|---|---|---|---|---|')
    for tag in sorted(args.tags):
        for name in sorted({g['map'] for g in games if g['tag'] == tag}):
            group = [g for g in games if g['tag'] == tag and g['map'] == name and not g['error']]
            if not group:
                continue
            keys = {tuple(g[k] for k in KEY) for g in group}
            hs = [h for h in houses if tuple(h[k] for k in KEY) in keys]
            ws = [w for w in waves if tuple(w[k] for k in KEY) in keys]
            rows = [a for a in army if tuple(a[k] for k in KEY) in keys and int(a['minute']) >= 3
                    and number(a['army_value']) > 0]
            ended = sum(1 for g in group if g['winner'] not in ('', '-1'))
            length = [number(g['end_s']) / 60 for g in group]
            firsts = []
            for key in keys:
                elim = [number(h['eliminated_s']) / 60 for h in hs if tuple(h[k] for k in KEY) == key and h['eliminated_s']]
                firsts.append(min(elim) if elim else float('inf'))
            finite = [f for f in firsts if f != float('inf')]
            first_text = (f'{statistics.median(firsts):.1f}' if len(finite) * 2 > len(firsts) else f'>{args.minutes}') + \
                f' ({len(finite)}/{len(firsts)} games)'
            outside = sum(number(a['outside_value']) for a in rows) / max(1, sum(number(a['army_value']) for a in rows))
            roles_measured = bool(rows) and all(
                a.get('roles_measured') not in ('0', 0) and
                all(a.get(f) not in ('', None) and number(a[f]) >= 0
                    for f in ('free_value', 'free_inside_value')) for a in rows)
            if roles_measured:
                free = sum(number(a['free_value']) for a in rows)
                free_inside = sum(number(a['free_inside_value']) for a in rows) / max(1, free)
                free_inside_text = f'{free_inside:.0%}'
            else:
                free_inside_text = 'n/a (unmeasured)'
            garrisoned_rows = [a for a in rows if a.get('garrisoned') in ('0', '1')]
            garrisoned_text = (f'{sum(a["garrisoned"] == "1" for a in garrisoned_rows) / len(garrisoned_rows):.0%}'
                               if garrisoned_rows else 'n/a (unmeasured)')
            stretches = []
            for key in keys:
                for house in {a['house'] for a in rows if tuple(a[k] for k in KEY) == key}:
                    stretches.append(longest_inside([a for a in rows if tuple(a[k] for k in KEY) == key
                                                     and a['house'] == house], 0.8))
            members = [number(w['members']) for w in ws]
            print(f'| {tag} | {name} | {len(group)} | {ended} | {statistics.mean(length):.1f} | {first_text} | '
                  f'{sum(1 for h in hs if h["eliminated_s"]) / len(group):.2f} | {len(ws) / max(1, len(hs)):.1f} | '
                  f'{statistics.median(members) if members else 0:.0f} | {outside:.0%} | {free_inside_text} | '
                  f'{garrisoned_text} | {statistics.median(stretches) if stretches else 0:.0f} / '
                  f'{max(stretches) if stretches else 0} |')


def report(args):
    results = Path(args.results)
    if args.ffa and any('@infantry-v' in label for label in args.ffa.split(',')):
        print('Infantry startup/effect evidence retained in infantry-balance*.csv.')
        print('No within-game/unpaired verdict: use infantry-balance-report.py against same-seed all-v7 controls.')
        print('Collection completion is not gameplay qualification; paired scores and targeted regressions are required.')
        return
    tags = set(args.tags or [args.tag]) | ({args.baseline_tag} if args.baseline_tag else set())
    args.tags = tags
    keep = lambda r: r['tag'] in tags and (args.difficulty_filter is None or r['difficulty'] == args.difficulty_filter)
    extra = Path(args.baseline_results) if args.baseline_results else None
    if extra and extra.resolve() == results.resolve():
        extra = None

    def load(name):
        rows = [r for r in read(results / name) if keep(r)]
        if extra:
            rows += [r for r in read(extra / name) if keep(r) and r['tag'] == args.baseline_tag]
        return rows
    games, houses = load('games.csv'), load('houses.csv')
    args.activation_rows = load('activation.csv')
    if args.ffa:
        report_ffa(args, games, houses)
        report_ffa_army(args, games, houses, load('waves.csv'), load('army.csv'))
        return
    other = lambda rows: [r for r in rows if r['tag'] != args.baseline_tag]
    report_pairs(args, games, houses, other(load('samples.csv')), other(load('waves.csv')))


parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument('--build-dir', default=str(root / 'build'))
parser.add_argument('--results', required=True,
                    help='Directory for games.csv, houses.csv, samples.csv, army.csv, waves.csv')
parser.add_argument('--scratch', help='Directory for the probe binary and the (deleted) run directories '
                                      '(default: leased agent scratch, removed after a successful batch)')
parser.add_argument('--tag', default='cy1', help='Label of the code variant being measured')
parser.add_argument('--tags', nargs='+', help='Report: the tags to include (default --tag)')
parser.add_argument('--difficulty', choices=('hard', 'brutal'), default='hard')
parser.add_argument('--difficulty-filter', choices=('hard', 'brutal'), help='Report: only this difficulty (default all)')
parser.add_argument('--minutes', type=int, default=80, help='Game minutes before a game is a time-out')
parser.add_argument('--wall-timeout', type=int, default=3600)
parser.add_argument('--maps', nargs='+', default=list(MAPS))
parser.add_argument('--tech', nargs='+', type=int, choices=range(1, 10), metavar='N',
                    help='1v1: play every map at each of these tech levels (a copy of the map with [BASIC] TechLevel=N; '
                         'games.csv names the map <map>@t<N>; tests/ai/tech-bands.py lists where the bands change)')
parser.add_argument('--seeds', nargs='+', type=int)
parser.add_argument('--pairs', help='1v1 label pairs x:y,x:y (each played with both assignments)')
parser.add_argument('--ffa', help='Free-for-all: one label for self-play, two labels split evenly, or one per house '
                    '(four houses by default; use --houses for six)')
parser.add_argument('--game-options', type=Path,
                    help='[Game Options] INI for every game (default: the lobby defaults; rs<size>-<mod> maps: '
                         'tests/performance/data/stefan-game-options.ini)')
parser.add_argument('--map-mod', help='The mod a bundled (not rs<size>-<mod>) map plays, e.g. dunecity for the '
                    '3waysplit city game; default the harness default (vanilla, no city simulation)')
parser.add_argument('--control', help='FFA report: the label every other label is compared with (default the second --ffa label)')
parser.add_argument('--baseline-tag', help='Report: compare with this tag (another code version, e.g. the last release): '
                                           '1v1 pairings side by side in the same setup; a one-label FFA game by game '
                                           '(default the first tag in sort order)')
parser.add_argument('--baseline-results', help='Directory of the --baseline-tag rows (default --results)')
parser.add_argument('--baseline', help='1v1 report: also pair each first label with this label\'s side against the same '
                                       'opponent in the same setups (e.g. the old default, for a candidate v none)')
parser.add_argument('--all-houses', action='store_true', help='1v1: every seed with all house pairs (see --houses)')
parser.add_argument('--houses', nargs='+', choices=sorted(HOUSE_NUMBERS),
                    help='1v1: every pair of these houses (default Atreides/Harkonnen/Ordos). '
                         'FFA: playing houses in slot order (default Harkonnen/Atreides/Ordos/Sardaukar); '
                         'list all six for six-player self-play')
parser.add_argument('--house-offset', type=int, default=0,
                    help='1v1: the house pair of the first seed (the pair cycles with the seed\'s position plus this), '
                         'so a run split by seed across machines plays the pairs the whole list would')
parser.add_argument('--seed-per-map', type=int, default=0, metavar='STRIDE',
                    help='1v1: map i of --maps plays seed + i * STRIDE (0 = every map the same seed), so a per-game '
                         'draw from seed and house (the Bounded mix) differs by map')
parser.add_argument('--jobs', type=int, default=4, help='Games played in parallel')
parser.add_argument('--ai-telemetry', action='store_true', help='Keep the AI decision log (events.jsonl)')
parser.add_argument('--rebuild', action='store_true', help='Rebuild the probe binary even if one exists')
parser.add_argument('--env', action='append', default=[], metavar='KEY=VALUE',
                    help='Set an environment variable for every game played (repeatable): the engine\'s '
                         'experiment-only overrides, e.g. DUNECITY_TEST_FREE_PLANE_SECONDS=120')
parser.add_argument('--report', action='store_true')
parser.add_argument('--minutes-shown', default='5,10,15,20,30,40,60', help='Report: economy table minutes')
parser.add_argument('--adjudicate', type=float, default=1000,
                    help='Report, --scoring legacy only: a time-out goes to the side ahead on killed unit value by at '
                         'least this many credits')
match_score.add_arguments(parser)
args = parser.parse_args()
infantry_ffa = bool(args.ffa and any('@infantry-v' in label for label in args.ffa.split(',')))
if args.seeds is None:
    args.seeds = list(range(9461, 9485)) if infantry_ffa else [8101, 8202, 8303, 8404, 8505, 8606]
if infantry_ffa and args.houses is None:
    args.houses = ['neutral', 'atreides', 'ordos', 'mercenary']
apply_env(args)
if bool(args.pairs) == bool(args.ffa):
    parser.error('Give exactly one of --pairs and --ffa.')
if args.ffa:
    houses = args.houses or FFA_HOUSES
    labels = args.ffa.split(',')
    if len(houses) < 3 or len(set(houses)) != len(houses):
        parser.error('FFA needs at least three distinct houses.')
    if len(labels) not in (1, 2, len(houses)) or any(not label for label in labels):
        parser.error('FFA needs one label, two balanced labels, or one label per house.')
    if len(labels) == 2 and len(houses) % 2:
        parser.error('Two-label FFA needs an even number of houses.')
if args.report:
    report(args)
else:
    run(args)
