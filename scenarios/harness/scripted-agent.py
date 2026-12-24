#!/usr/bin/env python3
"""The hosted scenario's decision command: the builder scenario's fixed choices for the state on stdin, plus a
few broken orders the seat has to survive."""
import json
import sys

from builder_policy import scripted_orders

state = json.load(sys.stdin)
malformed = [dict(builder=1), dict(op='repair', builder=[1, 2]), dict(op='deploy', unit=[3])]
print(json.dumps(dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=scripted_orders(state) + malformed)))
