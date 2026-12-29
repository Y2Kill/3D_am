"""Owned test workspaces: remove on success, retain failures, never follow links."""
from __future__ import annotations

import os
import functools
from pathlib import Path
import stat
import sys
import uuid

PROJECT = Path(__file__).absolute().parents[2]
REPARSE_POINT = getattr(stat, 'FILE_ATTRIBUTE_REPARSE_POINT', 0x400)
DIRECTORY = getattr(stat, 'FILE_ATTRIBUTE_DIRECTORY', 0x10)
_runners = []
_runner_artifacts = []


def is_link(info):
    return stat.S_ISLNK(info.st_mode) or bool(getattr(info, 'st_file_attributes', 0) & REPARSE_POINT)


def checked_path(path):
    """Validate lexically; resolving a link would authorize deleting its target."""
    path = Path(os.path.abspath(path))
    bases = [PROJECT / '.cache', PROJECT / 'build']
    base = next((p for p in bases if path != p and path.is_relative_to(p)), None)
    if base is None:
        raise ValueError(f'Scratch path is outside project work roots: {path}')
    parent = path.parent
    while parent != PROJECT:
        try:
            info = parent.lstat()
        except FileNotFoundError:
            pass
        else:
            if is_link(info):
                raise ValueError(f'Scratch ancestor is a link or reparse point: {parent}')
        parent = parent.parent
    return path


def _remove(path):
    try:
        info = path.lstat()
    except FileNotFoundError:
        return
    if is_link(info):
        # On Windows junctions/directory links are removed as directory entries.
        if os.name == 'nt' and getattr(info, 'st_file_attributes', 0) & DIRECTORY:
            path.rmdir()
        else:
            path.unlink()
        return
    if stat.S_ISDIR(info.st_mode):
        os.chmod(path, stat.S_IMODE(info.st_mode) | stat.S_IRWXU)
        with os.scandir(path) as entries:
            children = [Path(entry.path) for entry in entries]
        for child in children:
            _remove(child)
        path.rmdir()
    else:
        os.chmod(path, stat.S_IMODE(info.st_mode) | stat.S_IWUSR)
        path.unlink()


def cleanup(path, success):
    path = Path(os.path.abspath(path))
    if not success:
        print(f'Retained test scratch: {path}', file=sys.stderr, flush=True)
        return False
    try:
        _remove(checked_path(path))
        return True
    except (OSError, ValueError) as error:
        # Cleanup diagnostics must not change the test's verdict.
        print(f'Scratch cleanup failed: {path}: {error}', file=sys.stderr, flush=True)
        return False


def missing_parents(path):
    # Common root containers are not owned by one test. Keep them even empty:
    # another process may be about to create its own unique child there.
    return []


def remove_empty_parents(parents):
    for path in parents:
        try:
            path.rmdir()  # Never recursive: another process may now own children.
        except OSError:
            pass


def test_failed(test):
    outcome = getattr(test, '_outcome', None)
    result = getattr(outcome, 'result', None)
    if result is None:
        return not bool(getattr(outcome, 'success', False))
    for attribute in ('failures', 'errors'):
        for case, _ in getattr(result, attribute, ()):
            if case is test or getattr(case, 'test_case', None) is test:
                return True
    # A skipped test does not require a forensic workspace.
    return False


def track(test, path):
    """Call immediately after allocating an owned path, before fallible setUp."""
    path = checked_path(path)
    parents = missing_parents(path)
    def finish():
        if cleanup(path, not test_failed(test)):
            remove_empty_parents(parents)
    test.addCleanup(finish)
    return path


def fresh(test, root, prefix=''):
    path = Path(root).absolute() / (prefix + str(uuid.uuid4()))
    track(test, path)
    path.mkdir(parents=True)
    return path


def own(path):
    """Register one runner's unique path before creating it."""
    path = checked_path(path)
    if not _runners:
        raise RuntimeError('A scratch runner must own this path')
    _runners[-1].append((path, missing_parents(path)))
    return path


def runner(function):
    @functools.wraps(function)
    def run(*args, **kwargs):
        owned = []
        _runners.append(owned)
        artifacts = []
        _runner_artifacts.append(artifacts)
        success = False
        try:
            result = function(*args, **kwargs)
            success = result is None or result in (0, 77)
            return result
        except SystemExit as error:
            success = error.code is None or error.code in (0, 77)
            raise
        finally:
            _runners.pop()
            _runner_artifacts.pop()
            for artifact in artifacts:
                artifact.finish(success)
            for path, parents in reversed(owned):
                if cleanup(path, success):
                    remove_empty_parents(parents)
    return run


class Workspace:
    """Standalone runner: call succeed only after every assertion/oracle passed."""
    def __init__(self, root, prefix=''):
        self.path = checked_path(Path(root).absolute() / (prefix + str(uuid.uuid4())))
        self.success = False
        self.parents = missing_parents(self.path)
        self.path.mkdir(parents=True)

    def __enter__(self):
        return self

    def succeed(self):
        self.success = True

    def __exit__(self, kind, error, traceback):
        if cleanup(self.path, self.success and kind is None):
            remove_empty_parents(self.parents)
        return False


def sparse_file(path, size):
    """NTFS needs FSCTL_SET_SPARSE before truncate; use ordinary truncate otherwise."""
    with Path(path).open('wb') as output:
        if os.name == 'nt':
            import ctypes
            import msvcrt
            from ctypes import wintypes
            ioctl = ctypes.WinDLL('kernel32', use_last_error=True).DeviceIoControl
            ioctl.argtypes = [wintypes.HANDLE, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD,
                              ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
            ioctl.restype = wintypes.BOOL
            returned = wintypes.DWORD()
            ioctl(msvcrt.get_osfhandle(output.fileno()), 0x900C4, None, 0, None, 0,
                  ctypes.byref(returned), None)  # FSCTL_SET_SPARSE
        output.truncate(size)


def _windows_processes():
    import ctypes
    from ctypes import wintypes
    class Entry(ctypes.Structure):
        _fields_ = [('size', wintypes.DWORD), ('usage', wintypes.DWORD), ('pid', wintypes.DWORD),
                    ('heap', ctypes.c_size_t), ('module', wintypes.DWORD), ('threads', wintypes.DWORD),
                    ('parent', wintypes.DWORD), ('priority', wintypes.LONG), ('flags', wintypes.DWORD),
                    ('name', wintypes.WCHAR * 260)]
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    kernel.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel.Process32FirstW.argtypes = kernel.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(Entry)]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.CreateToolhelp32Snapshot(2, 0)
    if handle == ctypes.c_void_p(-1).value:
        return {}
    result = {}
    try:
        entry = Entry()
        entry.size = ctypes.sizeof(entry)
        good = kernel.Process32FirstW(handle, ctypes.byref(entry))
        while good:
            result[entry.pid] = (entry.parent, entry.name.lower())
            good = kernel.Process32NextW(handle, ctypes.byref(entry))
    finally:
        kernel.CloseHandle(handle)
    return result


def process_birth(pid):
    if os.name == 'nt':
        import ctypes
        from ctypes import wintypes
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel.OpenProcess.restype = wintypes.HANDLE
        kernel.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
        kernel.GetProcessTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        handle = kernel.OpenProcess(0x1000, False, pid)
        if not handle:
            return 'dead' if ctypes.get_last_error() == 87 else 'unknown'
        try:
            code = wintypes.DWORD()
            if not kernel.GetExitCodeProcess(handle, ctypes.byref(code)) or code.value != 259:
                return 'dead'
            values = [wintypes.FILETIME() for _ in range(4)]
            if not kernel.GetProcessTimes(handle, *(ctypes.byref(v) for v in values)):
                return 'unknown'
            return str((values[0].dwHighDateTime << 32) | values[0].dwLowDateTime)
        finally:
            kernel.CloseHandle(handle)
    try:
        fields = Path(f'/proc/{pid}/stat').read_text().rsplit(')', 1)[1].split()
        boot = Path('/proc/sys/kernel/random/boot_id').read_text().strip()
        return boot + ':' + fields[19]
    except (OSError, IndexError):
        return 'unknown' if Path(f'/proc/{pid}').exists() else 'dead'


def alive(owner):
    actual = process_birth(owner[0])
    return actual != 'dead' and (actual == 'unknown' or owner[1] == 'unknown' or actual == owner[1])


def run_owner():
    override = os.environ.get('AM_TEST_SCRATCH_OWNER', '').split()
    if len(override) == 2:
        return int(override[0]), override[1]
    pid = os.getpid()
    if os.name == 'nt':
        processes = _windows_processes()
        for _ in range(64):
            parent, name = processes.get(pid, (0, ''))
            if name == 'ctest.exe':
                return pid, process_birth(pid)
            if not parent or parent == pid:
                break
            pid = parent
    else:
        for _ in range(64):
            try:
                text = Path(f'/proc/{pid}/stat').read_text()
                name = text.split('(', 1)[1].rsplit(')', 1)[0]
                if name == 'ctest':
                    return pid, process_birth(pid)
                parent = int(text.rsplit(')', 1)[1].split()[1])
                if parent <= 1 or parent == pid:
                    break
                pid = parent
            except (OSError, ValueError, IndexError):
                break
    return os.getpid(), process_birth(os.getpid())


def artifact_key(producer):
    value = 14695981039346656037
    for byte in (('Windows' if os.name == 'nt' else 'Linux') + ':' + producer).encode('utf8'):
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return f'artifact-{value:016x}-'


def artifact_info(path):
    try:
        if is_link(path.lstat()) or not path.is_dir():
            return None
        marker = path / '.t047-artifact'
        if is_link(marker.lstat()):
            return None
        fields = marker.read_text('utf8').splitlines()
        if len(fields) != 7 or fields[0] != 'am-test-artifact-v1':
            return None
        return dict(platform=fields[1], producer=fields[2], owner=(int(fields[3]), fields[4]),
                    state=fields[5], created_base=fields[6] == '1')
    except (OSError, ValueError):
        return None


def artifact_state(path, info, state):
    fields = ['am-test-artifact-v1', info['platform'], info['producer'], str(info['owner'][0]),
              info['owner'][1], state, '1' if info['created_base'] else '0']
    (path / '.t047-artifact').write_text('\n'.join(fields) + '\n', 'utf8', newline='\n')
    info['state'] = state


def claim_artifact(path):
    try:
        claim = os.open(path / '.t047-consuming', os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        os.close(claim)
        return True
    except FileExistsError:
        return False


class ArtifactProducer:
    def __init__(self, root, producer):
        # Only a runner publishes artifacts as ready on success; without one the
        # artifact would silently stay "failed" and leak every run (T-045, T-057).
        if not _runner_artifacts:
            raise RuntimeError(f'ArtifactProducer {producer!r} must be created inside a scratch.runner function')
        root = checked_path(root)
        if os.path.lexists(root) and is_link(root.lstat()):
            raise ValueError(f'Artifact root is a link or reparse point: {root}')
        created = not root.exists()
        root.mkdir(parents=True, exist_ok=True)
        prefix = artifact_key(producer)
        platform = 'Windows' if os.name == 'nt' else 'Linux'
        for previous in root.glob(prefix + '*'):
            info = artifact_info(previous)
            if (info and info['platform'] == platform and info['producer'] == producer
                    and info['state'] in ('ready', 'checked') and not alive(info['owner'])):
                try:
                    if claim_artifact(previous):
                        cleanup(previous, True)
                        (previous / '.t047-consuming').unlink(missing_ok=True)
                except OSError as error:
                    print(f'Scratch cleanup failed: {previous}: {error}', file=sys.stderr, flush=True)
        self.path = root / (prefix + str(uuid.uuid4()))
        self.path.mkdir()
        self.info = dict(platform=platform, producer=producer, owner=run_owner(), created_base=created)
        self.finished = False
        _runner_artifacts[-1].append(self)
        artifact_state(self.path, self.info, 'preparing')

    def finish(self, success):
        try:
            artifact_state(self.path, self.info, 'ready' if success else 'failed')
        finally:
            self.finished = True
            if not success:
                cleanup(self.path, False)



class ArtifactConsumer:
    """Consume explicitly handed-off data, never another live run's data."""
    def __init__(self):
        self.claimed = []

    def ready(self, root, producer=None):
        root = checked_path(root)
        if os.path.lexists(root) and is_link(root.lstat()):
            raise ValueError(f'Artifact root is a link or reparse point: {root}')
        if not root.exists():
            return []
        owner = run_owner()
        platform = 'Windows' if os.name == 'nt' else 'Linux'
        result = []
        for path in sorted(root.glob('artifact-*')):
            info = artifact_info(path)
            if info and info['owner'] == owner and info['state'] == 'preparing':
                raise ValueError(f'Producer did not publish complete verification data: {path}')
            if (not info or info['platform'] != platform or info['state'] != 'ready'
                    or (producer is not None and info['producer'] != producer)
                    or (info['owner'] != owner and alive(info['owner']))):
                continue
            # Consumers and producers use the same exclusive claim. A producer
            # cannot prune a dead run's data while its consumer is checking it.
            if not claim_artifact(path):
                continue
            artifact_state(path, info, 'consuming')
            self.claimed.append((path, info))
            result.append(path)
        return result

    def finish(self, success):
        for path, info in self.claimed:
            if success:
                try:
                    artifact_state(path, info, 'checked')
                    (path / '.t047-consuming').unlink(missing_ok=True)
                except OSError as error:
                    print(f'Scratch cleanup marker failed: {path}: {error}', file=sys.stderr, flush=True)
                cleanup(path, True)
            else:
                try:
                    artifact_state(path, info, 'failed')
                except OSError as error:
                    print(f'Scratch failure marker failed: {path}: {error}', file=sys.stderr, flush=True)
                cleanup(path, False)
        self.claimed.clear()
