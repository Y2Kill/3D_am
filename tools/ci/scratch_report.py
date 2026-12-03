"""Read-only scratch inventory from tests/CMakeLists.txt; never removes files."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import stat
import sys

PROJECT = Path(__file__).absolute().parents[2]
REPARSE_POINT = getattr(stat, 'FILE_ATTRIBUTE_REPARSE_POINT', 0x400)
# These registered test scripts allocate their roots internally, not in CMake.
SCRIPT_ROOTS = ('.cache/small-volume-driver-tests', '.cache/small-volume-script-tests',
                '.cache/import-corpus-self', '.cache/t035/selftest', '.cache/t037/skip-selftest')


def roots(project):
    text = (project / 'tests/CMakeLists.txt').read_text('utf8')
    paths = set()
    for suffix in re.findall(r'\$\{PROJECT_SOURCE_DIR\}/(\.cache/[^\s";)]+)', text):
        values = [suffix.replace('${CMAKE_SYSTEM_NAME}', name) for name in ('Windows', 'Linux')]
        for value in values:
            if '${' in value:
                raise ValueError('Unexpanded scratch root: ' + value)
            if value != '.cache/pylib':
                paths.add(value)
    presets = json.loads((project / 'CMakePresets.json').read_text('utf8'))
    for preset in presets['configurePresets']:
        if preset.get('hidden'):
            continue
        name = preset['name']
        # Only configured builds can contain work from the binary-dir arguments.
        if not (project / 'build' / name / 'CMakeCache.txt').exists():
            continue
        for suffix in re.findall(r'\$\{CMAKE_BINARY_DIR\}/([^\s";)]+)', text):
            paths.add(f'build/{name}/{suffix}')
    paths.update(SCRIPT_ROOTS)
    return sorted(paths)


def inventory(project, names):
    rows = []
    boundaries = {project / name for name in names}
    for name in names:
        row = dict(root=name, directories=0, files=0, bytes=0, links=0, errors=[], unreadable=[])
        root = project / name
        try:
            info = root.lstat()
        except FileNotFoundError:
            row['exists'] = False
            rows.append(row)
            continue
        except OSError as error:
            row['errors'].append(str(error))
            if isinstance(error, PermissionError):
                row['unreadable'].append(name)
            rows.append(row)
            continue
        row['exists'] = True
        pending = [(root, info)]
        while pending:
            path, info = pending.pop()
            # Each declared root is a shared container, not one test's scratch.
            # Its contents have their own row rather than being counted twice.
            if path != root and path in boundaries:
                continue
            try:
                if stat.S_ISLNK(info.st_mode) or getattr(info, 'st_file_attributes', 0) & REPARSE_POINT:
                    row['links'] += 1
                elif stat.S_ISDIR(info.st_mode):
                    children = []
                    with os.scandir(path) as entries:
                        for entry in entries:
                            try:
                                # Windows directory enumeration already has this
                                # metadata; avoid reopening every historical file.
                                children.append((Path(entry.path), entry.stat(follow_symlinks=False)))
                            except OSError as error:
                                row['errors'].append(str(error))
                                if isinstance(error, PermissionError):
                                    row['unreadable'].append(Path(entry.path).relative_to(project).as_posix())
                    row['directories'] += path != root
                    pending.extend(children)
                else:
                    row['files'] += 1
                    row['bytes'] += info.st_size
            except OSError as error:
                row['errors'].append(str(error))
                if isinstance(error, PermissionError):
                    row['unreadable'].append(path.relative_to(project).as_posix())
        rows.append(row)
    return dict(format='am-test-scratch-report', version=1, roots=rows,
                totals={key: sum(r[key] for r in rows) for key in ('directories', 'files', 'bytes', 'links')})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', type=Path, default=PROJECT)
    parser.add_argument('--json', action='store_true')
    parser.add_argument('--compare', type=Path, help='Report positive growth against an earlier JSON report')
    args = parser.parse_args()
    project = args.project.absolute()
    report = inventory(project, roots(project))
    growth = []
    if args.compare:
        before = {r['root']: r for r in json.loads(args.compare.read_text('utf8'))['roots']}
        for row in report['roots']:
            old = before.get(row['root'], {})
            delta = {key: row[key] - old.get(key, 0) for key in ('directories', 'files', 'bytes')}
            new_unreadable = sorted(set(row['unreadable']) - set(old.get('unreadable', [])))
            if any(value > 0 for value in delta.values()) or new_unreadable:
                growth.append(dict(root=row['root'], **delta, new_unreadable=new_unreadable))
        report['unreadable_changed'] = any(
            sorted(row['unreadable']) != sorted(before.get(row['root'], {}).get('unreadable', []))
            for row in report['roots'])
        report['growth'] = growth
    if args.json:
        print(json.dumps(report, ensure_ascii=True, indent=2))
    else:
        print('Root                                             Directories       Files   Logical bytes   Links')
        for row in report['roots']:
            print(f'{row["root"]:<48} {row["directories"]:>10} {row["files"]:>11} {row["bytes"]:>15} {row["links"]:>7}')
            for error in row['errors']:
                print('  ERROR: ' + error)
        print('TOTAL ' + json.dumps(report['totals'], sort_keys=True))
        unreadable = sorted(path for row in report['roots'] for path in row['unreadable'])
        print('\u043d\u0435\u0434\u043e\u0441\u0442\u0443\u043f\u043d\u043e \u0434\u043b\u044f \u0447\u0442\u0435\u043d\u0438\u044f: ' + str(len(unreadable)))
        for path in unreadable:
            print('  ' + path)
        for row in growth:
            print('GROWTH ' + json.dumps(row, sort_keys=True))
    if any(row['errors'] for row in report['roots']):
        return 2
    return 1 if growth or report.get('unreadable_changed') else 0


if __name__ == '__main__':
    raise SystemExit(main())
