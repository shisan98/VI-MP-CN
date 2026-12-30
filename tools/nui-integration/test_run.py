import json
from pathlib import Path
import queue
import socket
import struct
import tempfile
import threading
import time
import unittest

import run


class ProtocolTests(unittest.TestCase):
    def test_truncated_field(self):
        with self.assertRaisesRegex(ValueError, 'truncated field'):
            run.unpack(b'\x01\x02\x00\x00\x00a')

    def test_invalid_length(self):
        reader, writer = socket.socketpair()
        with reader, writer:
            writer.sendall(b'\xff' * 4)
            with self.assertRaisesRegex(ValueError, 'invalid helper frame size'):
                run.receive(reader, time.monotonic() + 2)

    def test_input_head_is_an_aligned_u32_and_wraps(self):
        import ctypes

        words = (ctypes.c_uint32 * 2)(0, 7)
        address = ctypes.addressof(words)
        run.publish_input_head(address, 0x100000002)
        self.assertEqual(list(words), [2, 7])
        with self.assertRaisesRegex(ValueError, 'unaligned'):
            run.publish_input_head(address + 1, 4)

    def test_synthetic_input_events_match_ring_abi(self):
        events = [struct.unpack('<BBHIii', item) for item in run.input_events(run.MOVE + run.CLICK + run.TEXT, 170, 27)]
        self.assertEqual(events, [(4, 0, 0, 0, 170, 27), (5, 0, 256, 0, 170, 27),
                                  (6, 0, 0, 0, 170, 27), (3, 0, 0, 241, 170, 27)])

    def test_expect_repeats_until_a_frame_arrives(self):
        game, browser = socket.socketpair()
        repeated = []

        def repeat():
            repeated.append(1)
            if len(repeated) == 3:
                browser.sendall(run.pack(run.FROM_CALL, run.RESOURCE, 'input-hover', '{"token":"t"}', '7'))

        with game, browser:
            got = run.Protocol(game, timeout=3).expect(run.FROM_CALL, 'input-hover', repeat=repeat)
        self.assertEqual((got, len(repeated)), (({'token': 't'}, '7'), 3))

    def test_surface_names_of_both_backends(self):
        rest = ['640', '480', 'frame', 'input', 'event']
        for name in ('Local\\vimp-nui-surface-7-1', 'Local\\vimp-nui-cef-surface-7-2'):
            self.assertEqual(run.surface_size([name] + rest), (640, 480))
        for bad in (['Local\\other-7-1'] + rest, ['Local\\vimp-nui-cef-surface-7-2', '8'] + rest[1:], rest):
            with self.assertRaises(ValueError):
                run.surface_size(bad)

    def test_native_profile_requires_backend_and_events(self):
        class ProfileProtocol:
            def __init__(self):
                self.sent = []

            def send(self, *args):
                self.sent.append(args)

            def expect_profile_log(self, prefix):
                return prefix

        def event(name, phase, **details):
            return {'name': name, 'cat': 'vimp.nui.host', 'ph': phase, 'pid': 1, 'tid': 1,
                    'ts': 100, **details}

        trace = {
            'traceEvents': [
                {'name': 'process_name', 'ph': 'M', 'pid': 1, 'tid': 1,
                 'args': {'name': 'VI:MP NUI host (CEF)'}},
                event('root ready', 'i', s='t'),
                event('callback round trip', 'X', dur=5),
                event('surface ready', 'i', s='t'),
                event('input batch', 'C', args={'events': 4}),
                event('events omitted', 'C', args={'events': 0}),
            ],
            'displayTimeUnit': 'ms',
        }
        protocol = ProfileProtocol()
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            trace_file = directory / 'nui-synthetic.json'
            trace_file.write_text(json.dumps(trace), encoding='utf-8')
            report = run.finish_trace(protocol, time.monotonic(), directory, 'CEF', True, True)
            self.assertEqual(protocol.sent, [(run.TO_PROFILE,)])
            self.assertEqual(report['events']['input batch'], 1)
            with self.assertRaisesRegex(ValueError, 'unexpected backend'):
                run.finish_trace(protocol, time.monotonic() - 14, directory, 'WebView2', False, False)
            self.assertEqual(protocol.sent, [(run.TO_PROFILE,)])
            trace['traceEvents'].pop(-2)
            trace_file.write_text(json.dumps(trace), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'input batch'):
                run.finish_trace(protocol, time.monotonic() - 14, directory, 'CEF', True, True)

    def test_workflow_against_mock_peer(self):
        game, browser = socket.socketpair()
        peer_errors = queue.Queue()

        def logic():
            deadline = time.monotonic() + 3
            read = lambda: run.receive(browser, deadline)
            browser.sendall(run.pack(run.FROM_HELLO))
            for phase, resource in (('first', run.RESOURCE), ('peer', run.PEER_RESOURCE), ('reload', run.RESOURCE)):
                if phase == 'reload':
                    self.assertEqual(read(), (run.TO_DROP, [run.PEER_RESOURCE.encode()]))
                    self.assertEqual(read(), (run.TO_DROP, [run.RESOURCE.encode()]))
                for filename in ('witness.html', 'witness.js', 'asset.txt'):
                    kind, [res, path, body] = read()
                    self.assertEqual((kind, res, path), (run.TO_FILE, resource.encode(), filename.encode()))
                    self.assertTrue(body)
                self.assertEqual(read(), (run.TO_PAGE, [resource.encode(), b'witness.html']))
                # Fragment the frame across sends, as a real TCP stream can do.
                payload = run.pack(run.FROM_CALL, resource, 'ready', run.replace_json({'resource': resource}), '1')
                browser.sendall(payload[:3])
                browser.sendall(payload[3:])
                self.assertEqual(read(), (run.TO_REPLY, [b'1', b'{"ok":true}']))
                kind, [res, body] = read()
                self.assertEqual((kind, res), (run.TO_MESSAGE, resource.encode()))
                m = json.loads(body)
                self.assertEqual((m['kind'], m['phase']), ('vimp-integration', phase))
                witness = {'token': m['token'], 'phase': phase}
                browser.sendall(run.pack(run.FROM_CALL, resource, 'probe',
                                         run.replace_json({**witness, 'status': 200, 'range': 206}), '2'))
                kind, [req, body] = read()
                self.assertEqual((kind, req, json.loads(body)), (run.TO_REPLY, b'2', witness))
                browser.sendall(run.pack(run.FROM_CALL, resource, 'ack', run.replace_json(witness), '3'))
                self.assertEqual(read(), (run.TO_REPLY, [b'3', b'{"ok":true}']))

        def peer():
            with browser:
                try:
                    logic()
                except BaseException as error:
                    peer_errors.put(error)

        thread = threading.Thread(target=peer)
        thread.start()
        try:
            with game:
                run.exercise(run.Protocol(game, timeout=3))
        finally:
            thread.join(timeout=4)
            self.assertFalse(thread.is_alive(), 'mock peer did not finish')
            if not peer_errors.empty():
                raise peer_errors.get_nowait()


if __name__ == '__main__':
    unittest.main()
