"""Finite authored-campaign and registered scenario opening inventory; no games or CLI imports.

The caller owns seed 42, four-minute OFF/ON runs and longer activation replays.
Only QuantBot tiers change; native AI Player/Campaign AI controllers, teams and
fixture options survive. Campaigns use the supported sole-AI objective house.
Packaged chooser maps are inventoried separately by first-opening-expanded.py.

Each registered default match has one native house/start assignment, not its
ladder, seed, rotation or research expansion. Equivalent normalized setups are
reported in exclusions with the case/template that covers them. Both campaign
menu modes are supported by campaign-balance-probe.inc, including DCITY mission 10.
"""
import ast
from functools import lru_cache
from pathlib import Path
from types import SimpleNamespace


ROOT = Path(__file__).resolve().parents[2]
DIFFICULTIES = ('hard', 'brutal')
CAMPAIGN_HOUSES = ('atreides', 'harkonnen', 'ordos')
CITY_LOBBY = '4p-ffa-fortress-nospice-city40k'


@lru_cache(maxsize=1)
def _registry():
    """Load only registry declarations: scenario-matrix has an unguarded CLI.

    This follows the existing AST-loading convention in test_campaign_matrix.py,
    but excludes even imports, parser construction and unrelated driver code.
    """
    path = ROOT / 'tests/ai/scenario-matrix.py'
    constants = {'MP', 'AAA_MAP', 'AAA_OPTIONS', 'AAA_DUNE2R_OPTIONS', 'HOUSES',
                 'CLASSES', 'DIFFICULTY', 'QUANTBOT_CODE', 'LADDER_SEEDS', 'TEAM_SEEDS'}
    functions = {'mp_map', 'match', 'team_slots', 'ffa', 'skirmish_spec', 'control_cells',
                 'matrix', 'campaign_missions', 'match_game', 'campaign_game'}
    body, found = [], set()
    for node in ast.parse(path.read_text(encoding='utf-8'), str(path)).body:
        if isinstance(node, ast.FunctionDef) and node.name in functions:
            body.append(node)
            found.add(node.name)
        elif (isinstance(node, ast.Assign) and len(node.targets) == 1
              and isinstance(node.targets[0], ast.Name) and node.targets[0].id in constants):
            body.append(node)
            found.add(node.targets[0].id)
    missing = (constants | functions) - found
    if missing:
        raise ValueError(f'Scenario registry declarations changed: {sorted(missing)}')
    namespace = {'root': ROOT, 'Path': Path}
    exec(compile(ast.Module(body=body, type_ignores=[]), str(path), 'exec'), namespace)
    return SimpleNamespace(**namespace)


def _template_id(cell):
    return f'{cell["category"]}/{cell["name"]}/{cell["mod"]}'


def _exclusion(cell, reason):
    return dict(id=_template_id(cell), category=cell['category'], mod=cell['mod'], reason=reason)


def _excluded_reason(cell):
    if cell.get('reworked'):
        return 'Reworked/RWRK_ alternate authored collection, not the original vanilla or DCITY campaign.'
    if cell['category'] == 'ladder':
        return 'Difficulty-ladder permutation, not an independent default scenario template.'
    if cell.get('original_rules'):
        return 'Forces OriginalCampaignAI ON/OFF; only native/default Campaign AI rules belong in this comparison.'
    if cell['kind'] == 'match' and cell.get('opt_in') and cell['name'] != CITY_LOBBY:
        return 'Opt-in weak-seat, difficulty-calibration, fortress-mirror or long-duration research variant.'
    return None


def _match_case(registry, cell, difficulty):
    # index 0 retains the registered house/start assignment; the map seed is also 42.
    game = registry.match_game(cell, 0, 42)
    quantbot = registry.CLASSES[registry.QUANTBOT_CODE[difficulty]]
    controllers = {house: quantbot if code in registry.DIFFICULTY else registry.CLASSES[code]
                   for house, _, code in game['sides']}
    sides = ','.join(f'{house}:{team}:{controllers[house]}' for house, team, _ in game['sides'])
    arguments = ['--scenario', '--house', game['sides'][0][0], '--scenario-sides', sides, '--local-spectator']
    if game['skirmish']:
        arguments += ['--skirmish', game['skirmish']]
    else:
        arguments += ['--custom-map', str(game['path'])]
    if game['options']:
        arguments += ['--game-options', str(game['options'])]
    case = dict(id=f'{_template_id(cell)}/{difficulty}', category=cell['category'], mod=cell['mod'],
                args=arguments, difficulty=difficulty, expected_houses=len(game['sides']),
                controllers=controllers,
                description=f'{cell["name"]}: registered houses, teams and options; all QuantBots {difficulty}, '
                            'other controller families unchanged.')
    if game['path']:
        case['map'] = str(Path(game['path']).relative_to(ROOT))
    return case


def _campaign_cases(registry, cell):
    city = cell.get('city', False)
    houses = ('atreides',) if city else cell.get('houses', CAMPAIGN_HOUSES)
    missions = ([(min(mission, 9), mission) for mission in range(1, 11)] if city
                else registry.campaign_missions())
    family = 'campaign-ai' if cell['enemy_ai'] == 'campaign' else 'quantbot'
    for difficulty in DIFFICULTIES:
        normalized = dict(cell, partner=difficulty, enemy_difficulty=difficulty, ai_only=True)
        for mode in ('full', 'single'):
            for house in houses:
                for level, mission in missions:
                    game = registry.campaign_game(normalized, house, level, mission, 42, mode)
                    arguments = ['--scenario', '--campaign-ai-only', '--house', game['house'],
                                 '--level', str(game['level']), '--mission', str(game['mission']),
                                 '--partner-difficulty', game['partner'], '--enemy-ai', game['enemy_ai'],
                                 '--enemy-difficulty', game['enemy_difficulty'], '--campaign-mode', game['campaign_mode']]
                    if game.get('city_campaign'):
                        arguments.append('--city-campaign')
                    collection = 'DCITY' if city else 'original authored'
                    enemies = 'native CampaignAIPlayer enemies' if family == 'campaign-ai' else f'{difficulty} QuantBot enemies'
                    yield dict(id=f'{cell["category"]}/{cell["mod"]}/{family}/{house}-m{mission:02d}/{mode}/{difficulty}',
                               category=cell['category'], mod=cell['mod'], args=arguments, difficulty=difficulty,
                               # Native summaries retain only houses initially alive, not every setup roster row.
                               # Original maps may be in PAK assets: do not guess a measured house count/controller set.
                               expected_houses=None,
                               description=f'{collection} {house} mission {mission}, {mode} mode: sole {difficulty} '
                                           f'QuantBot objective house, {enemies}; native objectives and rules.')


def inventory():
    """Return (cases, exclusions); all paths resolve from ROOT, never the caller's cwd.

    Case args omit build/output/probe/minutes/seed/mod CLI arguments. Match
    controllers are exact named-house classes. Campaign controller maps/counts
    are deliberately unspecified because the native summary filters absent houses.
    Exclusion dictionaries have id/category/mod/reason; covered_by denotes an
    equivalent setup, not unsupported content. No builds, subprocesses or writes.
    """
    registry = _registry()
    cases, exclusions = [], []
    campaign_templates, match_setups = {}, {}
    for cell in registry.matrix(enemy_difficulty='hard') + registry.control_cells():
        reason = _excluded_reason(cell)
        if reason:
            exclusions.append(_exclusion(cell, reason))
            continue
        if cell['kind'] == 'campaign':
            houses = ('atreides',) if cell.get('city') else tuple(cell.get('houses', CAMPAIGN_HOUSES))
            key = (cell['category'], cell['mod'], cell['enemy_ai'], bool(cell.get('city')), houses)
            if key in campaign_templates:
                excluded = _exclusion(cell, 'Same campaign setup after requested QuantBot tier and sole-AI normalization; '
                                            'all missions, both modes and both tiers are already covered.')
                excluded['covered_by'] = campaign_templates[key]
                exclusions.append(excluded)
                continue
            campaign_templates[key] = _template_id(cell)
            cases.extend(_campaign_cases(registry, cell))
            continue
        if not any(code in registry.DIFFICULTY for code, _ in cell['slots']):
            exclusions.append(_exclusion(cell, 'No QuantBot in this template to receive the paired switch.'))
            continue
        for difficulty in DIFFICULTIES:
            case = _match_case(registry, cell, difficulty)
            key = (case['mod'], tuple(case['args']))
            if key in match_setups:
                exclusions.append(dict(id=case['id'], category=case['category'], mod=case['mod'],
                                       reason='Identical houses, teams, map and options after QuantBot tier normalization.',
                                       covered_by=match_setups[key]))
                continue
            match_setups[key] = case['id']
            cases.append(case)
    return cases, exclusions
