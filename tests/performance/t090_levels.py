"""T-090. Compare file-backed writer throughput and check reference ZIP bytes."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

WORK = Path(__file__).resolve().parents[2] / '.cache/t090'


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def levels(size):
    with tempfile.TemporaryDirectory(dir=WORK, prefix='levels-') as tmp:
        root = Path(tmp)
        source = WORK / 'inputs' / str(size) / 'A'
        env = dict(os.environ, TMP=tmp, TEMP=tmp, HOME=tmp, LOCALAPPDATA=tmp, APPDATA=tmp)
        result = subprocess.check_output([WORK / 'Release/bin/t090_writer.exe', source, root, '3'],
                                         cwd=root, env=env, text=True)
        measurements = []
        for line in result.splitlines():
            level, length, seconds = line.split()
            measurements.append(dict(level=int(level), bytes=int(length), seconds=float(seconds)))
        reference, = (root / 'assets').rglob('*.zip')
        digest = sha(reference)
        assert digest == sha(root / 'level6.zip')
        assert len(measurements) == 9
        return dict(mib=size, zip_sha256=digest, levels=measurements,
                    inputs={p.name: sha(p) for p in sorted(source.iterdir())})


if __name__ == '__main__':
    for mib in (256, 1024, 4096):
        path = WORK / f'levels-{mib}.json'
        if not path.exists():
            print('start', mib, flush=True)
            data = levels(mib)
            path.write_text(json.dumps(data), encoding='utf8')
            print(mib, data['zip_sha256'], flush=True)
