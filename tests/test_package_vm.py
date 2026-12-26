"""Package installation and connection handling in the Haiku test VM."""
from contextlib import contextmanager
import http.server
import importlib.util
import io
import json
from contextlib import redirect_stdout
from pathlib import Path
import subprocess
import tempfile
import threading
import unittest

TOOLS = Path(__file__).resolve().parents[1] / 'tools'


class Server(http.server.ThreadingHTTPServer):
    """Answers as Summit's MCP server does, and closes some connections."""
    daemon_threads = True

    def __init__(self, drop=(), drop_calls=False, note=lambda: None):
        super().__init__(('127.0.0.1', 0), Handler)
        self.drop, self.drop_calls, self.note = set(drop), drop_calls, note
        self.connections = 0
        self.methods = []

    def verify_request(self, request, client_address):
        self.connections += 1
        if self.connections in self.drop:
            self.note()
            return False
        return True


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *arguments):
        pass

    def answer(self, status, data=b''):
        self.send_response(status)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        self.answer(405)

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.methods.append(body['method'])
        if body['method'] != 'tools/call':
            self.answer(200, json.dumps({'id': body.get('id'), 'result': {}}).encode())
            return
        if self.server.drop_calls:
            self.close_connection = True
            return
        private = body['params']['arguments']['kind'] == 'private'
        checks = [dict(id=name, name=name, detail='', expected=True, status='protected') for name in REQUIRED]
        result = dict(finished=True, failures=[], checks=checks, settings={'private': private})
        self.answer(200, json.dumps({'id': 2, 'result': {'structuredContent': result}}).encode())


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


REQUIRED = sorted(load(TOOLS / 'privacy-selftest.py', 'selftest').REQUIRED)


class InstallTest(unittest.TestCase):
    def install(self, status, output, refreshed=0):
        test = load(TOOLS / 'haiku-vm/test-extension-handshake.py', 'handshake')
        self.commands = []

        def guest(command, check=False, **options):
            if not command.startswith('pkgman '):
                return
            self.commands.append(command)
            result = subprocess.CompletedProcess(command, status if '-R' in command else refreshed, output)
            if check:
                result.check_returncode()
            return result

        with redirect_stdout(io.StringIO()):
            test.install(guest, {'summit': Path(__file__), 'summit_webkit': Path(__file__)})

    def test_missing_library(self):
        self.install(1, b'problem 1: nothing provides lib:libbrotlicommon>=1.2.1 needed by summit_webkit')
        files = '/Data/summit_webkit.hpkg /Data/summit.hpkg'
        self.assertEqual(self.commands, [f'pkgman install -y -R {files}', f'pkgman install -y {files}'])

    def test_no_refresh_needed(self):
        self.install(0, b'Done')
        self.assertEqual(len(self.commands), 1)
        self.assertIn('-R', self.commands[0])

    def test_other_errors_are_final(self):
        with self.assertRaises(subprocess.CalledProcessError):
            self.install(1, b'No space left on device')
        self.assertEqual(len(self.commands), 1)

    def test_still_missing(self):
        with self.assertRaises(subprocess.CalledProcessError):
            self.install(1, b'nothing provides lib:libmissing', refreshed=1)
        self.assertEqual(len(self.commands), 2)


class PackageTest(unittest.TestCase):
    def run_test(self, running=True, noted=False, **options):
        test = load(TOOLS / 'haiku-vm/test-extension-handshake.py', 'handshake')
        test.time.sleep = lambda seconds: None
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log = root / 'handshake.log'
            log.write_text('Summit MCP: Listening\n')
            (root / 'haiku-vm').mkdir()
            (root / 'privacy-selftest.py').symlink_to(TOOLS / 'privacy-selftest.py')
            # The VM's shell: this machine's, with Summit's log and a ps of our own.
            shell = root / 'haiku-vm/ssh.sh'
            shell.write_text('#!/bin/bash\nps() { echo "' + ('/boot/system/apps/Summit --testing' if running else 'none')
                             + f'"; }}\neval "${{1//\\/Data\\/handshake.log/{str(log).replace("/", chr(92) + "/")}}}"\n')
            shell.chmod(0o755)
            test.HERE = root / 'haiku-vm'
            test.show_state = lambda env: None

            def note():
                if noted:
                    with log.open('a') as out:
                        out.write('Summit MCP: connection lost while waiting: no data (events 0x0, after 3 ms)\n')
            with Server(note=note, **options) as server, tempfile.TemporaryFile() as said:
                threading.Thread(target=server.serve_forever, daemon=True).start()

                @contextmanager
                def forward(env):
                    yield f'http://127.0.0.1:{server.server_port}/mcp', said
                test.mcp_forward = forward
                out = io.StringIO()
                try:
                    with redirect_stdout(out):
                        test.privacy({}, b'token\n')
                    failure = None
                except (SystemExit, test.subprocess.SubprocessError) as error:
                    failure = str(error)
                finally:
                    server.shutdown()
            return failure, out.getvalue(), server

    def test_nothing_lost(self):
        failure, out, server = self.run_test()
        self.assertIsNone(failure)
        self.assertNotIn('no answer', out)
        # One to see that Summit listens, one for each window.
        self.assertEqual(server.connections, 3)

    def test_never_reached_summit(self):
        for drop in [{1}, {2}, {3}, {1, 2, 3, 4, 5}, {2, 3, 4, 5, 6}]:
            failure, out, server = self.run_test(drop=drop)
            self.assertIsNone(failure, drop)
            self.assertEqual(out.count('in a row'), len(drop), out)
            self.assertEqual(server.methods.count('tools/call'), 2)

    def test_too_many(self):
        for first in (1, 2):
            failure, _, _ = self.run_test(drop=range(first, first + 6))
            self.assertIn('6 connections in a row', failure)

    def test_noted_by_summit(self):
        for drop in [{1}, {2}, {3}]:
            failure, _, server = self.run_test(drop=drop, noted=True)
            self.assertIn('connection lost while waiting', failure)
            self.assertEqual(server.connections, max(drop))

    def test_summit_is_gone(self):
        failure, _, _ = self.run_test(drop={1}, running=False)
        self.assertIn('Summit does not run', failure)

    def test_tool_call_is_never_repeated(self):
        failure, _, server = self.run_test(drop_calls=True)
        self.assertIn('exit status 2', failure)
        self.assertEqual(server.methods.count('tools/call'), 1)


if __name__ == '__main__':
    unittest.main()
