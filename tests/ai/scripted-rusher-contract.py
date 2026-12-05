#!/usr/bin/env python3
"""Native test-script authority boundaries; deliberately NOT scored rush evidence."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sys


def save(path, value):
    Path(path).write_text(json.dumps(value, indent=2)+'\n')


def fixture(path):
    width = 32
    lines = ['[BASIC]', 'Version=2', 'Name=Script authority boundary', 'Author=Native test',
             'Players=2', 'TechLevel=8', 'Mod=DuneCity', '', '[MAP]', 'SizeX=32', 'SizeY=32']
    lines += [f'{y:03d}='+('%'*width) for y in range(width)]
    lines += ['', '[Harkonnen]', 'Credits=0', '', '[Atreides]', 'Credits=0', '', '[STRUCTURES]']
    for y in (24,25):
        for x in (24,25):
            lines.append(f'GEN{y*width+x}=Atreides,Concrete')
    lines += [f'ID0001=Atreides,Const Yard,256,{24*width+24}', '', '[UNITS]',
              f'ID0001=Harkonnen,MCV,256,{3*width+3},64,Guard',
              f'ID0002=Harkonnen,Raider Trike,256,{5*width+5},64,Guard',
              f'ID0003=Atreides,Harvester,256,{24*width+27},64,Guard']
    path.write_text('\n'.join(lines)+'\n')


def rejected_without_world_change(game, order):
    before = game.get_state()
    reply = game.send_orders([order])
    after = game.get_state()
    if reply['results'][0]['ok'] is not False:
        raise AssertionError('An unauthorized native order was accepted: '+repr(order))
    if (after['cycle'], after['digest']) != (before['cycle'], before['digest']):
        raise AssertionError('A rejected order changed the actual native world')


def finish(game, directory):
    state = game.request('end_game')
    save(directory/'final-state.json', state)
    game.process.wait(timeout=180)
    if game.process.returncode:
        raise RuntimeError('Native contract fixture did not terminate cleanly')


def frontier_towards(state, goal):
    sites = state['scripted_rusher']['visible_frontier']
    if not sites:
        raise AssertionError('The native fixture has no legitimately visible scout frontier')
    return min(sites, key=lambda s:(abs(s['at'][0]-goal[0])+abs(s['at'][1]-goal[1]),
                                   s['at'][1],s['at'][0]))['at']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime', required=True, type=Path)
    parser.add_argument('--results', required=True, type=Path)
    args = parser.parse_args()
    runtime = json.loads(args.runtime.read_text())
    if hashlib.sha256(Path(runtime['probe']).read_bytes()).hexdigest() != runtime['probe_sha256']:
        raise RuntimeError('Pinned native contract runtime changed')
    if args.results.exists():
        raise FileExistsError('No implicit replay: '+str(args.results))
    args.results.mkdir(parents=True)
    map_path = args.results/'authority.ini'
    fixture(map_path)
    # This negative fixture previously inherited the probe's explored-map
    # default: the supposed hidden destination was actually visible at cycle0.
    # Explicit unexplored fog fixes the fixture, not the authority assertions.
    options = args.results/'game-options.ini'
    options.write_text('[Game Options]\nFog of War = true\nStart with Explored Map = false\n'
                       'Concrete Required = true\nPlan Building Sites = true\nImmortal Human Player = false\n')
    os.environ['BALANCE_GAME_OPTIONS'] = str(options)
    for name in ('BALANCE_HOUSE_STYLES','BALANCE_PLAY_STYLE','BALANCE_SCENARIO_STYLE',
                 'MINIMAX_API_KEY','DUNECITY_HEADLESS_MOD_CACHE'):
        os.environ.pop(name, None)
    source = Path(runtime['frozen_source'])
    sys.path.insert(0, str(source/'tests/ai'))
    from agent_seat import Game
    base = dict(build_dir=Path(runtime['build_dir']), mod='dunecity', fog=True, credit_floor=0,
                seed=42, minutes=5, house='harkonnen', partner_difficulty='hard',
                enemy_difficulty='hard', custom_map=map_path,
                scenario_sides='harkonnen:1:qBotHard,atreides:2:qBotHard', timeout=180,
                extra_args=['--prebuilt-probe',runtime['probe']], compact_log=True)
    evidence = []
    for preset in ('none','builder'):
        directory = args.results/preset
        with Game(results=directory, preset=preset, observer=preset=='none', **base) as game:
            initial = game.state
            save(directory/'initial-state.json', initial)
            if 'scripted_rusher' in initial or initial['partner']['ownership']['army.control'] != 'quantbot':
                raise AssertionError('Canonical builder/none acquired test-script authority')
            mcv = initial['mcvs'][0]
            rejected_without_world_change(game, dict(op='move',unit=mcv['id'],at=mcv['at']))
            game.advance_cycles(125)
            rejected_without_world_change(game, dict(op='test_cohort', wave=0))
            finish(game,directory)
        evidence.append(dict(preset=preset, forbidden_move_rejected=True, forbidden_cohort_rejected=True,
                             native_digest_unchanged=True))
    directory = args.results/'scripted-rusher'
    with Game(results=directory, preset='scripted-rusher', **base) as game:
        state = game.state
        save(directory/'initial-state.json', state)
        if state['enemy_buildings'] or state['scripted_rusher']['enemy_units']:
            raise AssertionError('The hidden-target negative fixture starts with visible enemies')
        if state['house'] != 0 or state['partner']['ownership']['army.control'] != 'test-script':
            raise AssertionError('Wrong actual native script side/authority')
        rejected_without_world_change(game, dict(op='test_cohort', wave=0))
        state = game.advance_cycles(125)
        scout = next(u for u in state['scripted_rusher']['units'] if u['military'])
        original = list(scout['at'])
        hidden = [state['map'][0]-1-original[0],state['map'][1]-1-original[1]]
        rejected_without_world_change(game,dict(op='move',unit=scout['id'],at=hidden))
        # A rejected batch still consumes this native turn's order slot.
        # Digest equality above is checked before this explicit time advance.
        game.advance_cycles(125)
        seen_target = foreign_unit = None
        for _ in range(90):
            state = game.get_state()
            if state['enemy_buildings'] and state['scripted_rusher']['enemy_units']:
                seen_target = state['enemy_buildings'][0]
                foreign_unit = state['scripted_rusher']['enemy_units'][0]
                break
            destination = frontier_towards(state,hidden)
            reply = game.send_orders([dict(op='move',unit=scout['id'],at=destination)])
            if not reply['results'][0]['ok']:
                raise AssertionError('Legitimate visible-frontier movement was refused')
            game.advance_cycles(125)
        if seen_target is None or foreign_unit is None:
            raise AssertionError('The real owned scout did not reveal the native fixture enemy')
        current = next(u for u in state['scripted_rusher']['units'] if u['id']==scout['id'])
        if current['at'] == original:
            raise AssertionError('Accepted movement did not actually move the native scout')
        rejected_without_world_change(game,dict(op='move',unit=foreign_unit['id'],at=foreign_unit['at']))
        state = game.advance_cycles(125)
        seen_target = next((b for b in state['enemy_buildings'] if b['id'] == seen_target['id']), None)
        if seen_target is None:
            raise AssertionError('The accepted-attack fixture lost its currently visible target')
        before_hp = seen_target['hp']
        reply = game.send_orders([dict(op='attack',unit=scout['id'],target=seen_target['id'])])
        if not reply['results'][0]['ok']:
            raise AssertionError('Legitimate currently visible attack was refused')
        damaged = False
        for _ in range(10):
            state = game.advance_cycles(125)
            target = next((b for b in state['enemy_buildings'] if b['id']==seen_target['id']), None)
            if target is not None and target['hp'] < before_hp:
                damaged = True
                break
        if not damaged:
            raise AssertionError('Accepted native attack caused no actual target damage')
        hidden_again = False
        for _ in range(90):
            state = game.get_state()
            if not any(b['id']==seen_target['id'] for b in state['enemy_buildings']):
                hidden_again = True
                break
            destination = frontier_towards(state,original)
            reply = game.send_orders([dict(op='move',unit=scout['id'],at=destination)])
            if not reply['results'][0]['ok']:
                raise AssertionError('Legitimate visible retreat was refused')
            game.advance_cycles(125)
        if not hidden_again:
            raise AssertionError('The previously seen enemy did not leave legitimate vision')
        rejected_without_world_change(game,dict(op='attack',unit=scout['id'],target=seen_target['id']))
        finish(game,directory)
    evidence.append(dict(preset='scripted-rusher', unexplored_move_rejected=True,
                         foreign_unit_rejected=True, real_owned_movement=True,
                         real_visible_target_damage=True, remembered_fogged_target_rejected=True,
                         rejected_orders_leave_native_digest_unchanged=True))
    save(args.results/'contract.json',dict(native_source=runtime['source'],
                                          probe_sha256=runtime['probe_sha256'],evidence=evidence,
                                          canonical_benchmark=False, model_calls=0,cost_usd=0))
    print('SCRIPTED_RUSHER_NATIVE_CONTRACT_PASS canonical-none/builder unchanged; owned movement/damage real; foreign/hidden orders rejected',flush=True)
    return 0


if __name__=='__main__':
    raise SystemExit(main())
