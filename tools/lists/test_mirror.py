"""Offline checks for the list job. No signing key or network required."""
import json
import pathlib
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import mirror


class MirrorTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = pathlib.Path(temp.name)
        self.previous = self.root / 'previous'
        self.previous.mkdir()
        self.sources = [dict(name='example', urls=['https://example.org/list'], limit=128,
                             licence='MIT', homepage='https://example.org/')]
        self.body = b'valid filter list'
        self.commands = []

    def run_command(self, *command, **options):
        self.commands.append(command)
        if command == ('checker',):
            return subprocess.CompletedProcess(command, 0, stdout=json.dumps(self.sources))
        if command[0] == 'curl':
            command[-2].write_bytes(self.body)
        elif command[:2] == ('checker', 'example') and self.body.startswith(b'invalid'):
            raise subprocess.CalledProcessError(1, command)
        elif command[:2] == ('checker', '--verify'):
            self.assertTrue(command[3].is_file())
        elif command[:2] == ('minisign', '-S'):
            command[command.index('-x') + 1].write_text('test')
        return subprocess.CompletedProcess(command, 0)

    def refresh(self):
        with patch.object(mirror, 'run', self.run_command), patch.object(mirror.time, 'time', return_value=200):
            mirror.refresh('checker', self.root, self.previous)
        return json.loads((self.root / 'lists.json').read_text())['lists'][0]

    def test_preserve_last_good(self):
        old = dict(name='example', size=100, expires=604900, fetched=100)
        (self.previous / 'lists.json').write_text(json.dumps(dict(issued=100, lists=[old])))
        (self.previous / 'lists.json.minisig').write_text('test')
        for body in (b'short', b'invalid' * 15, b'large' * 30):
            self.body = body
            self.assertEqual(self.refresh(), old)
            self.assertFalse((self.root / 'list-example').exists())
        self.assertEqual(self.commands[1][:2], ('checker', '--verify'))

    def test_reject_bad_first_copy(self):
        self.body = b'invalid'
        with self.assertRaises(RuntimeError):
            self.refresh()
        self.assertFalse((self.root / 'lists.json').exists())

    def test_publication_order(self):
        entry = self.refresh()
        self.assertEqual(entry['expires'], 200 + 7 * 86400)
        self.assertFalse(any(cmd[0] == 'gh' for cmd in self.commands))
        with patch.object(mirror, 'run', self.run_command):
            mirror.publish('checker', self.root)
        uploads = [cmd[-1].name for cmd in self.commands if cmd[:3] == ('gh', 'release', 'upload')]
        self.assertEqual(uploads, ['list-example', 'lists.json.minisig', 'lists.json'])


if __name__ == '__main__':
    unittest.main()
