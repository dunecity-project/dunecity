#!/usr/bin/env python3
"""Convert the current world of a saved DuneCity game into a playable scenario INI.

This is a diagnostic tool, not part of the shipped game. It injects
``tools/scenarios/save-scenario-export.inc`` into a generated ``main.cpp`` and
links it against the existing Ninja build, the same way the real-engine probes
under ``scenarios/`` do, so the conversion runs through the production save loader
and the production map-editor writer.

Three engine runs, one process each, so no run inherits another's state:

  fixture  (``--selftest`` only) build a small synthetic world and save it
  export   load the save, write the scenario INI and the captured facts
  verify   load the generated INI as an ordinary custom game, compare it against
           those facts, then step a bounded match

Everything happens in an isolated ``DUNECITY_USERDIR`` with a dead metaserver
address, dummy SDL drivers and the intro disabled. The input save is only read.

Examples::

    tools/scenarios/export-save-scenario.py \\
        --save  .../capture/save/3waysplit.dls \\
        --output .../export-work/3waysplit-current.ini \\
        --work-dir .../export-work/run

    tools/scenarios/export-save-scenario.py --selftest --work-dir /tmp/selftest
"""
import argparse
import configparser
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'scenarios/harness'))
from probe_profile import NATIVE_TARGET, native_build_commands, native_probe_binary, native_probe_includes  # noqa: E402
NATIVE_INCLUDES = ''.join('#include "' + p.as_posix() + '"\n' for p in native_probe_includes(root))
from probe_profile import discard_profile_assets, prepare_profile  # noqa: E402

TARGET = NATIVE_TARGET
NEEDLE = 'int menuResult = MainMenu().showMenu();'
DEFAULT_FIXTURE_MAP = root / 'data/maps/skirmish/Classic/3P - 64x32 - Middle Man.ini'

# What an ordinary scenario INI cannot carry, and therefore what a converted
# world starts without. Recorded in the report so nobody mistakes the result for
# a save-game replay.
KNOWN_RESETS = [
    'city simulation state (population, funds, demand, tax receipts)',
    'per-zone residential population and tile zone density',
    'production queues, build progress and unit orders/targets',
    'structure upgrade levels',
    'unit cargo and the contents of carryalls, refineries and repair yards',
    'fog of war and per-house exploration',
    'game cycle count and elapsed match time',
    'lobby game options (concrete required, fog, spice income factors, unit limits)',
    'fractional per-tile spice amounts (terrain class is kept, the amount is re-rolled)',
    'destroyed-structure rubble overlays',
    'CHOAM stock, which is reset to the map editor defaults',
]


def reject_aliased_paths(save, output, report):
    """Refuse to run when two of the three paths name the same file.

    ``Path.resolve`` already collapses ordinary symlink aliases, but it keeps a
    hardlink's own name and, on a case-insensitive filesystem, whatever case the
    caller typed. Either alias would let the scenario or the report overwrite the
    input save. Where both paths exist, ``samefile`` settles it on filesystem
    identity instead of on the text; comparing the text still covers two
    destinations that do not exist yet. This runs before ``--force`` and before
    anything is written.
    """
    labelled = (('save input', save), ('scenario output', output), ('report', report))
    for index, (first, left) in enumerate(labelled):
        for second, right in labelled[index + 1:]:
            same = left == right
            if not same and left.exists() and right.exists():
                try:
                    same = left.samefile(right)
                except OSError:
                    same = False
            if same:
                raise SystemExit('The ' + first + ' and the ' + second + ' must be distinct paths: '
                                 + str(left) + ' and ' + str(right) + ' are the same file.')


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, default=root / 'build')
    parser.add_argument('--work-dir', type=Path, required=True,
                        help='Scratch directory for the generated binary, profile and logs')
    parser.add_argument('--save', type=Path,
                        help='Saved game to convert (required unless --selftest)')
    parser.add_argument('--output', type=Path,
                        help='Scenario INI to write (defaults to <work-dir>/<save stem>-current.ini)')
    parser.add_argument('--report', type=Path,
                        help='Machine-readable report (defaults to <work-dir>/report.json)')
    parser.add_argument('--force', action='store_true',
                        help='Overwrite an existing --output; refused by default')
    parser.add_argument('--match-seconds', type=int, default=60,
                        help='In-game seconds to step after loading the generated scenario')
    parser.add_argument('--search-radius', type=int, default=24,
                        help='How far a unit may be relocated when its own tile is unusable')
    parser.add_argument('--author', default='DuneCity save export',
                        help='BASIC.Author for the generated scenario')
    parser.add_argument('--profile-from', type=Path,
                        help='Copy settings and installed mods from this profile so the exact '
                             'pinned mod revision of the save resolves offline')
    parser.add_argument('--selftest', action='store_true',
                        help='Build a synthetic world first and convert that instead of --save')
    parser.add_argument('--fixture-map', type=Path, default=DEFAULT_FIXTURE_MAP,
                        help='Bundled map the synthetic world is built on')
    parser.add_argument('--fixture-draft', metavar='NAME',
                        help='Build the synthetic world on an authored copy of the mod, so the save '
                             'pins an exact Workshop revision; the copy is then deleted and a '
                             'retired sharing queue seeded, so loading must resolve the revision '
                             'from the local store and drop the queue without publishing anything')
    parser.add_argument('--min-structures', type=int, default=0,
                        help='Fail unless the reloaded scenario holds at least this many structures. '
                             'Use it to prove a converted world is not merely a starting map.')
    parser.add_argument('--min-units', type=int, default=0,
                        help='Fail unless the reloaded scenario holds at least this many units')
    parser.add_argument('--keep-going', action='store_true',
                        help='Write the report even when a phase fails')
    parser.add_argument('--keep-profile-assets', action='store_true',
                        help="Keep the work profile's regenerated mods and workshop revisions after a "
                             'successful run (deleted by default; logs, facts and the report stay)')
    arguments = parser.parse_args()
    if not arguments.selftest and arguments.save is None:
        parser.error('--save is required unless --selftest is given.')
    if arguments.fixture_draft is not None and not arguments.selftest:
        parser.error('--fixture-draft needs --selftest.')
    if not 1 <= arguments.match_seconds <= 3600:
        parser.error('--match-seconds must be between 1 and 3600.')
    if not 1 <= arguments.search_radius <= 64:
        parser.error('--search-radius must be between 1 and 64.')
    return arguments


def build_probe(build, work):
    """Compile and link the diagnostic binary from the existing Ninja build."""
    subprocess.run(['python3', str(root / 'scripts/check-build-deps.py'), str(build)], check=True)
    commands = native_build_commands(build)
    main = (root / 'src/main.cpp').read_text()
    if main.count(NEEDLE) != 1:
        raise RuntimeError('Main-menu injection point changed; update export-save-scenario.py.')
    main = main.replace(NEEDLE, 'int menuResult = runSaveScenarioExport();')
    main = main.replace('if(shouldPlayIntro && (bFirstInit==true))',
                        'if(false && shouldPlayIntro && (bFirstInit==true))')
    position = main.index('int main(')
    injection = ('#define DUNECITY_SCENARIO_FIXTURE_INC "'
                 + str(root / 'scenarios/harness/save-scenario-fixture.inc') + '"\n'
                 + '#include "' + str(root / 'tools/scenarios/save-scenario-export.inc') + '"\n')
    main = main[:position] + NATIVE_INCLUDES + injection + main[position:]
    source = work / 'scenario-export-main.cpp'
    source.write_text(main)

    compile_command = shlex.split(next(line for line in commands
                                       if ' -c ' in line and '/src/main.cpp' in line))
    for option in ('-include', '-MT', '-MF'):
        if option in compile_command:
            index = compile_command.index(option)
            del compile_command[index:index + 2]
    for option in ('-MD', '-MMD'):
        if option in compile_command:
            compile_command.remove(option)
    obj = work / 'scenario-export-main.o'
    compile_command[compile_command.index('-o') + 1] = str(obj)
    compile_command[compile_command.index('-c') + 1] = str(source)
    # Diagnostic-only: lets the tool read the loaded world and the editor's own
    # fields without adding accessors to shipped classes.
    compile_command.append('-fno-access-control')

    binary = native_probe_binary(build, work, 'scenario-export')
    link = shlex.split(next(line for line in commands if ' -o ' + TARGET + ' ' in line))
    link = link[link.index('&&') + 1:]
    link = link[:link.index('&&')]
    link[link.index('-o') + 1] = str(binary)
    link = [str(obj) if argument.endswith('/main.cpp.o') else argument for argument in link]

    with (work / 'build.log').open('w') as log:
        subprocess.run(compile_command, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
        subprocess.run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    return binary


def run_phase(binary, work, profile, name, extra_env, timeout=1800):
    """One engine process. Returns the SCENARIO_EXPORT_ lines it logged."""
    environment = dict(os.environ,
                       DUNECITY_USERDIR=str(profile),
                       SDL_VIDEODRIVER='dummy',
                       SDL_AUDIODRIVER='dummy',
                       SCENARIO_EXPORT_MODE=name,
                       **extra_env)
    log_path = work / ('run-' + name + '.log')
    with log_path.open('w') as log:
        subprocess.run([str(binary), '--window', '--showlog'], cwd=work, env=environment,
                       stdout=log, stderr=subprocess.STDOUT, check=True, timeout=timeout)
    lines = [line for line in log_path.read_text().splitlines() if 'SCENARIO_EXPORT_' in line]
    for line in lines:
        print(line)
    if not any(('SCENARIO_EXPORT_PASS: ' + name) in line for line in lines):
        raise RuntimeError('Phase ' + name + ' did not pass; see ' + str(log_path))
    return lines


def prepare_pinned_save_profile(profile, draft, fixture_lines):
    """Leave the save's authored mod only in the revision store, beside a retired queue.

    Deletes the draft and its installed ws-<hash> copy, so loading must rebuild the mod from
    workshop/revisions, and seeds workshop/outbox the way releases before 2026-10-18 left it.
    """
    revisions = [line.split('SCENARIO_EXPORT_FIXTURE_REVISION: ', 1)[1].strip()
                 for line in fixture_lines if 'SCENARIO_EXPORT_FIXTURE_REVISION: ' in line]
    if len(revisions) != 1 or len(revisions[0]) != 64:
        raise RuntimeError('The fixture did not report the save\'s pinned mod revision.')
    revision = revisions[0]
    if not (profile / 'workshop/revisions' / revision / 'manifest').is_file():
        raise RuntimeError('The pinned mod revision is not in the local store: ' + revision)
    for installed in (profile / 'mods' / draft, profile / 'mods' / ('ws-' + revision)):
        shutil.rmtree(installed, ignore_errors=True)
        if installed.exists():
            raise RuntimeError('Could not remove ' + str(installed))
    # The two entry forms older releases wrote: a map collection and a host publication.
    outbox = profile / 'workshop/outbox'
    outbox.mkdir(parents=True, exist_ok=True)
    (outbox / revision).write_text('collect')
    (outbox / ('a' * 64)).write_text('a' * 64)
    return revision


def check_pinned_save_load(work, profile, revision, facts):
    """The save loaded on its exact revision, from the store, and nothing was published."""
    loaded = scalar(facts, 'mod', convert=str, default='')
    if loaded != 'ws-' + revision:
        raise RuntimeError('The save loaded on ' + repr(loaded) + ' instead of its pinned revision '
                           'ws-' + revision + '.')
    if (profile / 'workshop/outbox').exists():
        raise RuntimeError('The retired sharing queue survived opening the revision store.')
    log = (work / 'run-export.log').read_text(errors='replace')
    if 'Workshop: removed the retired automatic sharing queue' not in log:
        raise RuntimeError('Removing the retired sharing queue was not logged.')
    for retired in ('queued sharing', 'community catalogue', '/v1/content/'):
        if retired in log:
            raise RuntimeError('Loading the save still reached the sharing path: ' + retired)
    print('SCENARIO_EXPORT_PINNED_SAVE: loaded ws-' + revision + ' from the revision store; '
          'retired queue removed; no publication')



def read_facts(path):
    """The flat facts the engine wrote, grouped by record kind."""
    facts = {}
    for line in path.read_text().splitlines():
        if not line.strip():
            continue
        kind, _, rest = line.partition(' ')
        facts.setdefault(kind, []).append(rest)
    return facts


def scalar(facts, kind, convert=int, default=None):
    values = facts.get(kind)
    if not values:
        return default
    return convert(values[0].split()[0]) if convert is int else convert(values[0])


def summarise_export(facts):
    houses, structures_by_house, units_by_house = {}, {}, {}
    for row in facts.get('house', []):
        fields = row.split()
        house_id, team, credits, structures, units, active = (int(fields[i]) for i in range(6))
        houses[fields[6] if len(fields) > 6 else str(house_id)] = {
            'house_id': house_id, 'team': team, 'credits': credits,
            'structures': structures, 'units': units, 'active': bool(active),
        }
    for row in facts.get('struct', []):
        house = int(row.split()[0])
        structures_by_house[house] = structures_by_house.get(house, 0) + 1
    for row in facts.get('unit', []):
        house = int(row.split()[0])
        units_by_house[house] = units_by_house.get(house, 0) + 1
    relocated = []
    for row in facts.get('unit', []):
        fields = row.split()
        if int(fields[7]):
            relocated.append({
                'item_id': int(fields[1]), 'object_id': int(fields[11]),
                'house': int(fields[0]),
                'source': [int(fields[8]), int(fields[9])],
                'placed': [int(fields[2]), int(fields[3])],
                'on_map_in_save': bool(int(fields[10])),
            })
    items = {}
    for row in facts.get('item', []):
        fields = row.split(' ', 2)
        items[fields[2]] = int(fields[1])
    size = facts.get('size', ['0 0'])[0].split()
    return {
        'dimensions': {'x': int(size[0]), 'y': int(size[1])},
        'tech_level': scalar(facts, 'tech', default=0),
        'win_flags': scalar(facts, 'win', default=0),
        'lose_flags': scalar(facts, 'lose', default=0),
        'source_game_cycle': scalar(facts, 'cycle', default=0),
        'source_mod': scalar(facts, 'mod', convert=str, default=''),
        'city_simulation_active_in_save': bool(scalar(facts, 'citysim', default=0)),
        'substrate_fallback_house': scalar(facts, 'substrate_fallback_house', default=0),
        'structures_total': len(facts.get('struct', [])),
        'units_total': len(facts.get('unit', [])),
        'concrete_tiles': len(facts.get('concrete', [])),
        'road_tiles': len(facts.get('road', [])),
        'houses': houses,
        'structures_per_house': structures_by_house,
        'units_per_house': units_by_house,
        'relocated_units': relocated,
        'reset_order_modes': [dict(zip(('object_id', 'source_mode', 'scenario_mode'),
                                      map(int, row.split())))
                              for row in facts.get('reset_mode', [])],
        'unowned_substrate_tiles': sum(int(row.split()[2]) < 0
                                      for kind in ('road', 'concrete')
                                      for row in facts.get(kind, [])),
        'item_counts': items,
    }


def summarise_verify(facts):
    numbers = {}
    for kind in ('structures', 'units', 'concrete', 'roads', 'active_houses', 'terrain_mismatch',
                 'road_missing', 'added_auto_roads', 'unexpected_roads', 'substrate_owner_mismatch', 'structure_missing', 'unit_missing',
                 'unit_angle_mismatch', 'unit_mode_mismatch', 'health_outside_quantization',
                 'relocated_units', 'match_seconds', 'match_cycles', 'match_finished_early',
                 'failures'):
        value = scalar(facts, kind)
        if value is not None:
            numbers[kind] = value
    houses = {}
    for row in facts.get('house', []):
        fields = [int(field) for field in row.split()]
        houses[fields[0]] = {'team': fields[1], 'credits': fields[2],
                             'structures': fields[3], 'units': fields[4]}
    items = {}
    for row in facts.get('item', []):
        fields = row.split(' ', 2)
        items[fields[2]] = int(fields[1])
    return {'counts': numbers, 'houses': houses, 'item_counts': items,
            'automatic_road_frontage': [list(map(int, row.split())) for row in facts.get('auto_road', [])],
            'failures': facts.get('failure', [])}


def main():
    arguments = parse_arguments()
    build = arguments.build_dir.resolve()
    work = arguments.work_dir.resolve()
    work.mkdir(parents=True, exist_ok=True)

    save = (work / 'fixture-world.dls') if arguments.selftest else arguments.save.resolve()
    output = (arguments.output.resolve() if arguments.output
              else work / (save.stem + '-current.ini'))
    report_path = arguments.report.resolve() if arguments.report else work / 'report.json'
    reject_aliased_paths(save, output, report_path)
    profile = work / 'profile'
    staged_output = profile / 'maps/singleplayer' / output.name
    staged_sidecar = Path(str(staged_output) + '.workshop.ini')
    output_sidecar = Path(str(output) + '.workshop.ini')
    reject_aliased_paths(save, staged_output, report_path)
    reject_aliased_paths(save, staged_sidecar, report_path)
    reject_aliased_paths(save, output_sidecar, report_path)
    if output.exists() and not arguments.force:
        raise SystemExit('Refusing to overwrite ' + str(output) + '; pass --force or pick another path.')
    if not arguments.selftest and not save.is_file():
        raise SystemExit('No such saved game: ' + str(save))

    facts_path = work / 'export-facts.txt'
    verify_path = work / 'verify-facts.txt'
    for stale in (facts_path, verify_path):
        if stale.exists():
            stale.unlink()

    binary = build_probe(build, work)
    active_mod = prepare_profile(profile, arguments.profile_from, [] if arguments.selftest else [save])
    # The editor only writes user maps. Export through this tool's isolated user
    # profile, then publish the completed scenario and its matching revision.
    staged_output.parent.mkdir(parents=True, exist_ok=True)
    if staged_output != output:
        if output_sidecar.exists():
            shutil.copyfile(output_sidecar, staged_sidecar)
        else:
            staged_sidecar.unlink(missing_ok=True)
    if active_mod:
        print('SCENARIO_EXPORT_PROFILE: active_mod=' + active_mod)

    report = {
        'tool': 'tools/scenarios/export-save-scenario.py',
        'mode': 'selftest' if arguments.selftest else 'save',
        'source_commit': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=root,
                                                 text=True).strip(),
        'working_tree_modified': bool(subprocess.check_output(
            ['git', 'status', '--porcelain'], cwd=root, text=True).strip()),
        'tool_sha256': hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        'probe_source_sha256': hashlib.sha256(
            (root / 'tools/scenarios/save-scenario-export.inc').read_bytes()).hexdigest(),
        'inputs': {
            'save': str(save),
            'fixture_map': str(arguments.fixture_map) if arguments.selftest else None,
            'search_radius': arguments.search_radius,
            'match_seconds': arguments.match_seconds,
        },
        'outputs': {'scenario': str(output), 'work_dir': str(work)},
        'known_resets': KNOWN_RESETS,
        'phases': {},
    }

    try:
        if arguments.selftest:
            fixture_map = arguments.fixture_map.resolve()
            if not fixture_map.is_file():
                raise SystemExit('No such fixture map: ' + str(fixture_map))
            fixture_env = {
                'SCENARIO_EXPORT_SAVE': str(save),
                'SCENARIO_EXPORT_FIXTURE_MAP': str(fixture_map),
            }
            if arguments.fixture_draft:
                shutil.rmtree(profile / 'mods' / arguments.fixture_draft, ignore_errors=True)
                fixture_env['SCENARIO_EXPORT_FIXTURE_DRAFT'] = arguments.fixture_draft
            fixture_lines = run_phase(binary, work, profile, 'fixture', fixture_env)
            if arguments.fixture_draft:
                pinned_mod = prepare_pinned_save_profile(profile, arguments.fixture_draft, fixture_lines)
                report['inputs']['pinned_mod_revision'] = pinned_mod
            report['inputs']['fixture_map_sha256'] = hashlib.sha256(
                fixture_map.read_bytes()).hexdigest()
            # Overwriting a map whose revision sidecar names a revision the local Workshop
            # store no longer holds (a cleared cache, or a cleaned-up work-dir profile) must
            # still save it, as a new revision. Every selftest starts from such a sidecar.
            staged_sidecar.write_text('; Workshop revision\n\n[Workshop]\nID=' + '0' * 32 + '\nVersion=1\n'
                                      'Hash=' + 'f' * 64 + '\nName=' + output.stem + '\nMod=dunecity\n'
                                      'Base=""\nImmutable=false\n')

        save_bytes = save.read_bytes()
        report['inputs']['save_sha256'] = hashlib.sha256(save_bytes).hexdigest()
        report['inputs']['save_bytes'] = len(save_bytes)

        run_phase(binary, work, profile, 'export', {
            'SCENARIO_EXPORT_SAVE': str(save),
            'SCENARIO_EXPORT_OUTPUT': str(staged_output),
            'SCENARIO_EXPORT_FACTS': str(facts_path),
            'SCENARIO_EXPORT_AUTHOR': arguments.author,
            'SCENARIO_EXPORT_SEARCH_RADIUS': str(arguments.search_radius),
        })
        if arguments.fixture_draft:
            check_pinned_save_load(work, profile, pinned_mod, read_facts(facts_path))
        # The input save must come out byte-identical: this tool only reads it.
        if hashlib.sha256(save.read_bytes()).hexdigest() != report['inputs']['save_sha256']:
            raise RuntimeError('The exporter modified its input save.')
        if staged_output != output:
            output.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(staged_output, output)
            if staged_sidecar.exists():
                shutil.copyfile(staged_sidecar, output_sidecar)
            else:
                output_sidecar.unlink(missing_ok=True)
        report['phases']['export'] = summarise_export(read_facts(facts_path))
        report['outputs']['scenario_sha256'] = hashlib.sha256(output.read_bytes()).hexdigest()
        report['outputs']['scenario_bytes'] = output.stat().st_size
        report['outputs']['revision_sidecar'] = (
            str(output) + '.workshop.ini' if Path(str(output) + '.workshop.ini').exists() else None)
        if arguments.selftest:
            pinned = configparser.ConfigParser(interpolation=None)
            pinned.read(str(output) + '.workshop.ini')
            revision = pinned.get('Workshop', 'Hash', fallback='')
            if not (profile / 'workshop/revisions' / revision / 'manifest').is_file():
                raise RuntimeError('The exported map is not pinned to a revision in the store: ' + revision)

        run_phase(binary, work, profile, 'verify', {
            'SCENARIO_EXPORT_OUTPUT': str(output),
            'SCENARIO_EXPORT_FACTS': str(facts_path),
            'SCENARIO_EXPORT_VERIFY_FACTS': str(verify_path),
            'SCENARIO_EXPORT_MATCH_SECONDS': str(arguments.match_seconds),
        })
        report['phases']['verify'] = summarise_verify(read_facts(verify_path))
        counts = report['phases']['verify']['counts']
        report['thresholds'] = {'min_structures': arguments.min_structures,
                                'min_units': arguments.min_units}
        if counts.get('structures', 0) < arguments.min_structures:
            raise RuntimeError('The reloaded scenario holds %d structures, fewer than the required %d.'
                               % (counts.get('structures', 0), arguments.min_structures))
        if counts.get('units', 0) < arguments.min_units:
            raise RuntimeError('The reloaded scenario holds %d units, fewer than the required %d.'
                               % (counts.get('units', 0), arguments.min_units))
        report['result'] = 'pass'
    except Exception as error:                      # noqa: BLE001 - reported, then re-raised
        report['result'] = 'fail'
        report['error'] = str(error)
        if verify_path.exists():
            report['phases']['verify'] = summarise_verify(read_facts(verify_path))
        report_path.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
        print('SCENARIO_EXPORT_REPORT: ' + str(report_path))
        if not arguments.keep_going:
            raise
        return 1

    report_path.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
    print('SCENARIO_EXPORT_REPORT: ' + str(report_path))
    print('SCENARIO_EXPORT_SCENARIO: ' + str(output))
    if not arguments.keep_profile_assets:
        # ~70 MB of bundled mods and captured revisions per run, which the engine
        # reinstalls and recaptures on the next run.
        discard_profile_assets(profile)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
