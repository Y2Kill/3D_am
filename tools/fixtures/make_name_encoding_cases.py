"""Generate T-048 independent name-encoding fixtures from the S3 corpora.

Expected text is the generator's original Unicode text, never a product guess.
"""
import argparse
import hashlib
import json
import runpy
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]


def corpus():
    sys.path.insert(0, str(ROOT / 'spikes/s3/tools'))
    train = runpy.run_path(str(ROOT / 'spikes/s3/tools/synth_eval.py'))
    hold = runpy.run_path(str(ROOT / 'spikes/s3/tools/holdout.py'))
    rows = []
    for size in (3, 12):
        for lang, enc, index, names in train['archives']():
            rows.append(('train', size, lang, enc, index, names[:size]))
        for index, (lang, enc, names) in enumerate(hold['gen'](size)):
            rows.append(('holdout', size, lang, enc, index, names))
    lines = ['# split/size/language/encoding/index\tencoding\traw hex\texpected UTF-8 hex']
    for split, size, lang, enc, index, names in rows:
        for name in names:
            lines.append(f'{split}/{size}/{lang}/{enc}/{index}\t{enc}\t{name.encode(enc).hex()}\t{name.encode("utf-8").hex()}')
    return '\n'.join(lines) + '\n'


def import_cases():
    groups = [
        ('gbk', ['武僧英雄', '微信图片', '头部', '身体', '左手', '右手', '底座', '支撑', '无支撑', '说明', '模型', '盔甲'], 'gbk', False),
        ('cp850', ['Coração', 'SãoPaulo', 'Smørrebrød', 'Peça', 'Fênix', 'Café'], 'cp850', False),
        ('ambiguous', ['머리', '몸통', '왼팔', '오른팔', '받침대', '서포트', '설명서', '모델', '갑옷', '날개', '용', '엘프'], 'cp949', True),
    ]
    for label, words, cp, ask in groups:
        name = 'sc04-zip-name-' + label
        entries = [{'name': word + '.stl', 'raw_name_hex': (word + '.stl').encode(cp).hex(),
                    'flags': 0, 'content': f'payload {i}'} for i, word in enumerate(words)]
        case = {'format': 'am-import-case', 'version': 1, 'case': name, 'scenarios': ['SC-4'],
                'req': ['SC-4', 'K-6', 'ADR-0041'], 'description': 'T-048: generated ' + label + ' names',
                'source': [{'kind': 'zip', 'path': 'encoded.zip', 'zip': {'entries': entries}}],
                'scan': {'roots': ['encoded.zip']}, 'plan_edits': [],
                'steps': [{'command': 'scan', 'exit_code': 0}, {'command': 'run', 'exit_code': 3 if ask else 0},
                          {'command': 'verify', 'exit_code': 0}]}
        decision = {'basis': 'heuristic', 'exact': False, 'decision': 'ask' if ask else 'auto', 'legacy_count': len(words)}
        if not ask:
            decision['chosen'] = cp
        scan = {'completeness': 'complete', 'candidates': [{'action': 'ask' if ask else 'import',
                 'reason_flags': {'name_encoding_ambiguous' if ask else 'name_encoding_guessed': True}}],
                'archives': {'encoded.zip': {'name_encoding': decision}}}
        assets = []
        if not ask:
            assets.append({'files': [{'size_bytes': str(len(e['content'])),
                                     'sha256': hashlib.sha256(e['content'].encode()).hexdigest()} for e in entries],
                           'entries': {e['name']: {'path_raw': {'encoding_guess': cp + '(heuristic)'},
                                       'result': 'included_renamed', 'rename_reason': 'encoding'} for e in entries},
                           'manifest': {'inputs': [{'objects': [{'name_encoding': cp + '(heuristic)'}]}]}})
        expected = {'format': 'am-expected-import', 'version': 1, 'case': name,
                    'basis': ['T-048 / ADR-0041; generator Unicode text and codec are the oracle'],
                    'steps': {'scan': scan, 'run': {'summary': {'candidates': [{'status': 'deferred' if ask else 'created'}]},
                              'assets': assets}, 'verify': {'corrupt': 0}}}
        yield name, case, expected


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    output = ROOT / 'tests/fixtures/name_encoding/corpus.tsv'
    expected = corpus()
    if args.check:
        if output.read_text(encoding='utf-8') != expected:
            raise SystemExit('FAIL: name encoding corpus differs')
        print('PASS: name encoding corpus is reproducible')
    else:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(expected, encoding='utf-8', newline='\n')
    for name, case, expectation in import_cases():
        directory = ROOT / 'tests/fixtures/import' / name
        for filename, value in [('case.json', case), ('expected.json', expectation)]:
            path = directory / filename
            content = json.dumps(value, ensure_ascii=False, indent=2) + '\n'
            if args.check:
                if path.read_text(encoding='utf-8') != content:
                    raise SystemExit(f'FAIL: generated import case differs: {path}')
            else:
                directory.mkdir(parents=True, exist_ok=True)
                path.write_text(content, encoding='utf-8', newline='\n')
