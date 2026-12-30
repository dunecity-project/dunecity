"""Fixed legal build choices for the real-game builder scenario."""
def scripted_orders(state):
    """Item-level decisions for every idle producer, never a hidden game-side build policy."""
    orders = []
    credits = state['economy'].get('credits', 0)  # The informed seat names its economy differently.
    counts = {}
    for building in state['buildings']:
        counts[building['item']] = counts.get(building['item'], 0) + 1
    for builder in state['builders']:
        if not builder.get('idle'):
            continue
        options = [o for o in builder['options'] if not o.get('at_unit_cap') and o['cost'] <= credits]
        if not options:
            continue
        yard = any('sites' in o for o in options)
        if yard:
            # Windtrap, refinery, light factory, barracks, then additional power. Refineries
            # only use the native valid-site suggestions, including real sand frontage.
            priorities = [18, 10, 7, 0, 18]
            desired = next((item for item in priorities if counts.get(item, 0) == 0), 18)
            options.sort(key=lambda o: (o['item'] != desired, o['cost']))
            choice = next((o for o in options if o.get('sites')), None)
            if choice:
                orders.append(dict(op='plan', builder=builder['id'], item=choice['item'], at=choice['sites'][0]))
                credits -= choice['cost']
                counts[choice['item']] = counts.get(choice['item'], 0) + 1
        else:
            options.sort(key=lambda o: (o['cost'], o['item']))
            choice = options[0]
            orders.append(dict(op='queue', builder=builder['id'], item=choice['item']))
            if 'Star' in builder['name']:
                orders.append(dict(op='dispatch', builder=builder['id']))
            credits -= choice['cost']
    for building in state['buildings']:
        if 'Research' in building['name'] and not state['research']['target'] and credits >= state['research']['next_cost']:
            orders.append(dict(op='research', builder=building['id']))
            break
    return orders
