#!/usr/bin/env python3
"""Native mobile-constructor authority and unchanged-control acceptance."""
import argparse
import json
from pathlib import Path
from agent_seat import Game


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--probe', type=Path, required=True)
    parser.add_argument('--old-probe', type=Path, required=True)
    parser.add_argument('--map', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    proofs = []
    for house in ('harkonnen', 'atreides'):
        with Game(args.build_dir, args.results / house, preset='builder', house=house, seed=42,
                  minutes=2, custom_map=args.map, partner_difficulty='hard', enemy_difficulty='hard',
                  extra_args=['--prebuilt-probe', str(args.probe)]) as game:
            initial = game.state
            foreign = next(m for m in initial['enemy_mcvs'] if m['can_deploy'])
            rejected = game.send_orders([dict(op='deploy', unit=foreign['id'])])['results'][0]
            assert not rejected['ok'] and 'owned MCV' in rejected['reason'], rejected
            state = game.advance(1)
            while not any(m['can_deploy'] for m in state.get('mcvs', [])) and state['seconds'] < 90:
                state = game.advance(1)
            mobile = next(m for m in state['mcvs'] if m['can_deploy'])
            before = sum(b['name'] == 'Const Yard' for b in state['buildings'])
            receipt = game.send_orders([dict(op='deploy', unit=mobile['id'])])['results'][0]
            assert receipt['ok'], receipt
            after = game.get_state()
            assert sum(b['name'] == 'Const Yard' for b in after['buildings']) == before + 1
            assert all(m['id'] != mobile['id'] for m in after.get('mcvs', []))
            assert after['activation']['placed_buildings'] == 1
            assert after['partner']['build_orders'] == 0
            state = game.advance(1)
            duplicate = game.send_orders([dict(op='deploy', unit=mobile['id'])])['results'][0]
            assert not duplicate['ok'], duplicate
            proofs.append(dict(house=house,foreign_rejected=rejected,owned_deployed=receipt,
                               yards_before=before,yards_after=before+1,stale_rejected=duplicate))
            game.end_game()
    digests = []
    for label, probe in (('new', args.probe), ('old', args.old_probe)):
        with Game(args.build_dir, args.results / ('none-' + label), preset='none', seed=42, minutes=1,
                  custom_map=args.map, partner_difficulty='hard', enemy_difficulty='hard',
                  extra_args=['--prebuilt-probe', str(probe)]) as game:
            state = game.advance(60)
            while not state['done']:
                state = game.advance(60)
            digests.append(game.end_game()['digest'])
    assert digests[0] == digests[1], digests
    (args.results / 'proof.json').write_text(json.dumps(dict(deployment=proofs,none_digests=digests),indent=2)+'\n')
    print('AGENT_SEAT_MCV_PASS ' + json.dumps(dict(deployment=proofs,none_digests=digests)))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
