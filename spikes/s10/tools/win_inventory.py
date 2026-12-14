"""S10 Windows payload, deployment and license-source inventory (no machine paths)."""
import argparse
from email.parser import BytesParser
import hashlib
import json
from pathlib import Path
import re
import sys
import zipfile

sys.dont_write_bytecode = True
PROJECT = Path(__file__).resolve().parents[3]


def sha256(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def write(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n', encoding='utf8')


def text(path):
    data = path.read_bytes()
    return data.decode('utf16' if data.startswith(b'\xff\xfe') else 'utf-8-sig')


def file_record(path):
    return {'path': path.relative_to(PROJECT).as_posix(), 'bytes': path.stat().st_size, 'sha256': sha256(path)}


def mappings(cache, variant):
    result = {}
    log = cache / (variant + '.mapping.log')
    if not log.exists():
        return result
    for source, target in re.findall(r'^"([^"\r\n]+)" "([^"\r\n]+)"\s*$', text(log), re.MULTILINE):
        path = Path(source)
        if not path.is_file():
            continue
        if path.is_relative_to(PROJECT):
            origin = path.relative_to(PROJECT).as_posix()
        elif 'windows kits' in source.lower():
            origin = 'Windows SDK Redist/' + path.name
        elif 'redist' in source.lower():
            origin = 'MSVC redistributable/' + path.name
        else:
            origin = 'Windows system/' + path.name
        result[Path(target).name.lower()] = {'origin': origin, 'source_sha256': sha256(path)}
    return result


def runtime_license(path, owners):
    name = path.name.lower()
    if name in {'dxcompiler.dll', 'dxil.dll', 'd3dcompiler_47.dll'}:
        return 'Windows SDK Redist terms; not established as LGPL/permissive for these SDK binaries'
    if name == 'icuuc.dll':
        return 'Windows OS binary; not the separately distributable ICU library'
    if name == 'vc_redist.x64.exe':
        return 'Microsoft Visual C++ Redistributable terms'
    if name == 'qt6network.dll':
        return 'LGPL-3.0-only selected; includes MPL-2.0 public-suffix data (see SBOM)'
    if name.startswith('qt6') or 'qtbase' in owners or path.parent.name in {
            'generic', 'imageformats', 'networkinformation', 'platforms', 'styles', 'tls'}:
        return 'LGPL-3.0-only selected; bundled third-party notices also apply'
    licenses = {'brotli': 'MIT', 'bzip2': 'bzip2 permissive license',
                'double-conversion': 'BSD-3-Clause', 'freetype': 'FTL selected',
                'libpng': 'Libpng', 'md4c': 'MIT', 'pcre2': 'PCRE2 BSD-style license', 'zlib': 'Zlib'}
    if owners:
        return '; '.join(licenses[owner] for owner in owners)
    return None


def sbom_runtime_packages(data, widgets_only=False):
    # QtBase runtime closure, not the unrelated SDK tools and SQL drivers.
    roots = {'Core', 'Gui', 'Widgets', 'OpenGL', 'OpenGLWidgets', 'Network',
             'QOffscreenIntegrationPlugin', 'QWindowsIntegrationPlugin', 'QICOPlugin',
             'QJpegPlugin', 'QGifPlugin', 'QTuioTouchPlugin', 'QModernWindowsStylePlugin',
             'QNLMNIPlugin', 'QSchannelBackendPlugin', 'QTlsBackendCertOnlyPlugin'}
    if widgets_only:
        roots -= {'Network', 'QTuioTouchPlugin', 'QNLMNIPlugin',
                  'QSchannelBackendPlugin', 'QTlsBackendCertOnlyPlugin'}
    packages = {p['SPDXID']: p for p in data['packages']}
    selected = {p['SPDXID'] for p in data['packages'] if p['name'] in roots}
    while True:
        dependencies = {r['relatedSpdxElement'] for r in data['relationships']
                        if r['spdxElementId'] in selected and r['relationshipType'] == 'DEPENDS_ON'
                        and r['relatedSpdxElement'] in packages}
        if dependencies <= selected:
            break
        selected |= dependencies
    return sorted([{'name': packages[key]['name'], 'license_expression': packages[key].get('licenseConcluded')}
                   for key in selected], key=lambda p: p['name'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run', default='w2')
    args = parser.parse_args()
    if not re.fullmatch(r'[a-zA-Z0-9_-]+', args.run):
        raise ValueError('Invalid run name')
    cache = PROJECT / '.cache/s10' / args.run
    prefix = cache / 'windows-build-a-cold/vcpkg_installed/x64-windows'
    payloads = [file_record(p) for p in sorted((cache / 'windows-downloads').iterdir())
                if p.is_file() and not p.name.endswith('.part')]
    write(cache / 'windows-downloads.inventory.json', {'baseline': '9eec002df1cd109f8f104cd966a763daf9751489', 'files': payloads})
    wheels = []
    for path in sorted((cache / 'python-wheels').glob('*.whl')):
        if not zipfile.is_zipfile(path):
            continue
        with zipfile.ZipFile(path) as archive:
            entries = [n for n in archive.namelist() if n.endswith('.dist-info/METADATA')]
            if len(entries) != 1:
                continue
            meta = BytesParser().parsebytes(archive.read(entries[0]))
            wheels.append({**file_record(path), 'package': meta['Name'], 'version': meta['Version']})
    write(cache / 'python-wheel-inventory.json', {'files': wheels})
    owners = {}
    for manifest in sorted((prefix.parent / 'vcpkg/info').glob('*.list')):
        package = manifest.name.split('_', 1)[0]
        for name in manifest.read_text('utf8').splitlines():
            if name.lower().endswith('.dll') and '/tools/' not in name:
                owners.setdefault(Path(name).name.lower(), set()).add(package)
    notices = {p.parent.name: file_record(p) for p in sorted(prefix.glob('share/*/copyright'))}
    deployments = {}
    for variant in ('a', 'b'):
        sources = mappings(cache, variant)
        for mode in ('default', 'minimal', 'oss'):
            stage = cache / f'windows-deploy-{variant}-{mode}'
            if not stage.exists():
                continue
            files = []
            for path in sorted(stage.rglob('*')):
                if not path.is_file():
                    continue
                row = {'path': path.relative_to(stage).as_posix(), 'bytes': path.stat().st_size, 'sha256': sha256(path)}
                if path.suffix.lower() == '.dll':
                    row['vcpkg_runtime_owners'] = sorted(owners.get(path.name.lower(), [])) if variant == 'a' else []
                    row['source'] = sources.get(path.name.lower(), {})
                license_name = runtime_license(path, row.get('vcpkg_runtime_owners', []))
                if license_name:
                    row['license_audit'] = license_name
                files.append(row)
            deployments[variant + '.' + mode] = {'bytes': sum(f['bytes'] for f in files), 'files': files}
    sboms = []
    for p in sorted((cache / 'qt-b/6.10.2/msvc2022_64/sbom').glob('*.spdx.json')):
        data = json.loads(p.read_text('utf8'))
        modules = {v['name']: v.get('licenseConcluded') for v in data['packages'] if v['name'] in
                   ['Core', 'Gui', 'Widgets', 'OpenGL', 'OpenGLWidgets', 'Network', 'Xml', 'PrintSupport']}
        record = {**file_record(p), 'module_license_expressions': modules}
        if p.name.startswith('qtbase-'):
            record['runtime_dependency_packages'] = sbom_runtime_packages(data)
            record['widgets_only_dependency_packages'] = sbom_runtime_packages(data, widgets_only=True)
        sboms.append(record)
    write(cache / 'windows-license-inputs.json', {'copyright_files': notices, 'qt_b_sboms': sboms, 'deployments': deployments})
    print('vcpkg source/tool payloads:', len(payloads), 'Python wheels:', len(wheels))
    for name, deployment in deployments.items():
        print(name, deployment['bytes'], 'bytes,', len(deployment['files']), 'files')


if __name__ == '__main__':
    main()
