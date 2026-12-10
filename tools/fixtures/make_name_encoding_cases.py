"""Generate T-048 independent name-encoding fixtures from the S3 corpora.

Expected text is the generator's original Unicode text, never a product guess.
"""
import argparse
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
