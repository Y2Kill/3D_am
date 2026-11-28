"""Reject unapproved CTest JUnit skips, without treating skipped tests as passes."""
import argparse
import fnmatch
import json
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


def check(job, reports, allowed, emit=print):
    if not isinstance(allowed, list):
        raise ValueError('Allowed skips must be a list')
    for row in allowed:
        if (not isinstance(row, dict) or set(row) != {'job', 'test', 'reason'} or
                any(not isinstance(row[k], str) or not row[k].strip() for k in row)):
            raise ValueError('Each allowed skip requires nonempty job, test and reason')
    rules = [r for r in allowed if r['job'] == job]
    matched = set()
    unexpected = []
    count = 0
    for report in reports:
        root = ET.parse(report).getroot()
        if root.tag not in ('testsuite', 'testsuites'):
            raise ValueError(f'{report}: expected a JUnit testsuite')
        tests = list(root.iter('testcase'))
        if not tests:
            raise ValueError(f'{report}: no testcases')
        for test in tests:
            name = test.get('name')
            if not name:
                raise ValueError(f'{report}: unnamed testcase')
            if test.get('status') not in ('notrun', 'disabled') and test.find('skipped') is None:
                continue
            count += 1
            found = [i for i, r in enumerate(rules) if fnmatch.fnmatchcase(name, r['test'])]
            if found:
                matched.update(found)
                emit(f'Allowed skip {job}/{name}: {rules[found[0]]["reason"]}')
            else:
                reason = '\n'.join(node.get('message', '') + ' ' + ''.join(node.itertext()) for node in test
                                   if node.tag in ('skipped', 'system-out', 'system-err'))
                unexpected.append(name)
                emit(f'::error::Unexpected skip {job}/{name}: {reason.strip()}')
    for i, rule in enumerate(rules):
        if i not in matched:
            emit(f'::warning::Allowed skip no longer observed {job}/{rule["test"]}: {rule["reason"]}')
    emit(f'Skip check {job}: {count} skipped; {len(unexpected)} unexpected')
    return 1 if unexpected else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--job', required=True)
    parser.add_argument('--junit', type=Path, nargs='+', required=True)
    parser.add_argument('--allowed', type=Path, default=Path('tests/ci_allowed_skips.json'))
    args = parser.parse_args()
    try:
        return check(args.job, args.junit, json.loads(args.allowed.read_text('utf8')))
    except (OSError, ValueError, ET.ParseError) as error:
        print(f'::error::Skip check failed: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
