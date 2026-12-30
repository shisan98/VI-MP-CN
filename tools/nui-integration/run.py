#!/usr/bin/env python3
"""Exercise the Windows NUI helper's actual game IPC, with no game installation."""
import argparse
import platform
import contextlib
import ctypes
from ctypes import wintypes
import itertools
import json
import os
from pathlib import Path
import queue
import runpy
import secrets
import select
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

RESOURCE = 'vimp-nui-integration'
PEER_RESOURCE = RESOURCE + '-peer'
ASSET = b'VI:MP synthetic asset'
LOCAL = '127.0.0.1'
MAX_FRAME = 1024 * 1024  # The witness only uses small, synthetic frames.
TO_FILE, TO_PAGE, TO_DROP, TO_MESSAGE, TO_FOCUS, TO_REPLY = 1, 2, 3, 4, 5, 6
FROM_CALL, FROM_HELLO, FROM_LOG, FROM_SURFACE, TO_PROFILE = 10, 11, 13, 15, 17
HEADER_SIZE = 4096


def pack(kind, *fields):
    encoded = [field.encode() if isinstance(field, str) else field for field in fields]
    inner = bytes([kind]) + b''.join(struct.pack('<I', len(field)) + field for field in encoded)
    if len(inner) > MAX_FRAME:
        raise ValueError('test frame too large')
    return struct.pack('<I', len(inner)) + inner


def unpack(inner):
    if not inner:
        raise ValueError('empty test frame')
    fields = []
    offset = 1
    while offset < len(inner):
        if offset + 4 > len(inner):
            raise ValueError('truncated field length')
        size = struct.unpack_from('<I', inner, offset)[0]
        offset += 4
        if offset + size > len(inner):
            raise ValueError('truncated field value')
        fields.append(inner[offset:offset + size])
        offset += size
    return inner[0], fields


def take(sock, count, deadline):
    data = bytearray()
    while len(data) < count:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError('timed out waiting on the helper socket')
        sock.settimeout(remaining)
        chunk = sock.recv(count - len(data))
        if not chunk:
            raise EOFError('helper closed the IPC socket')
        data.extend(chunk)
    return data


def receive(sock, deadline):
    size = struct.unpack('<I', take(sock, 4, deadline))[0]
    if not 0 < size <= MAX_FRAME:
        raise ValueError(f'invalid helper frame size: {size}')
    return unpack(take(sock, size, deadline))


def replace_json(args):
    return json.dumps(args, separators=(',', ':'))


class Protocol:
    def __init__(self, sock, timeout):
        self.sock = sock
        self.timeout = timeout
        self.logs = []
        self.surfaces = []

    def send(self, kind, *fields):
        self.sock.settimeout(self.timeout)
        self.sock.sendall(pack(kind, *fields))

    def frame(self, deadline):
        kind, raw = receive(self.sock, deadline)
        fields = [part.decode('utf-8') for part in raw]
        if kind == FROM_LOG:
            self.logs.append(fields)
            del self.logs[:-32]
        if kind == FROM_SURFACE:
            self.surfaces.append(fields)
            del self.surfaces[:-16]
        return kind, fields

    def expect_profile_log(self, prefix):
        for fields in reversed(self.logs):
            if len(fields) >= 2 and fields[0] == 'profile':
                if fields[1].startswith(prefix):
                    return fields[1]
                if 'not written' in fields[1].lower():
                    raise RuntimeError(fields[1])
        deadline = time.monotonic() + self.timeout
        while True:
            try:
                kind, fields = self.frame(deadline)
            except (TimeoutError, EOFError) as exc:
                raise RuntimeError(f'waiting for profile log {prefix!r}: {exc}') from exc
            if kind == FROM_LOG and len(fields) >= 2 and fields[0] == 'profile':
                message = fields[1]
                if message.startswith(prefix):
                    return message
                if 'not written' in message.lower():
                    raise RuntimeError(message)
            elif kind == FROM_CALL:
                raise ValueError(f'unexpected callback while waiting for profile: {fields[:2]}')

    def expect(self, wanted, callback=None, resource=RESOURCE, repeat=None):
        """Wait for a frame, calling `repeat` now and every 100 ms until one arrives."""
        deadline = time.monotonic() + self.timeout
        while True:
            try:
                while repeat and time.monotonic() < deadline:
                    repeat()
                    if select.select([self.sock], [], [], .1)[0]:
                        break
                kind, fields = self.frame(deadline)
            except (TimeoutError, EOFError) as exc:
                raise RuntimeError(f'waiting for frame {wanted}/{callback}: {exc}') from exc
            if kind != wanted:
                if kind == FROM_CALL:
                    raise ValueError(f'unexpected callback while waiting for frame {wanted}: {fields[:2]}')
                continue
            if callback is None:
                return fields
            if len(fields) != 4 or fields[0] != resource:
                raise ValueError('wrong callback envelope')
            name, data, request_id = fields[1:]
            body = json.loads(data)
            if not isinstance(body, dict) or not request_id.isascii() or not request_id.isdigit():
                raise ValueError('invalid callback body or ID')
            if name == 'error':
                self.send(TO_REPLY, request_id, '{}')
                raise ValueError(f'browser witness failed: {body}')
            if name != callback:
                raise ValueError(f'expected callback {callback}, got {name}')
            return body, request_id

    def reply(self, request_id, data):
        self.send(TO_REPLY, request_id, replace_json(data))


def exercise(protocol, test_input=False, profile=False):
    protocol.expect(FROM_HELLO)
    profile_started = None
    if profile:
        protocol.send(TO_PROFILE)
        profile_started = time.monotonic()
        protocol.expect_profile_log('Recording native NUI timings')
    here = Path(__file__).resolve().parent
    token = secrets.token_hex(16)
    tokens = {'first': token, 'peer': secrets.token_hex(16), 'reload': token}
    for phase, resource in (('first', RESOURCE), ('peer', PEER_RESOURCE), ('reload', RESOURCE)):
        if phase == 'reload':
            protocol.send(TO_DROP, PEER_RESOURCE)
            protocol.send(TO_DROP, RESOURCE)
        for filename in ('witness.html', 'witness.js'):
            protocol.send(TO_FILE, resource, filename, (here / filename).read_bytes())
        protocol.send(TO_FILE, resource, 'asset.txt', ASSET)
        protocol.send(TO_PAGE, resource, 'witness.html')
        ready, request_id = protocol.expect(FROM_CALL, 'ready', resource)
        if ready != {'resource': resource}:
            raise ValueError('wrong browser ready witness')
        protocol.reply(request_id, {'ok': True})
        phase_token = tokens[phase]
        protocol.send(TO_MESSAGE, resource,
                      replace_json({'kind': 'vimp-integration', 'token': phase_token, 'phase': phase}))
        probe, request_id = protocol.expect(FROM_CALL, 'probe', resource)
        if probe != {'token': phase_token, 'phase': phase, 'status': 200, 'range': 206}:
            raise ValueError(f'wrong browser probe for {phase}: {probe}')
        protocol.reply(request_id, {'token': phase_token, 'phase': phase})
        ack, request_id = protocol.expect(FROM_CALL, 'ack', resource)
        if ack != {'token': phase_token, 'phase': phase}:
            raise ValueError('wrong game callback reply witness')
        protocol.reply(request_id, {'ok': True})
    if test_input:
        protocol.send(TO_FOCUS, RESOURCE, '1', '1', '0')
        protocol.send(TO_MESSAGE, RESOURCE,
                      replace_json({'kind': 'vimp-integration', 'token': token, 'phase': 'input'}))
        ready, request_id = protocol.expect(FROM_CALL, 'input-ready')
        x, y = ready.get('x'), ready.get('y')
        if ready.get('token') != token or any(type(v) is not int or not 1 <= v <= 1024 for v in (x, y)):
            raise ValueError('wrong synthetic input target')
        protocol.reply(request_id, {'ok': True})
        descriptor = protocol.surfaces[-1] if protocol.surfaces else protocol.expect(FROM_SURFACE)
        exercise_input(protocol, descriptor, token, x, y)
        protocol.send(TO_FOCUS, RESOURCE, '0', '0', '0')
    return profile_started


def finish_trace(protocol, profile_started, profile_dir, backend, needs_surface, needs_input):
    # If close to the host's 15 s automatic stop, wait for completion instead of
    # risking that a toggle crosses the deadline and starts a second recording.
    if time.monotonic() - profile_started < 12:
        protocol.send(TO_PROFILE)
    protocol.expect_profile_log('Native NUI trace saved')
    paths = list(profile_dir.glob('nui-*.json'))
    if len(paths) != 1 or paths[0].is_symlink():
        raise ValueError('expected exactly one native trace in the isolated profile')
    require = ['root ready', 'callback round trip']
    if needs_surface:
        require.append('surface ready')
    if needs_input:
        require.append('input batch')
    checker = Path(__file__).resolve().parents[1] / 'nui-profile' / 'check_host_trace.py'
    check_trace = runpy.run_path(str(checker))['check_trace']
    return check_trace(paths[0], backend, require)


# (kind, modifiers, value): a mouse move, left down and up, and one WM_CHAR-shaped UTF-16 code unit.
MOVE, CLICK, TEXT = ((4, 0, 0),), ((5, 1 << 8, 0), (6, 0, 0)), ((3, 0, ord('ñ')),)


def input_events(events, x, y):
    return [struct.pack('<BBHIii', k, 0, mods, a, x, y) for k, mods, a in events]


def exercise_input(protocol, descriptor, token, x, y):
    """Move, click and type as a person would: each step once the page has seen the one before.

    Chromium routes the mouse to a page's process by the last picture it drew, and keys by the focus the click moves
    there. Both arrive a little later, so a burst of the three can lose the click or the character on a slow machine.
    """
    places = itertools.cycle((x, x + 1))  # the same place twice is no move
    expect_input(protocol, 'input-hover', {'token': token},
                 lambda: synthetic_input(descriptor, MOVE, next(places), y))
    synthetic_input(descriptor, CLICK, x, y)
    expect_input(protocol, 'input-click', {'token': token, 'clicks': 1, 'focused': True})
    synthetic_input(descriptor, TEXT, x, y)
    expect_input(protocol, 'input-ack', {'token': token, 'clicks': 1, 'text': 'ñ'})


def expect_input(protocol, name, wanted, repeat=None):
    got, request_id = protocol.expect(FROM_CALL, name, repeat=repeat)
    if got != wanted:
        raise ValueError(f'wrong {name} witness: {got}')
    protocol.reply(request_id, {'ok': True})


def publish_input_head(address, head):
    # The private harness is the only writer. Use a naturally aligned
    # 32-bit store, after all event bytes, on Windows x64 where stores
    # are ordered. InterlockedExchange is an intrinsic, not an export
    # of kernel32.dll on the Windows x64 Actions runner.
    if address % ctypes.alignment(ctypes.c_uint32):
        raise ValueError('unaligned synthetic input head')
    ctypes.c_uint32.from_address(address).value = head & 0xffffffff


def synthetic_input(fields, events, x, y):
    if platform.machine().upper() not in ('AMD64', 'X86_64') or ctypes.sizeof(ctypes.c_void_p) != 8:
        raise ValueError('synthetic input ring publication requires Windows x64')
    if len(fields) != 6:
        raise ValueError('wrong input descriptor')
    _, width, height, _, name, event_name = fields
    if not (x < int(width) and y < int(height)) or not name.startswith('Local\\vimp-nui-input-') or \
            not event_name.startswith('Local\\vimp-nui-input-event-'):
        raise ValueError('unexpected synthetic input target')
    mapping = win_kernel()
    mapping.OpenEventW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
    mapping.OpenEventW.restype = wintypes.HANDLE
    mapping.SetEvent.argtypes = [wintypes.HANDLE]
    event = mapping.OpenEventW(2, False, event_name)
    if not event:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        with shared_section(mapping, name, 6) as base:  # FILE_MAP_WRITE | FILE_MAP_READ
            magic, version, capacity = struct.unpack('<III', ctypes.string_at(base, 12))
            if magic != 0x4E494E56 or version != 1 or not 8 <= capacity <= 8192 or capacity & (capacity - 1):
                raise ValueError('wrong shared input ring header')
            head = struct.unpack('<I', ctypes.string_at(base + 64, 4))[0]
            tail = struct.unpack('<I', ctypes.string_at(base + 128, 4))[0]
            events = input_events(events, x, y)
            if (head - tail) % (1 << 32) > capacity - len(events):
                raise ValueError('synthetic input ring is full')
            for index, payload in enumerate(events):
                offset = 256 + ((head + index) & (capacity - 1)) * 16
                ctypes.memmove(base + offset, payload, len(payload))
            publish_input_head(base + 64, head + len(events))
            if not mapping.SetEvent(event):
                raise ctypes.WinError(ctypes.get_last_error())
    finally:
        mapping.CloseHandle(event)


@contextlib.contextmanager
def test_window(timeout):
    """Create a real Win32 HWND and pump its messages without touching any other window."""
    user = ctypes.WinDLL('user32', use_last_error=True)
    create = user.CreateWindowExW
    create.restype = wintypes.HWND
    create.argtypes = [wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.DWORD,
                       ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.HWND,
                       wintypes.HMENU, wintypes.HINSTANCE, wintypes.LPVOID]
    user.DestroyWindow.argtypes = [wintypes.HWND]
    user.PeekMessageW.argtypes = [ctypes.POINTER(wintypes.MSG), wintypes.HWND, wintypes.UINT,
                                 wintypes.UINT, wintypes.UINT]
    user.TranslateMessage.argtypes = [ctypes.POINTER(wintypes.MSG)]
    user.DispatchMessageW.argtypes = [ctypes.POINTER(wintypes.MSG)]
    user.DispatchMessageW.restype = wintypes.LPARAM
    result = queue.Queue(maxsize=1)
    stopped = threading.Event()

    def pump():
        hwnd = create(0, 'STATIC', 'VI:MP NUI synthetic target', 0x10CF0000, 40, 40, 640, 480,
                      None, None, None, None)
        if not hwnd:
            result.put(ctypes.WinError(ctypes.get_last_error()))
            return
        result.put(hwnd)
        try:
            msg = wintypes.MSG()
            while not stopped.wait(.005):
                while user.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
                    user.TranslateMessage(ctypes.byref(msg))
                    user.DispatchMessageW(ctypes.byref(msg))
        finally:
            user.DestroyWindow(hwnd)

    thread = threading.Thread(target=pump, daemon=True)
    thread.start()
    try:
        answer = result.get(timeout=timeout)
        if isinstance(answer, OSError):
            raise answer
        yield answer
    finally:
        stopped.set()
        thread.join(timeout=2)


def win_kernel():
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.OpenFileMappingW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
    kernel.OpenFileMappingW.restype = wintypes.HANDLE
    kernel.MapViewOfFile.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD,
                                    wintypes.DWORD, ctypes.c_size_t]
    kernel.MapViewOfFile.restype = ctypes.c_void_p
    kernel.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    return kernel


@contextlib.contextmanager
def shared_section(kernel, name, access, size=0):
    handle = kernel.OpenFileMappingW(access, False, name)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        base = kernel.MapViewOfFile(handle, access, 0, 0, size)
        if not base:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            yield base
        finally:
            kernel.UnmapViewOfFile(base)
    finally:
        kernel.CloseHandle(handle)


def surface_size(fields):
    """The picture's size, from an announcement of either backend (nui_surface.rs, nui.rs)."""
    if len(fields) != 6:
        raise ValueError('wrong surface descriptor')
    section, width, height = fields[0], int(fields[1]), int(fields[2])
    if not section.startswith(('Local\\vimp-nui-surface-', 'Local\\vimp-nui-cef-surface-')) or \
            not (32 <= width <= 4096 and 32 <= height <= 4096):
        raise ValueError(f'unexpected surface name or size: {section} {width}x{height}')
    return width, height


def stable_swatch(base, width, height):
    data = ctypes.string_at(base, 32)
    magic, version, w, h, stride, middle, published, _ = struct.unpack('<8I', data)
    if (magic, version, w, h, stride) != (0x49554E56, 1, width, height, width * 4):
        raise ValueError('wrong shared surface header')
    slot = middle & 3
    if not (published and middle & 4 and slot < 3):
        return None
    # As a non-consuming test reader, only accept a stable publication on both sides of the read.
    bgra = ctypes.string_at(base + HEADER_SIZE + slot * width * height * 4 + 16 * stride + 16 * 4, 4)
    confirm = ctypes.string_at(base + 20, 12)
    if data[20:32] == confirm and all(abs(a - b) <= 3 for a, b in zip(bgra, (163, 91, 49, 255))):
        return list(bgra)
    return None


def paint_witness(protocol):
    kernel = win_kernel()
    deadline = time.monotonic() + protocol.timeout
    if not protocol.surfaces:
        protocol.expect(FROM_SURFACE)
    while time.monotonic() < deadline:
        # A new size is a new section: the first one (1280x720) is left as soon as the window's size is known.
        seen = protocol.surfaces[-1]
        width, height = surface_size(seen)
        try:
            with shared_section(kernel, seen[0], 4, HEADER_SIZE + 3 * width * height * 4) as base:  # FILE_MAP_READ
                while time.monotonic() < deadline and protocol.surfaces[-1] is seen:
                    bgra = stable_swatch(base, width, height)
                    if bgra:
                        return [width, height, bgra]
                    if select.select([protocol.sock], [], [], .02)[0]:
                        protocol.frame(deadline)
        except FileNotFoundError:  # already replaced: its announcement is on the way
            protocol.frame(deadline)
    raise RuntimeError('no stable paint containing the synthetic swatch')


def connect(listener, process, timeout):
    deadline = time.monotonic() + timeout
    listener.settimeout(.25)
    while time.monotonic() < deadline:
        try:
            sock, peer = listener.accept()
        except TimeoutError:
            if process.poll() is not None:
                raise RuntimeError(f'helper exited before connecting: {process.returncode}')
            continue
        if peer[0] != LOCAL:
            sock.close()
            continue
        return sock
    raise RuntimeError('helper did not connect to the loopback listener')


class Job:
    """Own the helper and its children, including CEF/WebView process cleanup on failure."""
    def __init__(self):
        kernel = win_kernel()
        kernel.CreateJobObjectW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR]
        kernel.CreateJobObjectW.restype = wintypes.HANDLE
        kernel.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
        kernel.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
        kernel.QueryInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p,
                                                     wintypes.DWORD, ctypes.c_void_p]
        kernel.TerminateJobObject.argtypes = [wintypes.HANDLE, wintypes.UINT]
        self.kernel = kernel
        self.handle = kernel.CreateJobObjectW(None, None)
        if not self.handle:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            class Basic(ctypes.Structure):
                _fields_ = [('process_time', ctypes.c_longlong), ('job_time', ctypes.c_longlong),
                            ('flags', wintypes.DWORD), ('min_ws', ctypes.c_size_t), ('max_ws', ctypes.c_size_t),
                            ('active', wintypes.DWORD), ('affinity', ctypes.c_size_t),
                            ('priority', wintypes.DWORD), ('scheduling', wintypes.DWORD)]

            class Extended(ctypes.Structure):
                _fields_ = [('basic', Basic), ('io', ctypes.c_uint64 * 6), ('memory', ctypes.c_size_t * 4)]

            limit = Extended()
            limit.basic.flags = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            if not kernel.SetInformationJobObject(self.handle, 9, ctypes.byref(limit), ctypes.sizeof(limit)):
                raise ctypes.WinError(ctypes.get_last_error())
        except BaseException:
            kernel.CloseHandle(self.handle)
            raise

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.kernel.CloseHandle(self.handle)

    def assign(self, process):
        # The child starts before assignment; do not run test steps unless assignment succeeded.
        if not self.kernel.AssignProcessToJobObject(self.handle, int(process._handle)):
            raise ctypes.WinError(ctypes.get_last_error())

    def drain(self, timeout):
        class Accounting(ctypes.Structure):
            _fields_ = [('times', ctypes.c_longlong * 4), ('faults', wintypes.DWORD),
                        ('total_processes', wintypes.DWORD), ('active_processes', wintypes.DWORD),
                        ('terminated_processes', wintypes.DWORD)]

        end = time.monotonic() + timeout
        while time.monotonic() < end:
            usage = Accounting()
            if not self.kernel.QueryInformationJobObject(self.handle, 1, ctypes.byref(usage), ctypes.sizeof(usage), None):
                raise ctypes.WinError(ctypes.get_last_error())
            if not usage.active_processes:
                return usage.total_processes
            time.sleep(.05)
        raise RuntimeError('helper left active processes in its Windows job')


def run(args):
    host = args.host.resolve(strict=True)
    if not host.is_file() or host.suffix.lower() != '.exe':
        raise ValueError('--host must name a local Windows executable')
    with tempfile.TemporaryDirectory(prefix='vimp-nui-ipc-', ignore_cleanup_errors=True) as directory, test_window(args.timeout) as hwnd:
        with socket.socket() as listener, tempfile.TemporaryFile() as output, Job() as job:
            listener.bind((LOCAL, 0))
            listener.listen(1)
            env = dict(os.environ)
            for key in ('WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS', 'WEBVIEW2_USER_DATA_FOLDER',
                        'VIMP_NUI_DEVTOOLS', 'VIMP_NUI_DEVTOOLS_PORT'):
                env.pop(key, None)
            env['LOCALAPPDATA'] = directory
            command = [str(host)] + (['nui'] if args.mode == 'nui' else [])
            command += ['--port', str(listener.getsockname()[1]), '--hwnd', str(hwnd), '--pid', str(os.getpid())]
            if args.surface:
                command.append('--surface')
            command.extend(args.arg or [])
            process = subprocess.Popen(command, cwd=host.parent, env=env, stdout=output, stderr=output)
            protocol = None
            try:
                job.assign(process)
                with connect(listener, process, args.timeout) as sock:
                    protocol = Protocol(sock, args.timeout)
                    profile_started = exercise(protocol, args.input, args.profile)
                    paint = paint_witness(protocol) if args.surface else None
                    trace = (finish_trace(protocol, profile_started, Path(directory) / 'ViMP' / 'nui-traces',
                                          args.profile_backend, args.surface, args.input) if args.profile else None)
                    protocol.send(TO_DROP, RESOURCE)
                    sock.shutdown(socket.SHUT_WR)
                if process.wait(timeout=args.timeout) != 0:
                    raise RuntimeError(f'helper did not shut down cleanly: exit {process.returncode}')
                process_count = job.drain(min(args.timeout, 8))
            except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired):
                if protocol:
                    for entry in protocol.logs:
                        print('helper log:', ' '.join(entry), file=sys.stderr)
                output.seek(0, os.SEEK_END)
                output.seek(max(0, output.tell() - 4096))
                sys.stderr.write(output.read().decode('utf-8', errors='replace'))
                raise
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=5)
            print(replace_json({'helper': host.name, 'checks': ['ready', 'message', 'callback', 'asset_200_206',
                                                                'storage_after_resource_reload', 'separate_resource_storage', 'clean_shutdown'],
                                'surface_paint': paint, 'input_ring': True if args.input else None, 'job_process_count': process_count, 'native_profile': trace}))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', required=True, type=Path, help='Path to the built Windows NUI helper')
    parser.add_argument('--mode', choices=('nui', 'direct'), default='nui',
                        help='Prepend the launcher nui subcommand, or invoke a dedicated host directly')
    parser.add_argument('--arg', action='append', help='Extra launcher argument (e.g. --arg=--example)')
    parser.add_argument('--surface', action='store_true', help='Require shared BGRA paint with the synthetic swatch')
    parser.add_argument('--input', action='store_true', help='With --surface, require a synthetic click and UTF-16 character')
    parser.add_argument('--profile', action='store_true', help='Require a bounded native NUI trace')
    parser.add_argument('--profile-backend', default='CEF', choices=('CEF', 'WebView2'), help='Required native trace backend')
    parser.add_argument('--timeout', type=float, default=20, help='Seconds per stage (default 20)')
    args = parser.parse_args()
    if sys.platform != 'win32':
        parser.error('a Windows desktop session is required to run the real helper')
    if args.input and not args.surface:
        parser.error('--input requires --surface')
    if not 1 <= args.timeout <= 120:
        parser.error('--timeout must be between 1 and 120 seconds')
    try:
        run(args)
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as exc:
        parser.exit(1, f'NUI helper integration failed: {exc}\n')


if __name__ == '__main__':
    main()
