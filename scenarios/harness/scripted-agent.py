#!/usr/bin/env python3
"""The hosted scenario's decision command: a single deployment plan, or an attack
on the first enemy building as Fighter, plus a few broken orders the seat has to survive."""
import json
import sys

from builder_policy import scripted_orders

state = json.load(sys.stdin)
orders, plans = [], []
if 'free_army' in state:
    orders = [dict(op='attack_move', at=row['at']) for row in state['enemy_buildings'][:1]]
elif '--opening' not in sys.argv:
    orders = scripted_orders(state)
elif state.get('mcvs'):
    assert 'INTELLIGENCE' in state['intelligence'] and 'FULL MAP' in state['intelligence']
    assert 'army_directive' in state['partner'] and 'unit_results' in state
    assert state['attack_status']['repair_yard']['owned'] == 0
    mcv = state['mcvs'][0]
    sites = {row['item']: row['sites'] for row in mcv['future_sites']}
    refinery = sites[10][0]
    winds = [w for w in sites[18] if w[0] + 2 <= refinery[0] or refinery[0] + 3 <= w[0]
             or abs(w[1] - refinery[1]) >= 2]
    orders = [dict(op='deploy', unit=mcv['id']), dict(op='army', command='attack')]
    plans = [dict(mcv=mcv['id'], orders=[dict(op='upgrade', to=1), dict(op='plan', item=18, at=winds[0]),
                                         dict(op='plan', item=18, at=winds[1]),
                                         dict(op='plan', item=10, at=refinery)])]
if sys.argv[-1:] != ['high']:
    raise SystemExit('The menu-selected reasoning level never reached the decision command')
malformed = [dict(builder=1), dict(op='repair', builder=[1, 2]), dict(op='deploy', unit=[3])]
print(json.dumps(dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=orders + malformed, standing_plan=plans)))
