#!/usr/bin/env python3
"""The hosted scenario's decision command: a single deployment plan, or an attack
on the first enemy building as Fighter, plus a few broken orders the seat has to survive."""
import json
import sys

state = json.load(sys.stdin)
orders, plans = [], []
if 'free_army' in state:
    orders = [dict(op='attack_move', at=row['at']) for row in state['enemy_buildings'][:1]]
elif state.get('mcvs'):
    mcv = state['mcvs'][0]
    sites = {row['item']: row['sites'] for row in mcv['future_sites']}
    wind, refinery = next((w, r) for w in sites[18] for r in sites[10]
                          if w[0] + 2 <= r[0] or r[0] + 3 <= w[0] or abs(w[1] - r[1]) >= 2)
    orders = [dict(op='deploy', unit=mcv['id'])]
    plans = [dict(mcv=mcv['id'], orders=[dict(op='upgrade', to=1), dict(op='plan', item=18, at=wind),
                                         dict(op='plan', item=10, at=refinery)])]
if sys.argv[-1:] != ['high']:
    raise SystemExit('The menu-selected reasoning level never reached the decision command')
malformed = [dict(builder=1), dict(op='repair', builder=[1, 2]), dict(op='deploy', unit=[3])]
print(json.dumps(dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=orders + malformed, standing_plan=plans)))
