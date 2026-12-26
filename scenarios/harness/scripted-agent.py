#!/usr/bin/env python3
"""The hosted scenario's decision command: the builder scenario's fixed choices for the state on stdin, or an attack
on the first enemy building as Fighter, plus a few broken orders the seat has to survive."""
import json
import sys

from builder_policy import scripted_orders

state = json.load(sys.stdin)
orders = ([dict(op='attack_move', at=row['at']) for row in state['enemy_buildings'][:1]] if 'free_army' in state
          else scripted_orders(state))
malformed = [dict(builder=1), dict(op='repair', builder=[1, 2]), dict(op='deploy', unit=[3])]
print(json.dumps(dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=orders + malformed)))
