#!/usr/bin/env python3
"""One real-game scenario per invocation, with one or two outcome assertions."""
import argparse
import gzip
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile
import time

from native_probe import HERE, ROOT, build_probe, profile_env
from probe_profile import discard_profile_assets, restore_fixture_revisions
CASES = ('classic_4ai_skirmish', 'dunecity_4ai_skirmish', 'determinism_same_seed',
         'save_roundtrip', 'multiplayer_two_player', 'campaign_start', 'hospital_heals',
         'garrisons', 'ai_planes', 'ai_turrets', 'spice_income',
         'agent_seat', 'dunecity_sit', 'planned_concrete', 'ai_turret_upkeep', 'street_fight_map',
         'bench_log_budget', 'dunecity_campaign', 'menu_skin_modern', 'dune2r_local_art')
SIDES = ','.join(f'{house}:{house + 1}:qBotHard' for house in range(4))


def rows(text, marker):
    return [dict(re.findall(r'(\w+)=([^\s]+)', line.split(marker + ':', 1)[1]))
            for line in text.splitlines() if marker + ':' in line]


def campaign(build, out, *arguments, audit=False, harvester_limit=None):
    env = dict(os.environ)
    if harvester_limit is not None:
        env['BALANCE_HARVESTER_LIMIT'] = str(harvester_limit)
    if audit:
        env['BALANCE_DUNECITY_AUDIT'] = '1'
    subprocess.run([sys.executable, str(HERE / 'run-campaign-balance.py'),
                    '--build-dir', str(build), '--output-dir', str(out), '--headless-assets',
                    '--path-workers', '1', '--wall-timeout', '240', *arguments], env=env, check=True)
    return (out / 'run.log').read_text(errors='replace'), json.loads((out / 'summary.json').read_text())


def skirmish(build, out, mod, *, minutes=20):
    return campaign(build, out, '--scenario', '--mod', mod, '--local-spectator', '--minutes', str(minutes),
                    '--scenario-sides', SIDES, '--seed', '7301', '--skirmish',
                    'size=160,base=medium,army=0,city=0,seed=7301,tech=9,credits=10000,symmetric=1', audit=mod == 'dunecity')


def four_ai(build, out, mod):
    text, summary = skirmish(build, out, mod)
    houses = rows(text, 'SCENARIO_HOUSE')
    if len(houses) != 4 or {int(house['house']) for house in houses} != set(range(4)):
        raise AssertionError('The real game did not finish with all four AI houses accounted for')
    samples = rows(text, 'ELIMINATION_SAMPLE')
    if mod == 'vanilla':
        attackers = {int(row['house']) for row in summary['attacks']}
        failed = []
        for house in houses:
            number = int(house['house'])
            own = [row for row in samples if int(row['house']) == number]
            built = max(int(row['structures']) for row in own) > int(own[0]['structures'])
            army = int(house['army_units']) > 0
            combat = int(house['kill_value']) + int(house['loss_value']) > 0 or number in attackers
            if not (built and army and combat):
                failed.append(dict(house=number, built=built, army=army, attacked_or_combat=combat))
        if failed:
            raise AssertionError(f'Classic AI did not build, keep units, and attack: {failed}')
    else:
        rooms = rows(text, 'QUANTBOT_ROOM')
        economy = rows(text, 'DUNECITY_ECONOMY')
        failed = []
        for house in houses:
            number = house['house']
            zones = any(row['house'] == number and int(row['zones']) > 0 for row in rooms)
            income = any(row['house'] == number and int(row['spice_gross']) + int(row['tax_gross']) > 0 for row in economy)
            if not (zones and income):
                failed.append(dict(house=number, zones=zones, income=income))
        if failed:
            raise AssertionError(f'DuneCity AI did not zone and earn income: {failed}')
        tech_samples = [row for row in rows(text, 'DUNECITY_TECH_SAMPLE') if row.get('allocation_ready') == '1']
        if not tech_samples:
            raise AssertionError('Expected at least one ready DUNECITY_TECH_SAMPLE allocation snapshot')
        bad_totals = [row for row in tech_samples if int(row.get('display_goal_total_bps', -1)) != 10000]
        if bad_totals:
            raise AssertionError(f'Army allocation Goal % did not sum to 100.00%: {bad_totals[:4]}')


def inland_refinery(build, out, *arguments):
    """Moshpit with Garbages starts every house on rock with no sand in building range: each AI must still
    build its Refinery and have a harvester within five minutes."""
    text, _ = campaign(build, out, '--scenario', '--local-spectator', '--minutes', '5', '--seed', '43',
                       '--scenario-sides', SIDES, '--custom-map',
                       str(ROOT / 'data/maps/skirmish/Classic/4P - 128x128 - Moshpit with Garbages.ini'), *arguments)
    harvesters = {int(row['house']): int(row['harvesters']) for row in rows(text, 'ELIMINATION_SAMPLE')}
    if len(harvesters) != 4 or not all(harvesters.values()):
        raise AssertionError(f'AI houses without sand in building range never got an income: harvesters {harvesters}')


def losing_houses_rebuild(build, out, *arguments):
    """All against Atreides: four Hard houses keep losing their army to one Brutal house, and must still
    rebuild their harvesters. Without that they share about 40 after sixteen minutes, with it about 130."""
    sides = ','.join(f'{house}:{2 if house == 1 else 1}:qBot{"Brutal" if house == 1 else "Hard"}' for house in range(5))
    text, _ = campaign(build, out, '--scenario', '--local-spectator', '--minutes', '16', '--seed', '1',
                       '--scenario-sides', sides, '--custom-map',
                       str(ROOT / 'data/maps/skirmish/Classic/5P - 128x128 - All against Atreides.ini'), *arguments)
    harvesters = {int(row['house']): int(row['harvesters']) for row in rows(text, 'ELIMINATION_SAMPLE')}
    if len(harvesters) != 5 or sum(count for house, count in harvesters.items() if house != 1) < 80:
        raise AssertionError(f'Hard houses that lost their army never rebuilt their economy: harvesters {harvesters}')


def idle_money_builds_factories(build, out, *arguments):
    """Hard against Hard on Snake Pass: a house with money lying idle must add vehicle factories, not an endless
    run of silos. Without that the two share 5 factories of any kind after 21 minutes, with it more than 10."""
    text, _ = campaign(build, out, '--scenario', '--local-spectator', '--minutes', '21', '--seed', '1',
                       '--scenario-sides', '0:1:qBotHard,1:2:qBotHard', '--custom-map',
                       str(ROOT / 'data/maps/skirmish/Classic/4P - 128x128 - Snake Pass.ini'), *arguments)
    last = {int(row['house']): row for row in rows(text, 'ELIMINATION_SAMPLE')}
    state = {house: dict(factories=int(row['factories']), credits=int(row['credits'])) for house, row in last.items()}
    if len(state) != 2 or sum(house['factories'] for house in state.values()) < 8:
        raise AssertionError(f'Rich AI houses never added factories: {state}')


def harvester_override(build, out):
    """Game Options "Override max. number of harvesters" decides the AI fleet: with 0 (unlimited) two Medium houses
    grow past their difficulty's 15, and with 6 they stop there."""
    for limit in (0, 6):
        text, _ = campaign(build, out / str(limit), '--scenario', '--local-spectator', '--minutes', '16', '--seed', '1',
                           '--scenario-sides', '0:1:qBotMedium,1:2:qBotMedium', '--custom-map',
                           str(ROOT / 'data/maps/skirmish/Classic/4P - 128x128 - Snake Pass.ini'), harvester_limit=limit)
        peak = {}
        for row in rows(text, 'ELIMINATION_SAMPLE'):
            peak[int(row['house'])] = max(peak.get(int(row['house']), 0), int(row['harvesters']))
        if len(peak) != 2 or not all(count > 15 if limit == 0 else 0 < count <= limit for count in peak.values()):
            raise AssertionError(f'AI houses ignored the harvester override {limit}: most harvesters {peak}')


def turret_upkeep(build, out):
    """Concrete Required campaign with a support partner: every turret an AI places stands on concrete
    (or had its own concrete slab laid on that tile right before combat blew it up mid-build),
    and no AI leaves a damaged turret unrepaired while it has the credits to repair it."""
    text, _ = campaign(build, out, '--scenario', '--level', '8', '--minutes', '25', '--seed', '7301')
    houses = {row['house']: row for row in rows(text, 'SCENARIO_HOUSE')}
    turrets = [row for row in rows(text, 'SCENARIO_TURRETS') if 'qBot' in row['players']]
    if not any(int(row['turrets']) for row in turrets):
        raise AssertionError('No AI house built a turret, so the scenario measured nothing')
    bare = []
    if any(int(row['bare']) for row in turrets):
        slabs_laid = {}
        turrets_built = {}
        for telemetry in (out / 'profile').rglob('events.jsonl'):
            for line in telemetry.read_text(errors='replace').splitlines():
                record = json.loads(line)
                house_id = str(record.get('house'))
                event = record.get('event')
                data = record.get('data') or {}
                if event == 'placement_result' and data.get('item') == 14 and data.get('success') == 1:
                    slabs_laid.setdefault((house_id, data.get('x'), data.get('y')), []).append(record['cycle'])
                elif event == 'object_built' and data.get('item') in (3, 12):
                    turrets_built.setdefault((house_id, data.get('x'), data.get('y')), []).append(record['cycle'])
        for row in turrets:
            if not int(row['bare']):
                continue
            coords = [tuple(int(part) for part in pair.split(':'))
                      for pair in row.get('bare_at', '-').split(',') if ':' in pair]
            unprepared = []
            for x, y in coords:
                built_cycles = turrets_built.get((row['house'], x, y), [])
                slab_cycles = slabs_laid.get((row['house'], x, y), [])
                if not built_cycles or not any(0 < built_cycles[-1] - s <= 2500 for s in slab_cycles):
                    unprepared.append((x, y))
            if not coords or unprepared:
                bare.append(dict(row, unprepared=unprepared))
    neglected = [row for row in turrets if int(row['unrepaired']) and int(houses[row['house']]['credits']) >= 5]
    if bare or neglected:
        raise AssertionError(f'AI turrets on bare rock {bare} or left damaged {neglected}')


def deterministic(build, out):
    digests = []
    for number in range(2):
        text, _ = skirmish(build, out / str(number), 'vanilla', minutes=2)
        digests.append([row['digest'] for row in rows(text, 'PROBE_DIGEST') if row.get('final') == '1'])
    if len(digests[0]) != 1 or digests[0] != digests[1]:
        raise AssertionError(f'Same-seed games have different final state digests: {digests}')


def feature(build, out, include, entry, *, skin=3):
    binary = build_probe(build, include, entry)
    env = profile_env(out, 'dunecity', skin=skin)
    env.update(SCENARIO_OUT=str(out), BALANCE_SEED='42')
    with (out / 'run.log').open('w') as log:
        subprocess.run([str(binary), '--window', '--showlog', '--non-interactive'], cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=240)
    if 'SCENARIO_PASS:' not in (out / 'run.log').read_text(errors='replace'):
        raise AssertionError(f'Native scenario did not complete its outcome assertions: {out / "run.log"}')
    discard_profile_assets(out / 'profile')


def saves(build, out):
    from concurrent.futures import ThreadPoolExecutor
    import shutil
    binary = build_probe(build, 'save-roundtrip-probe.inc', 'runSaveRoundtripProbe')
    sources = sorted((ROOT / 'scenarios/data/saves').glob('*.dls.gz'))

    def run_one(source):
        case = out / source.name.removesuffix('.dls.gz')
        case.mkdir()
        save = case / 'historical.dls'
        with gzip.open(source, 'rb') as compressed, save.open('wb') as unpacked:
            shutil.copyfileobj(compressed, unpacked)
        env = profile_env(case)
        restore_fixture_revisions(case / 'profile', [save])
        env.update(SAVE_PROBE_SAVE=str(save), SAVE_PROBE_OUT=str(case), SAVE_PROBE_LABEL=case.name)
        with (case / 'run.log').open('w') as log:
            subprocess.run([str(binary), '--window', '--showlog', '--non-interactive'], cwd=case, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
        if 'SCENARIO_PASS: save_roundtrip' not in (case / 'run.log').read_text(errors='replace'):
            raise AssertionError(f'Historical save did not round-trip: {source.name}')
        discard_profile_assets(case / 'profile')

    with ThreadPoolExecutor(max_workers=min(4, len(sources) or 1)) as pool:
        for future in [pool.submit(run_one, source) for source in sources]:
            future.result()


def portable_mode(build, out):
    """The portable mode switch brings the player's files to UserData beside the game and takes them back;
    while it is on, nothing is written to the profile."""
    import shutil
    folder, home = out / 'portable', out / 'home'
    home.mkdir()
    app = build / 'bin/dunecity.app'
    if app.is_dir():
        shutil.copytree(app, folder / app.name, copy_function=os.link, symlinks=True)
        binary = folder / app.name / 'Contents/MacOS/dunecity'
    else:
        shutil.copytree(build / 'bin', folder, copy_function=os.link, symlinks=True)
        binary = folder / 'dunecity'
    marker = folder / 'portable.txt'
    marker.write_text('import\n')  # What the switch in Options writes.
    profile = home / ('Library/Application Support/Dune City' if sys.platform == 'darwin' else 'DuneCity')
    (profile / 'save').mkdir(parents=True)
    (profile / 'save/mine.dls').write_text('first')
    env = {key: value for key, value in os.environ.items() if key not in ('DUNECITY_USERDIR', 'APPIMAGE')}
    # Both profile roots point into the results, so a broken build cannot touch the real profile.
    env.update(CFFIXED_USER_HOME=str(home), XDG_CONFIG_HOME=str(home), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', SDL_RENDER_DRIVER='software')
    user = folder / 'UserData'

    def start(until, problem):
        game = subprocess.Popen([str(binary), '--window', '--non-interactive'], cwd=out, env=env,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            deadline = time.monotonic() + 60
            while not until():
                if game.poll() is not None or time.monotonic() > deadline:
                    raise AssertionError(problem)
                time.sleep(0.2)
        finally:
            game.kill()
            game.wait()

    start(lambda: (user / 'Dune City.ini').is_file() and (user / 'mods').is_dir(), f'Portable mode did not fill {user}')
    stray = [path for path in home.rglob('*') if path.is_file() and path != profile / 'save/mine.dls']
    if stray:
        raise AssertionError(f'Portable mode wrote to the user profile: {stray[:5]}')
    if (user / 'save/mine.dls').read_text() != 'first' or marker.read_text():
        raise AssertionError('Switching portable mode on did not bring the saves along')
    (user / 'save/mine.dls').write_text('second')
    marker.write_text('export\n')
    start(lambda: not marker.exists(), 'Switching portable mode off did not finish')
    if (profile / 'save/mine.dls').read_text() != 'second' or not (profile / 'Dune City.ini').is_file():
        raise AssertionError('Switching portable mode off did not bring the saves back')
    shutil.rmtree(folder)


def builder(build, out):
    from agent_seat import Game
    from builder_policy import scripted_orders
    with Game(build, out, minutes=3, seed=42, level=4, timeout=180) as game:
        while not game.state['done']:
            game.send_orders(scripted_orders(game.state))
            game.advance(30)
        final = game.end_game()
    if final['activation']['placed_buildings'] <= 0:
        raise AssertionError('External builder never completed a real planned building')
    if final['economy']['army_value_built'] <= 0:
        raise AssertionError('External builder never produced a real combat unit')
    (out / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')


def informed_seat(build, out):
    """Informed benchmark seat: game pages, exact intelligence, army directives, same-turn order fixes, journal;
    informed-v2: the attack-only order, wave alerts and the army's combat record."""
    from agent_seat import Game
    import agent_seat_informed as informed
    out = out / 'informed'
    spec = 'size=64,base=medium,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1'
    with Game(build, out, skirmish=spec, house='atreides', partner_difficulty='brutal', enemy_difficulty='hard',
              observer=True, informed=True, minutes=3, seed=42, timeout=180) as game:
        catalog = game.request('get_catalog')
        brief = informed.build_brief(catalog, game.state, deadline=180)
        missing = [page for page in ('## Initial conditions', '## Your tech tree (Atreides)', '## Enemy weapons', '## Terrain')
                   if page not in brief]
        if missing:
            raise AssertionError(f'Informed brief lacks {missing}')
        # The hosted brief every player's model gets: a line for each item, and each producer's levels.
        hosted, house = informed.build_brief(catalog, game.state, deadline=None, revision=2), catalog['seat_house']
        if 'one per five harvesters' not in hosted or 'two per Repair Yard' not in hosted:
            raise AssertionError('Hosted builders lack the Carryall sizing rule')
        tech = next(h for h in catalog['houses'] if h['seat'])['tech_level']
        unexplained = [item['name'] for item in catalog['items'] if house in item['houses']
                       and f"- {item['name']} (item {item['id']}): " not in hosted]
        upgrades = hosted.split('## Upgrades', 1)[-1].split('\n## ', 1)[0]
        unlisted = [item['name'] for item in catalog['items'] if (row := item['houses'].get(house))
                    and row['upgrade_level'] > 0 and row['tech_level'] <= tech and row.get('builder')
                    and not any(line.startswith(f"- {row['builder']} ") and f"level {row['upgrade_level']}: " in line
                                and item['name'] in line for line in upgrades.splitlines())]
        if unexplained or unlisted or 'Power has no effect on speed' not in hosted:
            raise AssertionError(f'Hosted brief lacks roles for {unexplained} or upgrade levels for {unlisted}')
        intel = informed.Intelligence(catalog)
        if '- Harkonnen: army ' not in intel.section(game.state):
            raise AssertionError('Intelligence does not report the enemy army')
        journal = informed.DecisionJournal(out / 'decision-journal.jsonl')
        reply = dict(decisions=[dict(decision='Order the army to attack now.', why='The starting armies are equal.',
                                     assumptions=['QuantBot has a free ground wave'], expect='A wave launches.', check_at='0:30')])
        journal.commit(journal.validate(reply, now=0, deadline=180, required=True),
                       turn=game.turn_id, metrics=intel.metrics)
        # A rejected order is corrected on the same paused turn before time moves.
        rejected = game.send_orders([dict(op='army', command='charge')])['results'][0]
        if rejected['ok'] or 'attack, retreat or auto' not in rejected['reason']:
            raise AssertionError(f'Unknown army command was not rejected: {rejected}')
        seconds = game.state['seconds']
        fixed = game.send_orders([dict(op='army', command='attack')], batch=1)['results'][0]
        if not fixed['ok'] or game.get_state()['seconds'] != seconds:
            raise AssertionError(f'Same-turn fix was not applied on the paused turn: {fixed}')
        attack = game.advance(10)['partner']['army_directive']
        if attack['attacks_launched'] != 1 or attack['last_result'].get('status') != 'launched':
            raise AssertionError(f'Attack directive did not launch a QuantBot wave: {attack}')
        game.send_orders([dict(op='army', command='retreat')])
        partner = game.advance(10)['partner']
        if partner['army_directive']['last_result'].get('status') != 'withdrawing' or partner['posture_name'] == 'offensive':
            raise AssertionError(f'Retreat directive did not recall the army: {partner}')
        game.send_orders([dict(op='army', command='auto')])
        state = game.advance(15)
        if state['partner']['army_directive']['mode'] != 'auto':
            raise AssertionError(f'Auto did not hand the timing back to QuantBot: {state["partner"]}')
        intel.section(state)
        if 'DUE FOR REVIEW' not in journal.view(intel.metrics):
            raise AssertionError('The decision did not come due for review at its check time')
        review = dict(reviews=[dict(id='D1', verdict='correct', evidence='attacks launched 1', lesson='')])
        journal.commit(journal.validate(review, now=state['seconds'], deadline=180, required=False),
                       turn=game.turn_id, metrics=intel.metrics)
        summary = journal.summary('Scenario game.', intel.metrics)
        if '- D1 (0:00): Order the army to attack now.' not in summary:
            raise AssertionError(f'Reviewed decision missing from the game summary:\n{summary}')
        final = game.end_game()
    (out / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')
    # informed-v2 (1.6.0): attack is the only army order; every wave and what the army traded reach the model.
    out = out.parent / 'informed-v2'
    with Game(build, out, skirmish=spec, house='atreides', partner_difficulty='brutal', enemy_difficulty='hard',
              observer=True, informed=2, minutes=2, seed=42, timeout=180) as game:
        catalog = game.request('get_catalog')
        if '"retreat"' in informed.build_brief(catalog, game.state, deadline=120, revision=2):
            raise AssertionError('The informed-v2 brief still offers the retreat order')
        retreat = game.send_orders([dict(op='army', command='retreat')])['results'][0]
        if retreat['ok'] or 'no retreat or auto order' not in retreat['reason']:
            raise AssertionError(f'informed-v2 accepted a retreat order: {retreat}')
        attack = game.send_orders([dict(op='army', command='attack')], batch=1)['results'][0]
        if not attack['ok']:
            raise AssertionError(f'informed-v2 rejected the same-turn attack order: {attack}')
        state = game.advance(10)
        management = state['management']
        alerts = [alert for alert in state['alerts'] if alert['event'] == 'wave_launched']
        if (state['partner']['readiness'].get('waves_launched') != 1 or len(management['waves']) != 1
                or not management['waves'][0]['ordered'] or len(alerts) != 1 or not alerts[0]['ordered']):
            raise AssertionError(f"The ordered wave was not counted and announced: {management['waves']} {alerts}")
        if set(management['army_record']) != set(informed.ARMY_FIELDS) or 'damage_taken' not in management:
            raise AssertionError(f"The army combat record is missing: {management.get('army_record')}")
        intel = informed.Intelligence(catalog, revision=2)
        section = intel.section(state)
        transport = state['fleet']['transport']
        if (f"QuantBot baseline {transport['baseline']} " not in section or 'Unassigned pickups' not in section
                or f"Carryalls: {transport['owned']} owned" not in section):
            raise AssertionError(f'The builder lacks transport demand or supply: {section}')
        if 'ARMY COMBAT' not in section or 'NEW wave 1 at ' not in section:
            raise AssertionError(f'Intelligence does not report the army combat and the new wave:\n{section}')
        state = game.advance(30)
        if 'This turn (' not in intel.section(state) or '\n| 1 | ' not in intel.combat_page(state, '# Army combat'):
            raise AssertionError('Army combat lacks the turn line or the wave table')
        final = game.end_game()
    (out / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')


def last_building_loss(build, out):
    """1.7.0 All against Atreides rule: the seat loses the moment its last building is gone, even with units
    left; an MCV-only start has not lost anything yet."""
    from agent_seat import Game
    out = out / 'last-building'
    spec = 'size=64,base=none,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1'
    with Game(build, out, skirmish=spec, house='atreides', partner_difficulty='brutal', enemy_difficulty='hard',
              observer=True, minutes=2, seed=42, timeout=180, loss_on_last_building=True) as game:
        state = game.state
        if not state['match'].get('loss_on_last_building') or 'last building' not in state['match']['objective']:
            raise AssertionError(f"The state does not announce the last-building rule: {state['match']}")
        for _ in range(6):
            if state['done'] or state['buildings']:
                raise AssertionError(f"The MCV start ended or owned a building before deploying: {state['outcome']}")
            mcv = next((row for row in state.get('mcvs', []) if row['can_deploy']), None)
            if mcv:
                break
            state = game.advance(5)
        else:
            raise AssertionError('The starting MCV never became deployable')
        deployed = game.send_orders([dict(op='deploy', unit=mcv['id'])])['results'][0]
        state = game.advance(5)
        if not deployed['ok'] or state['done'] or len(state['buildings']) != 1:
            raise AssertionError(f"The deployed MCV did not leave one standing building: {deployed} {state['buildings']}")
        seconds = state['seconds']
        demolished = game.send_orders([dict(op='demolish', builder=state['buildings'][0]['id'])])['results'][0]
        state = game.get_state()
        units = sum(row['count'] for row in state['army'].values())
        if (not demolished['ok'] or not state['done'] or state['outcome'] != 'lost' or state['buildings']
                or not units or state['seconds'] != seconds):
            raise AssertionError(f"Losing the last building with {units} units left did not end the game as lost at "
                                 f"{seconds}s: {demolished} done={state['done']} outcome={state['outcome']} "
                                 f"seconds={state['seconds']}")
        try:
            game.advance(5)
        except ValueError as error:
            if 'game has ended' not in str(error):
                raise
        else:
            raise AssertionError('The game advanced after the last building was lost')
        final = game.end_game()
    if final['outcome'] != 'lost':
        raise AssertionError(f"The ended game reports {final['outcome']}, not lost")
    (out / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')


def fighter_desk(build, out):
    """The LLM desk, with QuantBot fighting only: the seat drives an MCV to a site it chose and it deploys there;
    every desk tool answers from a real game; a harvester goes to the spice tile it is sent to and home again; a
    standing Windtrap goes out in the window while the yard is idle; a closed turn answers no tool."""
    from agent_seat import Game
    import agent_seat_desk
    import agent_seat_informed as informed
    yard_item, windtrap = 2, 18
    out = out / 'fighter-desk'
    options = dict(house='atreides', partner_difficulty='brutal', enemy_difficulty='hard', observer=True,
                   informed=2, partner_role='fighter', minutes=3, seed=42, timeout=180)
    spec = 'size=64,base={},army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1'
    with Game(build, out / 'deploy', skirmish=spec.format('none'), **options) as game:
        capabilities = game.request('get_capabilities')
        if (capabilities.get('unit_orders') != ['move', 'return', 'deploy_at'] or not capabilities.get('site_search')
                or not capabilities.get('tiles')):
            raise AssertionError(f'The fighter partner seat lacks unit orders, site search or tiles: {capabilities}')
        state = game.state
        for _ in range(6):
            mcv = next((row for row in state.get('mcvs', []) if row['can_deploy']), None)
            if mcv:
                break
            state = game.advance(5)
        else:
            raise AssertionError('The starting MCV never became deployable')
        sites = game.request('get_sites', unit=mcv['id'], limit=24)['sites']
        site = next((row['at'] for row in sites if row['distance'] >= 4), None)
        if site is None:
            raise AssertionError(f'No deploy site 4 or more tiles from the MCV: {sites}')
        receipt = game.send_orders([dict(op='deploy', unit=mcv['id'], at=site)])['results'][0]
        if not receipt['ok'] or receipt.get('status') != 'driving':
            raise AssertionError(f'Deploying at a chosen site was not taken as a drive there: {receipt}')
        deploys = []
        for _ in range(12):
            state = game.advance(5)
            deploys = [row for row in state['management']['events'] if row['event'] == 'mcv_deploy']
            if deploys:
                break
        yards = [row['at'] for row in state['buildings'] if row['item'] == yard_item]
        if [row.get('result') for row in deploys] != ['deployed'] or yards != [site]:
            raise AssertionError(f'The MCV did not deploy at its chosen site {site}: {deploys}, yards at {yards}')
        final = game.end_game()
    (out / 'deploy' / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')
    with Game(build, out / 'economy', skirmish=spec.format('medium'), **options) as game:
        catalog = game.request('get_catalog')
        desk = agent_seat_desk.Desk(game, catalog, informed.Intelligence(catalog, None, 2), game.results)
        state = game.state
        for _ in range(8):
            harvester = next((row for row in state.get('harvesters') or () if not row.get('inside')), None)
            if harvester is not None:
                break
            state = game.advance(5)
        else:
            raise AssertionError('No harvester of the medium base came out of its refinery in 40 s')
        yard = next(row for row in state['buildings'] if row['item'] == yard_item)
        cells = sorted((cell for cell in state.get('spice_cells') or () if informed.distance(cell, harvester['at']) >= 4),
                       key=lambda cell: informed.distance(cell, harvester['at']))
        if not cells:
            raise AssertionError('No known spice 4 or more tiles from the harvester')
        target = cells[0][:2]
        site = game.request('get_sites', builder=yard['id'], item=windtrap, limit=1)['sites'][0]['at']
        tiles = game.request('get_tiles', at=yard['at'], radius=4)
        (x0, y0), rows = tiles['origin'], tiles['rows']
        if len({len(row) for row in rows}) != 1 or rows[yard['at'][1] - y0][yard['at'][0] - x0] != 'B':
            raise AssertionError(f"The tile map does not show the yard at {yard['at']}: {tiles}")
        token = desk.open_turn()

        def call(tool, **arguments):
            reply = desk.handle(dict(token=token, tool=tool, arguments=arguments))
            if reply['error']:
                raise AssertionError(f'The desk tool {tool} failed: {reply}')
            return reply['text']

        desk.prompt(state, None)
        for tool in ('status', 'producers', 'harvesters', 'spice', 'buildings', 'enemy', 'army', 'forecast'):
            call(tool)
        call('sites', item=windtrap)
        call('map', at=yard['at'], radius=4)
        view = game.request('get_tiles', at=target, radius=1)
        explored = view['rows'][target[1] - view['origin'][1]][target[0] - view['origin'][0]] != '?'
        call('order', orders=[dict(op='move', unit=harvester['id'], at=target)])
        moved = desk.ordered[-1][1]
        # The receipt says whether explored ground holds spice; unexplored ground stays hidden.
        if not moved['ok'] or moved.get('spice_at_target') is not (True if explored else None):
            raise AssertionError(f'The harvester was not sent to the spice at {target} (explored: {explored}): {moved}')
        call('standing', plans=[dict(builder=yard['id'], orders=[dict(op='plan', item=windtrap, at=site)])])
        call('end_turn', notes='Scenario turn.')
        desk.close_turn()
        if not desk.handle(dict(token=token, tool='status', arguments={}))['error']:
            raise AssertionError('A closed turn still answered a tool call')
        state, window = desk.window()
        issued = [result for batch in window['issued'] for result in batch['results']]
        if len(issued) != 1 or not issued[0]['ok'] or round(state['seconds'] - window['start']) != desk.turn_seconds:
            raise AssertionError(f"The window did not run {desk.turn_seconds} s with the standing Windtrap: {issued}, "
                                 f"{window['start']} to {state['seconds']} s")
        line = f'standing orders issued: {desk.name(windtrap)} 1'
        if line not in desk.prompt(state, window):
            raise AssertionError(f'The turn report lacks "{line}"')
        # A carryall lift or a long drive can take longer than the window.
        for _ in range(4):
            row = next((row for row in state['harvesters'] if row['id'] == harvester['id']), None)
            if row is not None and row['state'] == 'harvesting' and informed.distance(row['at'], target) <= 3:
                break
            state = game.advance(10)
        else:
            raise AssertionError(f'The harvester is not harvesting at {target}: {row}')
        back = desk.send([dict(op='return', unit=harvester['id'])])[0]
        row = next(row for row in desk.refresh()['harvesters'] if row['id'] == harvester['id'])
        if not back['ok'] or back.get('status') != 'returning' or row['state'] != 'returning':
            raise AssertionError(f'The harvester did not head home: {back}, {row}')
        final = game.end_game()
    (out / 'economy' / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')


def planned_concrete(build, out):
    """Concrete Required, from a bare MCV start: a Windtrap planned on four planned slabs, and one planned
    with the house's Concrete first switch, which plans the slabs itself, are both placed at full health;
    a planned building cancelled by its plan or from the sidebar takes its concrete along."""
    from agent_seat import Game
    from agent_seat_plans import editable_plan_ids, reconcile_yard_edits
    yard_item, slab, windtrap = 2, 14, 18
    spec = 'size=64,base=none,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1'

    def deployed_yard(game):
        state = game.state
        for _ in range(8):
            yard = next((row for row in state['builders'] if row['item'] == yard_item), None)
            if yard:
                return yard
            mcv = next((row for row in state.get('mcvs', []) if row['can_deploy']), None)
            if mcv:
                game.send_orders([dict(op='deploy', unit=mcv['id'])])
            state = game.advance(5)
        raise AssertionError('The starting MCV never deployed a Construction Yard')

    def current(game, yard):
        return next(row for row in game.get_state()['builders'] if row['id'] == yard['id'])

    def first_site(yard):
        return next(option for option in yard['options'] if option['item'] == windtrap)['sites'][0]

    def orders(game, *batch):
        """One turn's orders, each of which must be accepted; a cycle on opens the turn for the next ones."""
        results = game.send_orders(list(batch))['results']
        for order, result in zip(batch, results):
            if not result['ok']:
                raise AssertionError(f'{order} was refused: {result}')
        game.advance_cycles(1)
        return results

    def plan(yard, item, at):
        return dict(op='plan', builder=yard['id'], item=item, at=at)

    def placed_at_full_health(game, at):
        state = game.state
        for _ in range(60):
            row = next((row for row in state['buildings'] if row['item'] == windtrap and row['at'] == at), None)
            if row:
                if row['hp'] != row['max_hp']:
                    raise AssertionError(f"The Windtrap at {at} was placed at {row['hp']}/{row['max_hp']} HP")
                return
            if state['done']:
                break
            state = game.advance(3)
        raise AssertionError(f'The Windtrap planned at {at} was never placed')

    # The informed-v2 seat, as the benchmark plays it: only it is given the catalog with the match rules.
    options = dict(skirmish=spec, house='atreides', partner_difficulty='brutal', enemy_difficulty='hard',
                   observer=True, informed=2, minutes=4, seed=42, timeout=180)
    with Game(build, out / 'planned-slabs', **options) as game:
        rules = game.request('get_catalog')['rules']
        if not rules['concrete_required'] or not rules['plan_building_sites']:
            raise AssertionError(f'The match needs Concrete Required and planned sites: {rules}')
        if game.state['match'].get('concrete_first'):
            raise AssertionError('A seat without the option reports the Concrete first switch on')
        yard = deployed_yard(game)
        x, y = first_site(yard)
        tiles = ([x, y], [x + 1, y], [x, y + 1], [x + 1, y + 1])
        *_, building = orders(game, *(plan(yard, slab, tile) for tile in tiles), plan(yard, windtrap, [x, y]))
        if building.get('concrete_plan_ids'):
            raise AssertionError('A seat with Concrete first off planned concrete itself')
        placed_at_full_health(game, [x, y])
        game.end_game()
    with Game(build, out / 'concrete-first', concrete_first=True, **options) as game:
        if not game.state['match'].get('concrete_first'):
            raise AssertionError(f"The Concrete first seat does not report the switch: {game.state['match']}")
        yard = deployed_yard(game)
        at = first_site(yard)
        building, = orders(game, plan(yard, windtrap, at))
        queue = current(game, yard)['queue']
        planned = [entry['plan_id'] for entry in queue]
        sequence = next(entry['shared_sequence'] for entry in queue if entry['plan_id'] == building['plan_id'])
        slabs = [entry['plan_id'] for entry in queue if entry.get('concrete_for') == sequence]
        if not slabs or slabs != building.get('concrete_plan_ids'):
            raise AssertionError(f'Concrete first did not plan the slabs under a Windtrap on bare rock: '
                                 f'{building} {queue}')
        for key in ('plan_id', 'item'):
            yard = current(game, yard)
            other, = orders(game, plan(yard, windtrap, first_site(yard)))
            value = other['plan_id'] if key == 'plan_id' else windtrap
            batch = [{'op': 'cancel', 'builder': yard['id'], key: value}]
            if key == 'plan_id':
                # A real reply cancelled the building, then tried to cancel each of its slabs.
                state = game.get_state()
                batch.extend(dict(op='cancel', builder=yard['id'], plan_id=i) for i in other['concrete_plan_ids'])
                reconcile_yard_edits(batch, state, state)
            cancelled, = orders(game, *batch)
            left = [entry['plan_id'] for entry in current(game, yard)['queue']]
            if not other.get('concrete_plan_ids') or left != planned:
                raise AssertionError(f'Cancelling a planned Windtrap by {key} left plans {left}, not {planned}: '
                                     f'{other} {cancelled}')
        # A reorder copied from the whole queue must carry its concrete exactly once.
        batch = [dict(op='reorder_plans', builder=yard['id'], plan_ids=planned)]
        reconcile_yard_edits(batch, game.state, game.state)
        reordered, = orders(game, *batch)
        replacement, = reordered['replacement_plans']
        if replacement['plan_id'] != replacement['old_plan_id']:
            raise AssertionError(f'A plan that stays first lost the work on it: {reordered}')
        snapshot = game.get_state()
        if editable_plan_ids(current(game, yard), snapshot) != [replacement['plan_id']]:
            raise AssertionError('The model needs the building ID without its linked slabs')
        placed_at_full_health(game, at)
        # A late cancellation must leave the completed building and unrelated orders alone.
        bad = dict(op='cancel', builder=yard['id'], plan_id=999999)
        current_yard = current(game, yard)
        next_build, = orders(game, plan(current_yard, windtrap, first_site(current_yard)))
        batch = [dict(op='cancel', builder=yard['id'], plan_id=replacement['plan_id']), bad,
                 dict(op='reorder_plans', builder=yard['id'],
                      plan_ids=[replacement['plan_id'], next_build['plan_id']])]
        skipped = reconcile_yard_edits(batch, snapshot, game.get_state())
        if batch != [bad] or len(skipped) != 2 or skipped[0]['reason'] != 'already built':
            raise AssertionError(f'Late yard edit did not match its own snapshot: {batch} {skipped}')
        final = game.end_game()
    # Two yards share one queue, and a plan leans on another one for build range. The yard that finishes it
    # first waits for that one and says so; once that one is cancelled it gives the plan up. It used to call
    # its own building an overlap and, with concrete planned under that building, to wait for ever.
    options['skirmish'] = 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=20000,symmetric=1'
    for concrete_first in (False, True):
        with Game(build, out / f'chained-{concrete_first}', concrete_first=concrete_first, **options) as game:
            yard, near, far = chained_plots(game, two_yards(game, yard_item), windtrap)
            queued = lambda: [row for builder in game.get_state()['builders'] if builder['item'] == yard_item
                              for row in builder['queue']]
            if concrete_first:
                first, _ = orders(game, plan(yard, windtrap, near), plan(yard, windtrap, far))
                orders(game, dict(op='cancel', builder=yard['id'], plan_id=first['plan_id']))
            else:
                tile = [min(max(want, at), at + 1) for want, at in zip(near, far)]
                first, _ = orders(game, plan(yard, windtrap, near), plan(yard, slab, tile))
                for _ in range(40):
                    waiting = [row for row in queued() if row['item'] == slab and (row['blocked'] or 'awaiting_range' in row)]
                    if waiting:
                        break
                    game.advance_cycles(16)
                if not waiting or waiting[0]['blocked'] or waiting[0]['awaiting_range'] != dict(
                        builder=yard['id'], plan_id=first['plan_id']):
                    raise AssertionError(f'The slab at {tile} does not say that it waits for plan {first}: {waiting}')
            for _ in range(40):
                if not queued():
                    break
                game.advance(2)
            else:
                raise AssertionError(f'Plans at {far} that lean on the one at {near} still hold their yards: {queued()}')
            if not concrete_first and not any(row['at'] == near for row in game.state['buildings']):
                raise AssertionError(f'The Windtrap at {near} was never placed')
            game.end_game()
    (out / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')


def two_yards(game, yard_item):
    """The Construction Yards once the seat has built and deployed a second one."""
    mcv = 34
    heavy = next(row['id'] for row in game.state['builders'] if row['name'].startswith('Heavy'))
    game.send_orders([dict(op='upgrade', builder=heavy)])
    for _ in range(60):
        state = game.advance(2)
        yards = [row for row in state['builders'] if row['item'] == yard_item]
        if len(yards) > 1:
            return yards
        factory = next(row for row in state['builders'] if row['id'] == heavy)
        if state.get('mcvs'):
            game.send_orders([dict(op='deploy', unit=row['id']) for row in state['mcvs'] if row['can_deploy']])
        elif not factory['queue'] and any(option['item'] == mcv for option in factory['options']):
            game.send_orders([dict(op='queue', builder=heavy, item=mcv)])
    raise AssertionError('The seat never got its second Construction Yard')


def chained_plots(game, yards, windtrap):
    """A yard, a plot it may plan a Windtrap on and one that only this first Windtrap brings into build range."""
    def accepted(yard, *plots):
        rows = game.send_orders([dict(op='plan', builder=yard['id'], item=windtrap, at=at) for at in plots])['results']
        game.advance_cycles(1)
        for row in rows:
            if row['ok']:
                game.send_orders([dict(op='cancel', builder=yard['id'], plan_id=row['plan_id'])])
                game.advance_cycles(1)
        return all(row['ok'] for row in rows)

    for yard in yards:
        x, y = yard['at']
        for step in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            for aside in range(-3, 4):
                line = [[x + step[0] * i + step[1] * aside, y + step[1] * i + step[0] * aside] for i in range(2, 12)]
                for near, far in zip(line, line[3:]):
                    if min(near + far) >= 0 and accepted(yard, near, far) and not accepted(yard, far):
                        return yard, near, far
    raise AssertionError('No pair of chained plots on this map')


def realtime_seat(build, out):
    """Real time: the game runs on while orders are decided and applies them at the cycle they arrive;
    the receipts' cycles replay in lockstep to the same final game."""
    from agent_seat import Game, trace_rows
    from builder_policy import scripted_orders
    setup = dict(minutes=2, seed=42, level=4, timeout=180)  # 15 wall seconds at 8x.
    lags = []
    with Game(build, out / 'realtime', realtime=8, **setup) as game:
        try:
            game.advance(30)
        except ValueError as error:
            if 'real time' not in str(error):
                raise
        else:
            raise AssertionError('A real-time game advanced on request')
        while True:
            seen = game.get_state()
            if seen['done']:
                break
            time.sleep(0.5)  # The decision takes wall time; the game does not wait for it.
            now = game.peek()
            if now['cycle'] <= seen['cycle'] and not now['done']:
                raise AssertionError(f"The game stood still while orders were decided at cycle {seen['cycle']}")
            try:
                receipt = game.send_orders(scripted_orders(seen), turn_id=seen['turn_id'])
            except ValueError as error:
                if 'game has ended' not in str(error):
                    raise
                break
            if receipt['snapshot_cycle'] != seen['cycle'] or receipt['lag_cycles'] != receipt['applied_cycle'] - seen['cycle']:
                raise AssertionError(f'The receipt misnames its cycles: {receipt}')
            lags.append(receipt['lag_cycles'])
        if not game.announce('Scenario builder: done', item=1)['announced']:
            raise AssertionError('The decision notification was refused')
        final = game.end_game()
    if not lags or min(lags) <= 0:
        raise AssertionError(f'Real-time orders did not land after their snapshot: lags {lags}')
    if final['outcome'] != 'time_limit' or final['activation']['placed_buildings'] <= 0:
        raise AssertionError(f"The real-time builder game ended {final['outcome']} with "
                             f"{final['activation']['placed_buildings']} placed buildings")
    batches, rows = [], list(trace_rows(out / 'realtime'))
    for row, receipt in zip(rows, rows[1:]):
        if row['kind'] == 'orders' and receipt['kind'] == 'results':
            cycle = receipt['data']['applied_cycle']
            if batches and batches[-1][0] == cycle:
                batches[-1][1].extend(row['data']['orders'])
                batches[-1][2].extend(receipt['data']['results'])
            else:
                batches.append((cycle, list(row['data']['orders']), list(receipt['data']['results'])))
    if len(batches) != len(lags):
        raise AssertionError(f'The trace recorded {len(batches)} order cycles for {len(lags)} receipts')
    with Game(build, out / 'replay', **setup) as replay:
        for cycle, orders, results in batches:
            while replay.state['cycle'] < cycle:
                replay.advance_cycles(cycle - replay.state['cycle'])
            if replay.state['cycle'] != cycle or replay.send_orders(orders)['results'] != results:
                raise AssertionError(f'The lockstep replay received the cycle-{cycle} orders differently')
        while not replay.state['done']:
            replay.advance(60)
        again = replay.end_game()
    if (again['cycle'], again['digest']) != (final['cycle'], final['digest']):
        raise AssertionError(f"The lockstep replay ended at cycle {again['cycle']} digest {again['digest']}, "
                             f"not cycle {final['cycle']} digest {final['digest']}")
    (out / 'realtime' / 'summary.json').write_text(json.dumps(dict(final, lag_cycles=lags), indent=2) + '\n')


def hosted_seat(build, out, *, opening=False):
    """The game hosts a configured agent profile: its bridge plays the house's builds while the game runs
    and reports the game when it ends; a game with an agent seat records no replay. The model is a Claude program, or
    a Codex program in the opening, that knows only what its chats have told it."""
    from agent_seat_chat import tidy
    out = out / ('hosted-opening' if opening else 'hosted')
    env = profile_env(out, 'dunecity')
    profile = out / 'profile'
    model = ' '.join(shlex.quote(part) for part in (sys.executable, '-B', str(HERE / 'scripted-agent.py')))
    if opening:
        env['SCENARIO_OPENING'] = '1'
    # The menu can only reach this scenario's Claude CLI, never a player's real login.
    cli = profile / 'claude'
    cli.write_text("""#!/bin/sh
case "$*" in
    "auth status --json")
        if [ -f expired ]; then echo '{"loggedIn":false}'; exit 1; fi
        if [ -f renewed ]; then echo '{"loggedIn":true,"email":"new@example.org"}'
        else echo '{"loggedIn":true,"email":"old@example.org"}'; fi ;;
    "auth login --claudeai") : > renewed ;;
    -p*) /bin/rm -f "$SCENARIO_OUT/expired"; exec MODEL "$@" ;;
    *) exit 2 ;;
esac
""".replace('MODEL', model))
    cli.chmod(0o700)
    codex = profile / 'codex'
    codex.write_text(f'#!/bin/sh\nexec {model} "$@"\n')
    codex.chmod(0o700)
    (profile / 'Dune City Agents.ini').write_text(f'[General]\npython = {sys.executable}\npath = {profile}\n\n[Agent scenario]\n'
                                                  f'label = Scenario Agent\nprovider = {"codex" if opening else "claude"}\n'
                                                  'model = scripted\neffort = low\n')
    env['DUNECITY_AGENT_DIR'] = str(HERE)
    env['CLAUDE_CONFIG_DIR'], env['CODEX_HOME'] = str(profile / 'claude-home'), str(profile / 'codex-home')
    env['SCENARIO_OUT'] = str(out)
    notes, remarks = profile / 'agent-notes' / 'scenario.txt', profile / 'agent-feedback'
    if not opening:
        notes.parent.mkdir()
        notes.write_text('Spice first.\n')
    binary = build_probe(build, 'hosted-agent-probe.inc', 'runHostedAgentProbe')
    with (out / 'run.log').open('w') as log:
        subprocess.run([str(binary), '--window', '--showlog', '--non-interactive'], cwd=out, env=env,
                       stdout=log, stderr=subprocess.STDOUT, check=True, timeout=180)
    if 'SCENARIO_PASS:' not in (out / 'run.log').read_text(errors='replace'):
        raise AssertionError(f'The hosted agent game did not complete its assertions: {out / "run.log"}')
    reports = list((profile / 'agent-games').glob('*/score.json'))
    if len(reports) != 1:
        raise AssertionError(f'The hosted game left {len(reports)} agent reports, not one')
    results = reports[0].parent
    # A game of two minutes or more has one last question for its AI, which outlives the game.
    chats, deadline = profile / 'claude-home' / 'projects', time.monotonic() + 60
    while (list(chats.glob('*')) or not opening and not list(remarks.glob('*.json'))) and time.monotonic() < deadline:
        time.sleep(0.2)
    if 'Traceback' in (results / 'bridge.log').read_text(errors='replace'):
        raise AssertionError(f'The bridge failed: {results / "bridge.log"}')
    score = json.loads(reports[0].read_text())
    if score['run']['effort'] != 'high':
        raise AssertionError('The hosted seat ignored the reasoning level selected in Random Skirmish')
    if score['activation']['placed_buildings'] <= 0:
        raise AssertionError(f"The bridge's report counts {score['activation']['placed_buildings']} placed buildings")
    if list(chats.glob('*')):
        raise AssertionError('The chats of a finished game were not removed')
    # What the model has put together from a complete report and the changes since must be the game.
    trace, believed = ([json.loads(line) for line in path.read_text().splitlines()]
                       for path in (results / 'agent-turns.jsonl', profile / 'claude-home' / 'believed.jsonl'))
    truth = {row['turn_id']: tidy(row['data']) for row in trace if row['kind'] == 'state'}
    for state in believed:
        for name, fields in dict(buildings=('at', 'hp'), builders=('queue', 'upgrade', 'upgrade_cost'),
                                 enemy_buildings=('at', 'hp')).items():
            if name in state:
                rows, known = (sorted([row['id'], *(row[field] for field in fields)] for row in seen[name])
                               for seen in (truth[state['turn_id']], state))
                if rows != known:
                    raise AssertionError(f"The chat's {name} at turn {state['turn_id']} are {known}, in the game {rows}")
    if not any(state['resumed'] for state in believed) or score['scorecard']['chats'] != (1 if opening else 3):
        raise AssertionError(f"{len(believed)} answers in {score['scorecard']['chats']} chats")
    if opening:
        # Codex counts a chat as a whole, and the game must count every reading once: see scripted-agent.py.
        counted, read = score['scorecard']['tokens']['input'], 40_000 * (len(believed) + 2)
        if counted != read:
            raise AssertionError(f'{len(believed)} answers read {read} tokens, and the game counted {counted}')
        first = json.loads((results / 'model-turns.jsonl').read_text().splitlines()[0])
        if first['results'][1].get('status') != 'queued':
            raise AssertionError('Hosted builder did not receive the informed seat attack order')
        return
    said = [json.loads(path.read_text()) for path in remarks.glob('*.json')]
    if (notes.read_text() != 'Spice first.\nThen an army,\nin two lines.\n' or len(said) != 1 or not said[0]['map'] or
            [(row['suggestion'], row['after_game']) for row in said[0]['feedback']] != [('Add one', True)]):
        raise AssertionError(f'After the game the AI noted {notes.read_text()!r} and said {said}')
    if '"reason":"too weak' not in (results / 'model-turns.jsonl').read_text():
        raise AssertionError('No attack was refused as too weak')
    if (profile / 'replay' / 'auto.rpl').exists():
        raise AssertionError('A game with an agent seat recorded a replay')
    # Guard rail for GitHub #168: Windows caps command lines at 32,767 chars (.cmd at 8,191),
    # so long Claude, Codex and Antigravity prompts must move off the command line onto a file + stdin.
    import importlib.util
    import agent_seat_platform
    loop_spec = importlib.util.spec_from_file_location('_scenario_loop', HERE / 'agent-seat-loop.py')
    loop_mod = importlib.util.module_from_spec(loop_spec)
    loop_spec.loader.exec_module(loop_mod)
    big_system = 'S' * 40000
    big_prompt = 'P' * 60000
    for engine in ('claude', 'codex', 'antigravity'):
        call_args = argparse.Namespace(command=None, engine=engine, model='test-model', effort='low')
        cmd, stdin, kind = loop_mod.engine_command(call_args, big_system, big_prompt, out, lambda: '')
        sys_file = out / f'{engine}.system-prompt.txt'
        with agent_seat_platform.long_arguments(kind, cmd, stdin, sys_file, windows=True) as (win_cmd, win_stdin):
            if sum(len(part) + 1 for part in win_cmd) >= 4096:
                raise AssertionError(f'Windows {engine} command line remained too long: {sum(len(p) for p in win_cmd)}')
            if engine == 'claude':
                if '--system-prompt' in win_cmd or '--system-prompt-file' not in win_cmd:
                    raise AssertionError(f'Windows claude command did not switch to --system-prompt-file: {win_cmd}')
                if not sys_file.is_file() or sys_file.read_text(encoding='utf-8') != big_system:
                    raise AssertionError('Windows claude system-prompt file missing or mismatched')
                if win_stdin != big_prompt:
                    raise AssertionError('Windows claude prompt did not move to stdin')
            elif engine == 'antigravity':
                if big_system not in win_stdin or big_prompt not in win_stdin:
                    raise AssertionError('The Antigravity prompt is not on stdin')
            else:
                if win_cmd[-1] != '-' or win_stdin != big_system + big_prompt:
                    raise AssertionError(f'Windows codex prompt did not move to stdin: tail={win_cmd[-1]!r}')
        if sys_file.exists():
            raise AssertionError(f'Temporary system-prompt file was not cleaned up: {sys_file}')
    discard_profile_assets(profile)


def dunecity_sit(build, out):
    from agent_seat import Game

    # Vanilla and DuneCity must keep separate pricing and availability tables.
    catalog_spec = 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1'
    catalog_sides = '0:1:qBotHard,1:2:qBotHard,2:2:qBotHard'
    city_only_ids = (20, 21, 22, 23, 25, 26, 48, 49, 89)

    def load_catalog(mod):
        with Game(build, out / f'catalog-{mod}', mod=mod, skirmish=catalog_spec, scenario_sides=catalog_sides,
                  house='atreides', observer=True, informed=2, minutes=1, seed=42, timeout=120) as game:
            cat = game.request('get_catalog')
            game.end_game()
        return {item['id']: item['houses'] for item in cat['items']}

    vanilla = load_catalog('vanilla')
    dunecity = load_catalog('dunecity')

    # Vanilla retains classic prices, stats, and house/unit availability.
    if (vanilla[8]['Atreides']['price'], vanilla[8]['Atreides']['power']) != (999, 80):
        raise AssertionError(f"Vanilla Palace drifted from 999/80: {vanilla[8]['Atreides']}")
    if (vanilla[13]['Atreides']['price'], vanilla[13]['Atreides']['capacity']) != (150, 1000):
        raise AssertionError(f"Vanilla Spice Silo drifted from 150/1000: {vanilla[13]['Atreides']}")
    if vanilla[2]['Atreides']['capacity'] != 0:
        raise AssertionError(f"Vanilla Construction Yard should have 0 capacity: {vanilla[2]['Atreides']}")
    if (vanilla[32]['Atreides']['price'], vanilla[32]['Atreides']['range']) != (60, 2):
        raise AssertionError(f"Vanilla Soldier drifted from price 60 / range 2: {vanilla[32]['Atreides']}")
    if 46 in vanilla or 47 in vanilla:
        raise AssertionError('Vanilla should not expose DuneCity Infantry/Troopers squads')
    if vanilla[33]['Ordos']['builder'] is not None or vanilla[33]['Atreides']['builder'] is None:
        raise AssertionError(f"Vanilla Launcher availability wrong: {vanilla[33]}")
    leaked_city = [item_id for item_id in city_only_ids if item_id in vanilla]
    if leaked_city:
        raise AssertionError(f'Vanilla exposed DuneCity-only structures: {leaked_city}')

    # DuneCity keeps its own pricing, stats, squads, and city-only structures.
    if (dunecity[8]['Atreides']['price'], dunecity[8]['Atreides']['power']) != (2000, 100):
        raise AssertionError(f"DuneCity Palace drifted from 2000/100: {dunecity[8]['Atreides']}")
    if (dunecity[13]['Atreides']['price'], dunecity[13]['Atreides']['capacity']) != (300, 10000):
        raise AssertionError(f"DuneCity Spice Silo drifted from 300/10000: {dunecity[13]['Atreides']}")
    if dunecity[2]['Atreides']['capacity'] != 1000:
        raise AssertionError(f"DuneCity Construction Yard should have 1000 capacity: {dunecity[2]['Atreides']}")
    if (dunecity[32]['Atreides']['price'], dunecity[32]['Atreides']['range']) != (30, 3):
        raise AssertionError(f"DuneCity Soldier drifted from price 30 / range 3: {dunecity[32]['Atreides']}")
    if (dunecity[46]['Atreides']['price'], dunecity[46]['Atreides']['range']) != (50, 3) or dunecity[47]['Atreides']['price'] != 200:
        raise AssertionError(f"DuneCity squads drifted: {dunecity.get(46)} / {dunecity.get(47)}")
    if dunecity[33]['Ordos']['builder'] is None:
        raise AssertionError(f"DuneCity Ordos should be able to build Launchers: {dunecity[33]}")
    missing_city = [item_id for item_id in city_only_ids if item_id not in dunecity]
    if missing_city:
        raise AssertionError(f'DuneCity missing expected city structures: {missing_city}')

    spec = 'size=64,base=medium,army=0,city=1,seed=7301,tech=9,credits=3000,symmetric=1'
    with Game(build, out, mod='dunecity', skirmish=spec, minutes=2, seed=42, timeout=180) as game:
        city = game.state['economy'].get('city')
        if not city or 'population_rci' not in city or 'environment' not in city:
            raise AssertionError(f'DuneCity city state missing expected probes: {city}')
        receipt = game.send_orders([
            dict(op='city_set_tax_rate', rate=11),
            dict(op='city_set_tax_rate', rate=25),
            dict(op='city_set_budget', police_percent=65),
            dict(op='city_set_budget', police_percent=120),
        ])
        results = receipt['results']
        if not (results[0]['ok'] and not results[1]['ok'] and results[2]['ok'] and not results[3]['ok']):
            raise AssertionError(f'Unexpected city policy receipts: {results}')
        state = game.advance(1)
        if state['economy']['city']['tax'] != 11 or state['economy']['city']['police_percent'] != 65:
            raise AssertionError(f'City policy did not persist in state: {state["economy"]["city"]}')
        roads_before = state['economy']['city']['road_tiles']
        road_sample = state['economy']['city']['road_sample']
        if roads_before <= 0 or not road_sample:
            raise AssertionError(f'Expected starting owned road tiles in city=1 skirmish: {state["economy"]["city"]}')
        b_receipt = game.send_orders([
            dict(op='city_bulldoze', at=road_sample[0]),
            dict(op='city_bulldoze', at=[-1, -1]),
        ])
        b_results = b_receipt['results']
        if not (b_results[0]['ok'] and b_results[0].get('removed') == 'road' and not b_results[1]['ok']):
            raise AssertionError(f'Unexpected city bulldoze receipts: {b_results}')
        after = game.advance(10)
        if after['economy']['city']['road_tiles'] >= roads_before:
            raise AssertionError(f'Road count did not decrease after bulldoze: {roads_before} -> {after["economy"]["city"]["road_tiles"]}')
        final = game.end_game()
    (out / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')


def street_fight_map(build, out):
    """Street Fight 2v2 64x64 DuneCity map: opposite-corner teams, tech 9 with research disabled,
    all units enabled in Starport, 2 spread Nuclear Plants per house (4200 power), central Stadium,
    layered Rocket Turrets, Repair Yard, and no Airports or Palaces."""
    from agent_seat import Game

    map_path = ROOT / 'data/maps/skirmish/City maps/4P - 64x64 - 2v2 - Street Fight.ini'
    sides = '0:1:qBotHard,1:2:qBotHard,2:2:qBotHard,3:1:qBotHard'
    expected_starport = {27, 28, 29, 31, 32, 33, 34, 35, 36, 39, 40, 41, 42, 43, 44, 46, 47}
    opts = out / 'options.ini'
    opts.write_text('[Game Options]\nResearch Lab = true\nAll Units for All Houses = true\n')

    for seed in (42, 101, 7301):
        run_out = out / f'seed-{seed}'
        with Game(build, run_out, mod='dunecity', custom_map=map_path, scenario_sides=sides,
                  house='harkonnen', minutes=2, seed=seed, game_options=opts,
                  observer=True, informed=2, timeout=180) as game:
            state = game.advance(1)
            catalog = game.request('get_catalog')
            seat_house = next(h for h in catalog['houses'] if h['seat'])
            if seat_house['tech_level'] != 9:
                raise AssertionError(f'Expected tech level 9, got {seat_house["tech_level"]}')
            if catalog['rules'].get('research_lab'):
                raise AssertionError('Map Research=false did not disable Research Lab')

            buildings = state.get('buildings') or []
            repair_yards = [b for b in buildings if b['item'] == 11]
            if len(repair_yards) != 1:
                raise AssertionError(f'Expected 1 Repair Yard per house, got {len(repair_yards)}')
            builders = state.get('builders') or []
            yards = [b for b in builders if b['item'] == 2]
            starports = [b for b in builders if b['item'] == 16]
            if len(yards) != 1 or len(starports) != 1:
                raise AssertionError(f'Expected 1 yard and 1 starport, got {len(yards)} and {len(starports)}')
            yard_opts = {o['item'] for o in yards[0].get('options') or ()}
            if 88 in yard_opts:
                raise AssertionError(f'Construction Yard exposed forbidden Research Lab: {sorted(yard_opts)}')
            sp_opts = {o['item'] for o in starports[0].get('options') or ()}
            if sp_opts != expected_starport:
                raise AssertionError(f'Starport catalogue mismatch: got {sorted(sp_opts)}, expected {sorted(expected_starport)}')

            made, needed = state['economy']['power']
            if made != 4200 or needed > made:
                raise AssertionError(f'Unexpected power balance (expected 4200 from 2 Nuclear + 2 Windtraps): made={made}, needed={needed}')

            if seed == 42:
                sp_id = starports[0]['id']
                receipt = game.send_orders([
                    dict(op='queue', builder=sp_id, item=28),
                    dict(op='queue', builder=sp_id, item=27),
                    dict(op='queue', builder=sp_id, item=47),
                    dict(op='dispatch', builder=sp_id),
                ])
                if not all(r['ok'] for r in receipt['results']):
                    raise AssertionError(f'Starport order/dispatch failed: {receipt}')
                after = game.advance(60)
                if after['economy']['power'][0] < after['economy']['power'][1]:
                    raise AssertionError(f'Power fell into deficit during play: {after["economy"]["power"]}')
                city = after['economy'].get('city') or {}
                if city.get('population', 0) <= 0:
                    raise AssertionError(f'Expected city population > 0 after scan: {city}')
                civic = city.get('civic') or {}
                if civic.get('airport') or civic.get('palace') or not (civic.get('stadium') and civic.get('starport')):
                    raise AssertionError(f'Expected stadium and starport without airport or palace: {civic}')
                if city.get('civic_demand_blocked_mask', 0) != 0:
                    raise AssertionError(f'Civic demand cap tripped on Street Fight: {city}')
                demand = city.get('demand') or {}
                if not (demand.get('residential', 0) > 0 and demand.get('commercial', 0) > 0
                        and demand.get('industrial', 0) > 0):
                    raise AssertionError(f'Expected positive live R/C/I demand valves: {demand}')
                env = city.get('environment') or {}
                if env.get('crime', 999) >= 40:
                    raise AssertionError(f'Expected strong police coverage (low crime), got {env}')
                # Starport-supplied units (Launchers, Devastators, Tanks, Quads, etc.) must
                # participate in QuantBot's unit performance ratio and Goal % allocation even
                # when the house has no Heavy Factory.
                unit_mix = (after.get('partner') or {}).get('unit_mix') or {}
                if not unit_mix.get('ready'):
                    raise AssertionError(f'Expected partner unit_mix snapshot to be ready: {unit_mix}')
                slots_by_item = {slot['item']: slot for slot in unit_mix.get('slots') or ()}
                for item_id in (28, 29, 33, 35, 36, 39, 40, 41):
                    slot = slots_by_item.get(item_id)
                    if not slot or not slot.get('available') or slot.get('target_bps', 0) <= 0:
                        raise AssertionError(
                            f'Starport unit {item_id} missing from unit_mix allocation without Heavy Factory: {slot}'
                        )
                total_bps = sum(slot.get('target_bps', 0) for slot in unit_mix.get('slots') or ())
                if total_bps != 10000:
                    raise AssertionError(f'Expected unit_mix slots to sum to 10000 bps, got {total_bps}')
            final = game.end_game()

        log_text = (run_out / 'game' / 'run.log').read_text(errors='replace')
        for line in log_text.splitlines():
            if 'INIMapLoader' in line and ('Warning' in line or 'Invalid' in line):
                raise AssertionError(f'Map loader warning on Street Fight: {line}')
        airports = rows(log_text, 'AIRPORT_FOOTPRINT')
        if airports:
            raise AssertionError(f'Expected no Airports on Street Fight: {airports}')
        if seed == 42:
            sp_buys = rows(log_text, 'STARPORT_RATIO_BUY')
            if not sp_buys:
                raise AssertionError('Expected AI Starport combat purchases on Street Fight')
            for buy in sp_buys:
                price, fair = int(buy['price']), int(buy['fair'])
                base_bps, eff_bps = int(buy['base_bps']), int(buy['effective_bps'])
                if price > fair or base_bps <= 0:
                    raise AssertionError(f'Invalid Starport ratio buy: {buy}')
                if price == fair and eff_bps != base_bps:
                    raise AssertionError(f'Fair-price Starport buy did not match base ratio: {buy}')
                if price < fair and base_bps < 10000 and eff_bps <= base_bps:
                    raise AssertionError(f'Discounted Starport buy did not scale above base ratio: {buy}')
        setup = {}
        for line in log_text.splitlines():
            m = re.search(r'INIMapLoader: player setup .*resolvedHouse=(\d+).*section=(player\d+)', line)
            if m:
                setup[int(m.group(1))] = m.group(2)
        team1_slots = {setup.get(0), setup.get(3)}
        team2_slots = {setup.get(1), setup.get(2)}
        opposite_pairs = ({'player1', 'player4'}, {'player2', 'player3'})
        if team1_slots not in opposite_pairs or team2_slots not in opposite_pairs or team1_slots == team2_slots:
            raise AssertionError(f'Seed {seed}: 2v2 allies not in opposite corners: {setup}')
        if seed == 42:
            (out / 'summary.json').write_text(json.dumps(final, indent=2) + '\n')


def bench_log_budget(build, out):
    """Dune Bench disk-size guard rail: compact turns.jsonl.gz (delta management.events, no observed
    duplicates, no repeated builder options/sites or enemy_units/spice_cells), no raw events.jsonl
    written by default, while keeping economy ledger, watch timeline, benchmark series and QuantBot
    reflection summary intact."""
    from agent_seat import Game, trace_rows
    import agent_seat_informed as informed
    from agent_seat_watch import watch_data
    from builder_policy import scripted_orders

    spec = 'size=64,base=medium,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1'
    order_turns = set()
    with Game(build, out, skirmish=spec, house='atreides', partner_difficulty='brutal', enemy_difficulty='hard',
              observer=True, informed=2, compact_log=True, minutes=4, seed=42, timeout=180) as game:
        orders = scripted_orders(game.state) + [dict(op='army', command='attack')]
        order_turns.add(game.turn_id)
        game.send_orders(orders)
        while not game.state['done']:
            state = game.advance(30)
            if state['done']:
                break
            batch = scripted_orders(state)
            if batch:
                order_turns.add(game.turn_id)
                game.send_orders(batch)
        final = game.end_game()
    (out / 'score.json').write_text(json.dumps(final, indent=2) + '\n')

    # 1. No raw events.jsonl telemetry written by default, yet economy ledger still works.
    raw_telemetry = list((out / 'game' / 'profile').rglob('events.jsonl'))
    if raw_telemetry:
        raise AssertionError(f'Agent seat wrote raw events.jsonl by default: {raw_telemetry}')
    if final['economy'].get('spent_total', 0) <= 0:
        raise AssertionError(f"Economy ledger spent_total missing without events.jsonl: {final['economy']}")
    transport = final['fleet']['transport']
    harvesters = final['economy']['harvesters']
    yards = sum(b['item'] == informed.REPAIR_YARD for b in final['buildings'])
    lifts = (harvesters + 4) // 5
    repairs = min(2 * yards, (transport['combat_vehicles'] + 19) // 20)
    if (not harvesters or transport['harvest_baseline'] != lifts or transport['baseline'] != lifts + repairs
            or not 0 <= transport['busy'] <= transport['owned']):
        raise AssertionError(f'Invalid Carryall capacity for {harvesters} harvesters and {yards} yards: {transport}')

    # 2. Compact turns.jsonl.gz invariants and size budget.
    trace = out / 'turns.jsonl.gz'
    if not trace.is_file():
        raise AssertionError('Expected compressed turns.jsonl.gz')
    trace_bytes = trace.stat().st_size
    if trace_bytes > 256 * 1024:
        raise AssertionError(f'turns.jsonl.gz exceeded 256 KiB budget for 4-min combat game: {trace_bytes} bytes')
    trace_event_count = 0
    seen_option_items = set()
    state_turns = set()
    for row in trace_rows(out):
        kind, data = row['kind'], row['data']
        if kind == 'observed':
            raise AssertionError('Trace still records redundant observed snapshots')
        if kind in ('state', 'end', 'disconnect'):
            if kind == 'state':
                state_turns.add(row['turn_id'])
            if 'enemy_units' in data or 'spice_cells' in data:
                raise AssertionError('Trace still dumps enemy_units or spice_cells on disk')
            trace_event_count += len((data.get('management') or {}).get('events') or ())
            for b in data.get('builders') or ():
                for opt in b.get('options') or ():
                    if 'sites' in opt or 'cost' in opt:
                        raise AssertionError(f'Trace builder option still carries full payload: {opt}')
                    if opt['item'] in seen_option_items:
                        raise AssertionError(f"Trace repeated already-logged option item {opt['item']}")
                    seen_option_items.add(opt['item'])
    missing_order_states = order_turns - state_turns
    if missing_order_states:
        raise AssertionError(f'Order turns missing pre-decision state rows: {sorted(missing_order_states)}')
    expected_events = len((final.get('management') or {}).get('events') or ())
    if expected_events <= 0 or trace_event_count != expected_events:
        raise AssertionError(f'Trace delta event count {trace_event_count} != final event count {expected_events}')

    # 3. What reads these files (watch_data, benchmark_series) works without events.jsonl.
    watch = watch_data(out)
    if watch['cycle'] != final['cycle'] or watch['digest'] != final['digest'] or not watch['events']:
        raise AssertionError(f"watch_data mismatch: cycle={watch['cycle']} events={len(watch['events'])}")
    series = informed.benchmark_series(out)
    if not series.get('launches'):
        raise AssertionError(f'benchmark_series missed wave launches without events.jsonl: {series}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('scenario', choices=CASES)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    build = args.build_dir.resolve()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix='run-', dir=args.output_dir.resolve()))
    start = time.monotonic()
    if args.scenario == 'classic_4ai_skirmish':
        four_ai(build, out / 'skirmish', 'vanilla')
        inland_refinery(build, out / 'inland')
        losing_houses_rebuild(build, out / 'rebuild')
        idle_money_builds_factories(build, out / 'factories')
        harvester_override(build, out / 'harvester_override')
    elif args.scenario == 'dunecity_4ai_skirmish':
        four_ai(build, out, 'dunecity')
    elif args.scenario == 'determinism_same_seed':
        deterministic(build, out)
    elif args.scenario == 'save_roundtrip':
        saves(build, out)
        portable_mode(build, out)
    elif args.scenario == 'multiplayer_two_player':
        import multiplayer
        multiplayer.run(build, out)
    elif args.scenario == 'campaign_start':
        text, _ = campaign(build, out, '--scenario', '--enemy-ai', 'campaign', '--level', '9', '--minutes', '1')
        if not rows(text, 'ORIGINAL_CAMPAIGN_ROSTER') or not any(int(row['cycle']) > 0 for row in rows(text, 'SCENARIO_RESULT')):
            raise AssertionError('Original campaign did not start its native AI and advance the authored mission')
    elif args.scenario == 'agent_seat':
        builder(build, out)
        informed_seat(build, out)
        last_building_loss(build, out)
        fighter_desk(build, out)
        realtime_seat(build, out)
        hosted_seat(build, out, opening=True)
        hosted_seat(build, out)
        import bench_check
        (out / 'bench').mkdir()
        bench_check.check(build / ('bin/dunecity.app/Contents/Resources/agent' if sys.platform == 'darwin' else 'bin/agent'),
                          out / 'bench')
    elif args.scenario == 'garrisons':
        for name, entry in (('release', 'runGarrisonHoldProbe'), ('capture_win', 'runGarrisonCaptureWinProbe')):
            (out / name).mkdir()
            feature(build, out / name, 'garrison-hold-probe.inc', entry)
    elif args.scenario == 'dunecity_sit':
        dunecity_sit(build, out)
    elif args.scenario == 'planned_concrete':
        planned_concrete(build, out)
    elif args.scenario == 'ai_turret_upkeep':
        turret_upkeep(build, out)
    elif args.scenario == 'street_fight_map':
        street_fight_map(build, out)
    elif args.scenario == 'bench_log_budget':
        bench_log_budget(build, out)
    else:
        include, entry = {
            'hospital_heals': ('hospital-care-probe.inc', 'runHospitalCareProbe'),
            'ai_planes': ('plane-spam-probe.inc', 'runPlaneSpamProbe'),
            'ai_turrets': ('turret-front-probe.inc', 'runTurretFrontProbe'),
            'dune2r_local_art': ('dune2r-local-art.inc', 'runDune2RLocalArtProbe'),
            'spice_income': ('spice-income-probe.inc', 'runSpiceIncomeProbe'),
            'dunecity_campaign': ('dunecity-campaign-probe.inc', 'runDuneCityCampaignProbe'),
            'menu_skin_modern': ('menu-skin-probe.inc', 'runMenuSkinProbe'),
        }[args.scenario]
        feature(build, out, include, entry, skin=None if args.scenario == 'menu_skin_modern' else 3)
    elapsed = time.monotonic() - start
    result = dict(scenario=args.scenario, passed=True, seconds=round(elapsed, 3), output=str(out))
    (out / 'scenario-result.json').write_text(json.dumps(result) + '\n')
    print(json.dumps(result), flush=True)


if __name__ == '__main__':
    main()
