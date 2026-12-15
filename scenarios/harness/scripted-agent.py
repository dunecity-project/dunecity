#!/usr/bin/env python3
"""The hosted scenario's decision command: the builder scenario's fixed choices for the state on stdin."""
import json
import sys

from builder_policy import scripted_orders

state = json.load(sys.stdin)
print(json.dumps(dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=scripted_orders(state))))
