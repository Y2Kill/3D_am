"""S10: inventory downloaded payloads and deployed DLL owners, without machine paths."""
import hashlib
import json
from pathlib import Path
import sys

sys.dont_write_bytecode = True
PROJECT = Path(__file__).resolve().parents[3]
CACHE = PROJECT / '.cache/s10'
PREFIX = CACHE / 'windows-build-a-cold/vcpkg_installed/x64-windows'


def sha256(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def write(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n', encoding='utf8')


def main():
    downloads = []
    for path in sorted((CACHE / 'windows-downloads').iterdir()):
        if path.is_file() and not path.name.endswith('.part'):
            downloads.append({'path': path.relative_to(PROJECT).as_posix(),
                              'bytes': path.stat().st_size, 'sha256': sha256(path)})
    write(CACHE / 'windows-downloads.inventory.json', {
        'baseline': '9eec002df1cd109f8f104cd966a763daf9751489',
        'note': 'Original archive/tool filenames identify versions; vcpkg also validates its pinned upstream hashes.',
        'files': downloads})
    owners = {}
    info = PREFIX.parent / 'vcpkg/info'
    for manifest in sorted(info.glob('*.list')):
        package = manifest.name.split('_', 1)[0]
        for name in manifest.read_text('utf8').splitlines():
            if not name.lower().endswith('.dll'):
                continue
            if not any(part in name for part in ('/bin/', '/Qt6/plugins/', '/plugins/')) or '/tools/' in name:
                continue
            owners.setdefault(Path(name).name.lower(), set()).add(package)
    licenses = {}
    for copyright_file in sorted(PREFIX.glob('share/*/copyright')):
        licenses[copyright_file.parent.name] = {
            'path': copyright_file.relative_to(PROJECT).as_posix(),
            'sha256': sha256(copyright_file)}
    deployments = {}
    for mode in ('default', 'minimal'):
        stage = CACHE / ('windows-deploy-a-' + mode)
        if not stage.exists():
            continue
        files = []
        for path in sorted(stage.rglob('*')):
            if path.is_file():
                files.append({'path': path.relative_to(stage).as_posix(), 'bytes': path.stat().st_size,
                              'sha256': sha256(path),
                              'vcpkg_runtime_owners': sorted(owners.get(path.name.lower(), []))})
        deployments[mode] = {'files': files, 'bytes': sum(f['bytes'] for f in files)}
    build = CACHE / 'windows-build-a-cold'
    build_runtime = []
    runtime_paths = list(build.glob('*.dll'))
    runtime_paths += [PREFIX / 'Qt6/plugins/platforms' / name for name in ('qwindows.dll', 'qoffscreen.dll')]
    for path in sorted(runtime_paths):
        if path.is_file():
            build_runtime.append({'source': path.relative_to(PROJECT).as_posix(), 'bytes': path.stat().st_size,
                                  'sha256': sha256(path),
                                  'vcpkg_runtime_owners': sorted(owners.get(path.name.lower(), []))})
    write(CACHE / 'windows-license-inputs.json', {
        'copyright_files': licenses, 'deployments': deployments,
        'build_tree_runtime': {
            'note': 'SDK-backed selftest inputs; not a windeployqt output or a portable deployment.',
            'files': build_runtime}})
    print('Downloaded payloads:', len(downloads))
    for mode, deployment in deployments.items():
        print('Deployment:', mode, deployment['bytes'], 'bytes,', len(deployment['files']), 'files')


if __name__ == '__main__':
    main()
