"""Assemble portable S10 evidence from a completed Windows run; no new benchmarks."""
import argparse
import json
from pathlib import Path
import re
import statistics
import xml.etree.ElementTree as ET

PROJECT = Path(__file__).resolve().parents[3]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run', default='w2')
    args = parser.parse_args()
    if not re.fullmatch(r'[a-zA-Z0-9_-]+', args.run):
        raise ValueError('Invalid run name')
    cache = PROJECT / '.cache/s10' / args.run
    output = PROJECT / 'spikes/s10/windows'

    def read(name):
        return json.loads((cache / name).read_text('utf-8-sig'))

    def write(name, value):
        (output / name).write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n', encoding='utf8')

    def metric(tag):
        result = read(tag + '.metric.json')
        if result['exit'] != 0:
            raise ValueError('Unsuccessful final phase: ' + tag)
        return result

    tests = {}
    for variant in ('a', 'b'):
        for profile in ('default', 'minimal', 'oss'):
            for mode in ('offscreen', 'windows', 'de'):
                tag = f'{variant}.{profile}.selftest-{mode}'
                data = metric(tag)
                log = (cache / (tag + '.log')).read_text('utf16')
                rows = re.search(r'rows=(\d+) fetches=(\d+) scroll_ms=(\d+)', log)
                gl = re.search(r'gl_initialized=(\d+) frames=(\d+) frame=(\d+)x(\d+)', log)
                title = re.search(r'^title=(.+)$', log, re.MULTILINE)
                assert rows and gl and title and 'qm_loaded=1' in log and 'selftest=ok' in log
                assert tuple(map(int, rows.groups()[:2])) == (250000, 250)
                if mode == 'windows':
                    assert all(int(v) > 0 for v in gl.groups())
                if mode == 'de':
                    assert title[1].strip() == 'Objekte'
                plugin = 'qwindows' if mode == 'windows' else 'qoffscreen'
                expected = f'windows-deploy-{variant}-{profile}/platforms/{plugin}.dll" loaded library'
                assert expected in log.replace('\r', '').replace('\n', '')
                tests[tag] = {**data, 'rows': int(rows[1]), 'fetches': int(rows[2]),
                              'scroll_ms': int(rows[3]), 'gl_initialized': bool(int(gl[1])),
                              'frames': int(gl[2]), 'framebuffer': [int(gl[3]), int(gl[4])],
                              'qm_loaded': True, 'title': title[1].strip(),
                              'platform_plugin_loaded_from_deployment': True, 'selftest': 'ok'}
    license_inputs = read('windows-license-inputs.json')
    for name, deployment in license_inputs['deployments'].items():
        filenames = {Path(f['path']).name.lower() for f in deployment['files']}
        assert not any('qml' in n or 'quick' in n for n in filenames)
        if name.endswith('.oss'):
            assert not filenames & {'qt6network.dll', 'icuuc.dll', 'dxcompiler.dll', 'dxil.dll',
                                    'd3dcompiler_47.dll', 'vc_redist.x64.exe'}
    warm = [{'configure': metric(f'a-warm{i}.configure'), 'build': metric(f'a-warm{i}.build')}
            for i in range(1, 4)]
    for row in warm:
        row['total_seconds'] = row['configure']['seconds'] + row['build']['seconds']
    minlog = (cache / 'windows-min.log').read_text('utf16')
    assert '100% tests passed, 0 tests failed out of 189' in minlog
    junit = ET.parse(cache / 'windows-min-junit.xml').getroot().attrib
    assert all(junit[k] == '0' for k in ['failures', 'disabled', 'skipped'])
    data = {
        'task': 'T-059', 'platform': 'Windows x64', 'date': '2026-12-14',
        'base': 'claude/S10@c746a76f57012bf995098d5c2f41eed3e84c8510',
        'cold_source_commit': 'c37f83e', 'threads_requested': 12,
        'baseline': '9eec002df1cd109f8f104cd966a763daf9751489',
        'triplet': 'x64-windows', 'host_triplet': 'x64-windows',
        'manifest_features': ['gl', 'linguist', 'deploy'],
        'qtbase_features': ['core', 'doubleconversion', 'freetype', 'gui', 'network', 'opengl',
                            'png', 'thread', 'widgets', 'windeployqt'],
        'qttools_features': ['core', 'designer', 'linguist'],
        'outer_cmake': '4.2.0', 'vcpkg_port_cmake': '4.4.3', 'msvc': '19.44.35223.0',
        'vcpkg_tool': '2026-09-26-51bf87ca6e9bf3e622d84ff323bd202ab1ca0c0b',
        'conditions': {'background': 'browsers and IDE remained running',
                       'other_builds_or_test_suites_during_benchmarks': False,
                       'release_only_triplet': False, 'probe_configuration': 'Release',
                       'cold_caches': f'.cache/s10/{args.run}', 'raw_logs': f'.cache/s10/{args.run}'},
        'variant_a': {'qt_version': '6.11.2', 'cold_configure': metric('a-cold.configure'),
                      'cold_probe_build': metric('a-cold.build'), 'warm': warm,
                      'warm_medians_seconds': {
                          'configure': statistics.median(r['configure']['seconds'] for r in warm),
                          'build': statistics.median(r['build']['seconds'] for r in warm),
                          'total': statistics.median(r['total_seconds'] for r in warm)},
                      'sizes': read('a-cold.sizes.json')},
        'variant_b': {'qt_version': '6.10.2', 'kit': 'win64_msvc2022_64', 'aqtinstall': '3.3.0',
                      'python': '3.10.11', 'archive_revision': '6.10.2-0-202601261212',
                      'archive_mirror': 'https://qt.mirror.constant.com/',
                      'venv': metric('b.venv'), 'pip': metric('b.pip'),
                      'base_acquisition': metric('b.install'), 'extra_acquisition': metric('b.install-extra'),
                      'qt_acquisition_total_seconds': metric('b.install')['seconds'] + metric('b.install-extra')['seconds'],
                      'archives': ['qtbase', 'qttools', 'qtdeclarative'],
                      'extra_reason': 'Official lupdate imports Qt6Qml.dll; no QML/Quick DLL is deployed',
                      'sizes_base_only': read('b.install.sizes.json'),
                      'sizes_full': read('b.install.full-sizes.json'),
                      'configure': metric('b.configure'), 'build': metric('b.build'),
                      'reuse': 'Existing SDK directory reused; no timed second download'},
        'deployment_metrics': {f'{v}.{p}': metric(f'{v}.deploy-{p}') for v in ('a', 'b')
                               for p in ('default', 'minimal', 'oss')},
        'linguist': {f'{v}.{t}': metric(f'{v}.{t}') for v in ('a', 'b') for t in ('lupdate', 'lrelease')},
        'selftests': tests,
        'minimal_gate': {'command': 'tools\\build_min.cmd --ci -j1',
                         'junit': {k: junit[k] for k in ['tests', 'failures', 'disabled', 'skipped']},
                         'seconds': float(re.search(r'Total Test time \(real\) =\s+([\d.]+) sec', minlog)[1])},
        'diagnostics': {'bad_default_mirror': read('b.install.failed-default.metric.json'),
                        'lupdate_before_qtdeclarative': read('b.lupdate.missing-qml.metric.json'),
                        'old_no_deploy_data': 'without-deploy/measurements.json',
                        'first_offscreen_deployment': 'Missing qoffscreen plugin; diagnostic process terminated, then fixed',
                        'previous_oss_profile': 'Preserved in cache as oss-with-network; superseded by Widgets-only profile'}
    }
    write('measurements.json', data)
    write('downloads.json', read('windows-downloads.inventory.json'))
    write('b-sources.json', read('b.sources.json'))
    write('python-wheels.json', read('python-wheel-inventory.json'))
    write('runtime-license-inputs.json', license_inputs)
    (output / 'python-requirements.txt').write_text((cache / 'b.pip-freeze.txt').read_text('utf-8-sig'), encoding='utf8')
    write('b-oss-filter.json', read('b.oss-filter.json'))
    print('Portable evidence: 18 final deployment selftests PASS; minimal gate 189/0/0; no QML/Quick deployed')


if __name__ == '__main__':
    main()
