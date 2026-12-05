"""Exercise real CTest admission using actual single-game scheduling properties.

The tiny workers stand in for games; native game correctness and contention are
validated separately on the frozen shared build. No game is compiled here.
"""
from pathlib import Path
import importlib.util
import json
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CASES = ('quantbot_custom_attack', 'quantbot_police_placement', 'quantbot_battery_clearance',
         'trooper_anti_air_probe', 'community_maps_startup', 'body_angle_probe',
         'menu_navigation_probe_core_640x480', 'menu_navigation_probe_core_854x480',
         'menu_navigation_probe_core_1280x720', 'menu_navigation_probe_tornie-family_640x480',
         'menu_navigation_probe_tornie-family_854x480', 'menu_navigation_probe_tornie-family_1280x720',
         'natives_probe', 'carryall_flight_probe', 'skirmish_probe_fixture')
# The only tests that may take the whole machine. Other probes reserve PROCESSORS for their
# bounded native workers and keep each worker's output directory and profile private.
EXCLUSIVE = {
    'dunelegacy_gpu_tests': 'real GPU renderer',
    'native_pointer_mapping_probe': 'real window and Cocoa input',
    'mouse_controls_probe': 'real window and Cocoa input',
    'editor_map_library_native': 'real window and Cocoa input',
    'perf_regression': 'budgets calibrated on a quiet machine',
    'quantbot_all_against_atreides': 'runs several games at once (--jobs)',
    'quantbot_all_against_atreides_dune2r': 'runs several games at once (--jobs)',
    'quantbot_scenario_matrix': 'runs several games at once (--jobs)',
    'quantbot_ffa_army_deploys': 'runs several games at once',
    'quantbot_strategy': 'runs its margin seeds as parallel games',
    'ui_gallery_probe': 'runs two games at once and opens the multiplayer menu port',
    'transport_containment_probe': 'four path workers in one game',
    'tornie_object_state_roundtrip': 'four path workers in one game',
    'native_probe_process_lifecycle': 'times out and kills native probe process groups',
    'spectator_online_end_probe': 'a local PHP signalling service and several native peers',
    'native_multiplayer_join_modes': 'a local PHP signalling service and several native peers',
}
WORKER = '''import fcntl, sys, time
with open(sys.argv[1], 'a') as log:
    for event in ('start', 'end'):
        fcntl.flock(log, fcntl.LOCK_EX)
        log.write(event + ' ' + sys.argv[2] + '\\n'); log.flush()
        fcntl.flock(log, fcntl.LOCK_UN)
        if event == 'start': time.sleep(.25)
'''


def scheduling_properties(source, name):
    direct = re.search(r'set_tests_properties\(' + re.escape(name) + r'\s+PROPERTIES[^)]*\)', source)
    if direct:
        return direct[0]
    matches = {}
    for assignment in re.finditer(r'set\((\w+)\s+([^\s)]+)\s*\)', source):
        variable, template = assignment.groups()
        prefix = template.split('${', 1)[0]
        # An unresolved leading namespace can belong to an entirely different loop.
        if '${' not in template or not prefix or not name.startswith(prefix):
            continue
        pattern = ''.join(r'\S+' if part.startswith('${') else re.escape(part)
                          for part in re.split(r'(\$\{[^}]+\})', template))
        if not re.fullmatch(pattern, name):
            continue
        token = '${' + variable + '}'
        properties = re.search(r'set_tests_properties\(' + re.escape(token) + r'\s+PROPERTIES[^)]*\)',
                               source[assignment.end():])
        if properties:
            matches.setdefault(len(prefix), set()).add(properties[0].replace(token, name, 1))
    best = matches[max(matches)] if matches else set()
    if len(best) != 1:
        raise AssertionError('Missing or ambiguous CTest scheduling properties: ' + name)
    return best.pop()


class PropertyTemplateTests(unittest.TestCase):
    def test_literal_namespace_does_not_inherit_an_unrelated_loop(self):
        source = ('set(name native_probe_${case}_${size})\n'
                  'set_tests_properties(${name} PROPERTIES TIMEOUT 1380 PROCESSORS 2)\n'
                  'set(name ${prefix}_${case}_${size})\n'
                  'set_tests_properties(${name} PROPERTIES TIMEOUT 600 PROCESSORS 5)\n')
        properties = scheduling_properties(source, 'native_probe_core_640x480')
        self.assertIn('TIMEOUT 1380 PROCESSORS 2', properties)
        self.assertNotIn('TIMEOUT 600', properties)

    def test_unresolved_namespace_is_not_a_property_match(self):
        source = ('set(name ${prefix}_${case}_${size})\n'
                  'set_tests_properties(${name} PROPERTIES PROCESSORS 5)\n')
        with self.assertRaisesRegex(AssertionError, 'Missing or ambiguous'):
            scheduling_properties(source, 'native_probe_core_640x480')


@unittest.skipUnless(shutil.which('ctest') and sys.platform != 'win32', 'requires CTest and flock')
class SchedulingTests(unittest.TestCase):
    def peak(self, slots):
        source = (ROOT / 'tests/CMakeLists.txt').read_text()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'worker.py').write_text(WORKER)
            lines = []
            for name in CASES:
                properties = scheduling_properties(source, name)
                lines += [f'add_test({name} "{sys.executable}" "{root}/worker.py" "{root}/events" {name})', properties]
            (root / 'CTestTestfile.cmake').write_text('\n'.join(lines))
            subprocess.run(['ctest', '--test-dir', directory, '--parallel', str(slots), '--output-on-failure'],
                           check=True, capture_output=True, text=True, timeout=15)
            active, peak = set(), 0
            for line in (root / 'events').read_text().splitlines():
                event, name = line.split()
                if event == 'start':
                    self.assertNotIn(name, active)
                    active.add(name)
                    peak = max(peak, len(active))
                else:
                    active.remove(name)
            self.assertFalse(active)
            return peak

    def test_mini_overlaps_two_games_but_never_a_third(self):
        self.assertEqual(self.peak(4), 2)

    def test_hosted_budget_does_not_oversubscribe_games(self):
        self.assertEqual(self.peak(2), 1)


class ExclusiveSchedulingTests(unittest.TestCase):
    def test_only_listed_tests_take_the_whole_machine(self):
        source = (ROOT / 'tests/CMakeLists.txt').read_text()
        serial = set()
        for match in re.finditer(r'set_tests_properties\(\s*(\S+)\s+PROPERTIES([^)]*)\)', source):
            if re.search(r'\bRUN_SERIAL\s+TRUE\b', match.group(2)):
                serial.add(match.group(1))
        self.assertEqual(serial, set(EXCLUSIVE),
                         'A single-game probe uses PROCESSORS 2; add RUN_SERIAL only with a reason in EXCLUSIVE')


class MacDependencyCacheTests(unittest.TestCase):
    def key(self, manifest):
        spec = importlib.util.spec_from_file_location('dependency_key', ROOT / 'scripts/vcpkg-dependency-key.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'vcpkg.json'
            path.write_text(json.dumps(manifest))
            return module.dependency_key(path)

    def test_release_bump_reuses_unchanged_dependencies(self):
        manifest = json.loads((ROOT / 'vcpkg.json').read_text())
        before = self.key(manifest)
        manifest['version'] = '99.0.0'
        self.assertEqual(before, self.key(manifest))

    def test_dependency_change_invalidates_cache(self):
        manifest = json.loads((ROOT / 'vcpkg.json').read_text())
        before = self.key(manifest)
        manifest['dependencies'].append('new-dependency')
        self.assertNotEqual(before, self.key(manifest))

    def test_registry_baseline_change_invalidates_cache(self):
        manifest = json.loads((ROOT / 'vcpkg.json').read_text())
        before = self.key(manifest)
        manifest['builtin-baseline'] = '0' * 40
        self.assertNotEqual(before, self.key(manifest))


if __name__ == '__main__':
    unittest.main()
