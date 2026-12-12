"""T-052: production CLI, imported images, negative capability and schema artifacts."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import scratch
from test_lookup_cli import library_state


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--fixture', type=Path, required=True)
    parser.add_argument('--images', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--noimages', action='store_true')
    args = parser.parse_args()
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    profile = work / 'profile'
    profile.mkdir()
    environment = {k: v for k, v in os.environ.items() if not k.startswith('AM_LOG_')}
    for key in ('HOME', 'USERPROFILE', 'APPDATA', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        environment[key] = str(profile)
    environment['AM_TEST_SCRATCH_PARENT'] = str(work)

    def child(command, code=0):
        p = subprocess.run(command, env=environment, capture_output=True, text=True, encoding='utf8', timeout=180)
        assert p.returncode == code, (command, p.returncode, p.stdout, p.stderr)
        return p

    fixture = json.loads(child([args.fixture.resolve(), work / 'fixture']).stdout)
    library = Path(fixture['library'])
    am = args.am.resolve()
    images = args.images.resolve()

    def command(*items, code=0):
        return child([am, *items, '--json'], code)

    def value(p):
        return json.loads(p.stdout)

    def lookup(name, *options, code=0):
        p = command('lookup', library, images/name, '--work', work/'workspace', *options, code=code)
        return p, [json.loads(line) for line in p.stdout.splitlines()]

    before = value(command('features', 'status', library))
    assert before['images'] == 2 and before['without_features'] == 2, before
    if args.noimages:
        for items in [('features', 'build', library), ('dedup', 'run', library, '--mode', 'deep'),
                      ('lookup', library, images/'reference-0.png', '--mode', 'deep', '--work', work/'workspace')]:
            p = command(*items, code=4)
            assert 'am.features.unsupported_build' in p.stdout, p.stdout
        assert lookup('reference-0.png')[1][-2]['result'] == 'found_exact'
        command('dedup', 'run', library)
        (work/'plain.bin').write_bytes(b'A plain non-image input keeps deep byte matching available.')
        command('lookup', library, work/'plain.bin', '--mode', 'deep', '--work', work/'workspace')
        print('No-image CLI: explicit refusals, fast and non-image deep lookup: PASS')
        return 0

    without = lookup('base.jpg', '--mode', 'deep')[1]
    assert without[-1]['completeness']['images_without_features'] == 2
    assert without[-2]['completeness'] == 'incomplete'
    if os.name == 'nt':
        built = value(command('features', 'build', library))
        assert built['state'] == 'succeeded' and built['result']['with_features'] == 2, built
        assert value(command('features', 'build', library))['result']['decoded'] == 0
    else:
        # Existing production write policy on this WSL filesystem; the helper uses
        # the same service with request-local test capabilities, as T-051 does.
        p = command('features', 'build', library, code=4)
        assert 'read' in (p.stdout+p.stderr).lower(), (p.stdout, p.stderr)
        assert json.loads(child([args.fixture.resolve(), 'build', library]).stdout)['with_features'] == 2
        assert json.loads(child([args.fixture.resolve(), 'build', library]).stdout)['decoded'] == 0
    assert value(command('features', 'status', library))['with_features'] == 2
    command('features', 'build', library, '--all', '--asset', fixture['assets'][0], code=2)
    command('dedup', 'run', library, '--mode', 'deep', '--max-hamming-identical', '15', '--max-hamming-similar', '14', code=2)
    state = library_state(library)
    process, rows = lookup('base.jpg', '--mode', 'deep')
    assert rows[-2]['result'] == 'found_heuristic_only', rows
    assert all(not e['exact'] for row in rows if row['type'] == 'match' for e in row['evidence']), rows
    assert process.stdout == lookup('base.jpg', '--mode', 'deep')[0].stdout
    assert lookup('reference-0.png', '--mode', 'deep')[1][-2]['result'] == 'found_exact'
    assert lookup('reference-1.png', '--mode', 'deep')[1][-2]['result'] == 'not_found'
    cropped=lookup('crop.png','--mode','deep')[1]
    print('Observed crop visual distances:',[e['details']['distance'] for row in cropped if row['type']=='match' for e in row['evidence'] if e['method']=='image_phash'])
    dedup = [json.loads(line) for line in command('dedup', 'run', library, '--mode', 'deep').stdout.splitlines()]
    assert any(e['method'] == 'image_phash' and not e['exact'] for row in dedup if row['type'] == 'pair' for e in row['evidence']), dedup
    assert state == library_state(library)
    assert not (work/'workspace').exists() or list((work/'workspace').iterdir()) == []
    root = Path(__file__).resolve().parents[2]
    for label, records, directory in [('lookup-images', rows+cropped, 'lookup-result-cases'), ('match-images', dedup, 'match-result-cases')]:
        producer = scratch.ArtifactProducer(root/'.cache'/directory, label)
        for number, row in enumerate(records):
            (producer.path/f'{number}.json').write_text(json.dumps(row), encoding='utf8')
    if os.name == 'nt':
        command('dedup', 'review', 'save', library, '--name', 'images', '--mode', 'deep', '--max-hamming-identical', '0', '--max-hamming-similar', '4')
        reviews = [json.loads(line) for line in command('dedup', 'review', 'list', library).stdout.splitlines()]
        assert 'deep' in json.dumps(reviews) and 'similar_max' in json.dumps(reviews), reviews
        resumed = command('dedup', 'review', 'resume', library, '--name', 'images')
        assert json.loads(resumed.stdout.splitlines()[-1])['params']['image']['similar_max'] == 4
    print('Image CLI: build/cache/status, visual heuristics, exact bytes, read-only output and schemas: PASS')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
