"""Offline checks for the list job. No signing key or network required."""
import hashlib
import json
import pathlib
import subprocess
import tempfile
import unittest
import zipfile
from unittest.mock import patch

import mirror


class MirrorTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = pathlib.Path(temp.name)
        self.previous = self.root / 'previous'
        self.previous.mkdir()
        self.sources = [dict(name='easylist', urls=['https://example.org/list'], limit=128,
                             licence='CC BY-SA 3.0', homepage='https://example.org/')]
        self.body = b'valid filter list'
        self.commands = []
        self.upload_failures = {}
        self.release = dict(apiUrl='https://api.github.com/fixture', isDraft=False, isPrerelease=True)
        self.assets = b''
        for mock in (patch.object(mirror, 'run', self.run_command), patch.object(mirror.time, 'time', return_value=200)):
            mock.start()
            self.addCleanup(mock.stop)

    def run_command(self, *command, **options):
        self.commands.append(command)
        output = b''
        if command == ('checker',):
            output = json.dumps(self.sources).encode()
        elif command[0] == 'curl':
            if command[-1].endswith('unavailable'):
                raise subprocess.CalledProcessError(22, command)
            data = self.component if command[-1].endswith('.crx3') else self.body
            command[command.index('--output') + 1].write_bytes(data)
        elif command[:2] == ('checker', 'crlset'):
            output = b'100\n'
        elif command[:2] == ('checker', 'easylist') and self.body.startswith(b'invalid'):
            raise subprocess.CalledProcessError(1, command)
        elif command[0] == 'checker' and command[1] in ('--verify', '--verify-previous'):
            if command[3].read_text() != 'test':
                raise subprocess.CalledProcessError(1, command)
        elif command[:2] == ('minisign', '-S'):
            command[command.index('-x') + 1].write_text('test')
        elif command[:3] == ('gh', 'release', 'upload') and self.upload_failures.get(command[-1]):
            self.upload_failures[command[-1]] -= 1
            raise subprocess.CalledProcessError(1, command)
        elif command[:3] == ('gh', 'release', 'view'):
            output = json.dumps(self.release).encode()
        elif command[:2] == ('gh', 'api'):
            output = self.assets
        return subprocess.CompletedProcess(command, 0, stdout=output)

    def refresh(self):
        self.keep = mirror.refresh('checker', self.root, self.previous)
        return json.loads((self.root / 'lists.json').read_text())['lists'][0]

    def test_preserve_last_good(self):
        old = dict(name='easylist', file='list-easylist-1234567890123456', size=100, expires=604900, fetched=100)
        (self.previous / 'lists.json').write_text(json.dumps(dict(issued=100, lists=[old])))
        (self.previous / 'lists.json.minisig').write_text('test')
        for body in (b'short', b'invalid' * 15, b'large' * 30, b''):
            self.body = body
            self.assertEqual(self.refresh(), old)
            self.assertEqual(self.keep, {old['file']})
            self.assertFalse(list(self.root.glob('list-*')))
        self.assertEqual(self.commands[1][:2], ('checker', '--verify-previous'))

    def test_previous_requires_valid_signature(self):
        (self.previous / 'lists.json').write_text('{}')
        (self.previous / 'lists.json.minisig').write_text('wrong')
        with self.assertRaises(subprocess.CalledProcessError):
            self.refresh()
        self.assertFalse(any(cmd[0] == 'curl' for cmd in self.commands))

    def test_reject_bad_first_copy(self):
        self.body = b'invalid'
        with self.assertRaises(RuntimeError):
            self.refresh()
        self.assertFalse((self.root / 'lists.json').exists())

    def test_fallback_publisher(self):
        self.sources[0]['urls'].insert(0, 'https://example.org/unavailable')
        self.assertEqual(self.refresh()['url'], 'https://example.org/list')

    def test_unreviewed_is_digest_only(self):
        self.sources[0]['name'] = 'another-list'
        entry = self.refresh()
        self.assertEqual(entry['file'], '')
        self.assertEqual(len(entry['sha256']), 64)
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ['lists.json', 'notes.md', 'previous'])

    def test_publisher_lifetime_can_be_shorter_than_mirror_interval(self):
        self.sources[0]['name'] = 'safe-phishing'
        self.body = b'# Expires: 4 hours\n# Generated: 1970-01-01T00:01:00Z\n'
        entry = self.refresh()
        self.assertEqual(entry['publisherRefresh'], 60 + 4 * 3600)
        self.assertEqual(entry['expires'], 200 + 7 * 86400)
        self.body = b'! Updated: 1969-12-31T12:00:00Z\n! Expires: 12 hours (update frequency)\n'
        with self.assertRaises(RuntimeError):
            self.refresh()

    def test_phishing_pages_are_publisher_only(self):
        self.sources[0]['name'] = 'safe-phishing-urls'
        self.body = b'! Updated: 1970-01-01T00:02:00Z\n! Expires: 12 hours (update frequency)\n||shared.example/SignIn^$all\n'
        entry = self.refresh()
        self.assertEqual(entry['file'], '')
        self.assertEqual(entry['publisherRefresh'], 120 + 12 * 3600)
        for path in self.root.rglob('*'):
            if path.is_file():
                self.assertNotIn(b'shared.example/SignIn', path.read_bytes())

    def component_feed(self, licence=mirror.CRL_LICENSE.read_bytes()):
        self.sources[0].update(name='crlset', limit=2048)
        path = self.root / 'fixture.zip'
        with zipfile.ZipFile(path, 'w') as archive:
            archive.writestr(zipfile.ZipInfo('LICENSE'), licence)
        self.component = path.read_bytes()
        self.body = (f'<gupdate xmlns="http://www.google.com/update2/response"><app status="ok" '
                     f'appid="{mirror.CRL_ID}"><updatecheck status="ok" version="100" '
                     f'size="{len(self.component)}" hash_sha256="{mirror.digest(path)}" '
                     f'codebase="http://www.google.com/dl/release2/chrome_component/a/{mirror.CRL_ID}_100.crx3"/>'
                     f'</app></gupdate>').encode()

    def test_component_published_intact_and_only_over_https(self):
        self.component_feed()
        item = self.refresh()
        self.assertEqual(item['sequence'], 100)
        self.assertEqual(item['sha256'], hashlib.sha256(self.component).hexdigest())
        self.assertEqual((self.root / item['file']).read_bytes(), self.component)
        self.assertTrue(all(cmd[-1].startswith('https://') for cmd in self.commands if cmd[0] == 'curl'))
        self.body = self.body.replace(b'http://www.google.com/dl/', b'https://edgedl.me.gvt1.com/edgedl/')
        self.assertEqual(self.refresh(), item)

    def test_reject_wrong_component_metadata(self):
        self.component_feed()
        valid = self.body
        for bad in (valid.replace(b'www.google.com', b'other.example'), b'<!DOCTYPE foo>' + valid, b'<',
                    valid.replace(mirror.CRL_ID.encode(), b'unknown', 1), valid.replace(b'100"', b'101"'),
                    valid.replace(b'hash_sha256="', b'hash_sha256="0')):
            self.body = bad
            with self.assertRaises(RuntimeError):
                self.refresh()
        self.component_feed(b'changed')
        with self.assertRaises(RuntimeError):
            self.refresh()

    def test_component_rollback_or_conflict_keeps_previous(self):
        self.component_feed()
        old = self.refresh()
        (self.previous / 'lists.json.minisig').write_text('test')
        for sequence in (100, 101):
            old.update(sequence=sequence, sha256='c' * 64, fetched=101)
            (self.previous / 'lists.json').write_text(json.dumps(dict(issued=102, lists=[old])))
            self.assertEqual(self.refresh(), old)

    def test_empty_release_needs_draft(self):
        with self.assertRaises(RuntimeError):
            mirror.previous_release(self.previous)
        self.release['isDraft'] = True
        self.assertEqual(mirror.previous_release(self.previous), {})
        self.assets = b'lists.json\tsha256:abc\n'
        with self.assertRaises(RuntimeError):
            mirror.previous_release(self.previous)

    def prepare(self):
        entry = self.refresh()
        self.assertEqual(entry['expires'], 200 + 7 * 86400)
        self.assertFalse(any(cmd[0] == 'gh' for cmd in self.commands))
        (self.root / 'LIST-LICENCES.txt').write_text('notices')
        mirror.sign('checker', self.root)
        return entry

    def test_publication_order(self):
        entry = self.prepare()
        mirror.publish('checker', self.root, {}, self.keep)
        uploads = [cmd[-1].name for cmd in self.commands if cmd[:3] == ('gh', 'release', 'upload')]
        self.assertEqual(uploads, [entry['file'], 'LIST-LICENCES.txt', 'lists.json.minisig', 'lists.json'])
        self.assertIn('summit lists 1970-01-01', next(cmd for cmd in self.commands if cmd[0] == 'minisign'))

    def test_changed_local_bytes_stop_publication(self):
        entry = self.prepare()
        (self.root / entry['file']).write_bytes(b'changed')
        with self.assertRaises(RuntimeError):
            mirror.publish('checker', self.root, {}, self.keep)
        self.assertFalse(any(cmd[0] == 'gh' for cmd in self.commands))

    @patch.object(mirror.time, 'sleep')
    def test_retry_only_interrupted_manifest_upload(self, sleep):
        self.prepare()
        manifest = self.root / 'lists.json'

        self.upload_failures[manifest] = 1
        mirror.publish('checker', self.root, {}, self.keep)
        uploads = [cmd[-1] for cmd in self.commands if cmd[:3] == ('gh', 'release', 'upload')]
        self.assertEqual(uploads[-3:], [self.root / 'lists.json.minisig', manifest, manifest])
        sleep.assert_called_once()

    @patch.object(mirror.time, 'sleep')
    def test_restore_previous_manifest_on_interrupted_upload(self, sleep):
        self.prepare()
        old = self.previous / 'lists.json'
        signature = self.previous / 'lists.json.minisig'
        old.write_text('previous')
        signature.write_text('test')
        # Exhaust retries on the new manifest, then interrupt rollback once.
        manifest = self.root / 'lists.json'
        self.upload_failures = {manifest: 3, signature: 1}
        with self.assertRaises(subprocess.CalledProcessError) as error:
            mirror.publish('checker', self.root, {}, self.keep)
        self.assertEqual(error.exception.cmd[-1], manifest)
        uploads = [cmd[-1] for cmd in self.commands if cmd[:3] == ('gh', 'release', 'upload')]
        self.assertEqual(uploads[-6:], [manifest, manifest, manifest, signature, signature, old])

    def test_keep_live_and_previous_assets_only(self):
        entry = self.prepare()
        old, older = 'list-easylist-1234567890123456', 'list-easylist-9876543210123456'
        assets = {entry['file']: 'sha256:' + entry['sha256'], old: 'x', older: 'y', 'other': 'z'}
        mirror.publish('checker', self.root, assets, {old})
        deleted = [cmd[4] for cmd in self.commands if cmd[:3] == ('gh', 'release', 'delete-asset')]
        self.assertEqual(deleted, [older])
        self.assertFalse(any(self.root / entry['file'] in cmd for cmd in self.commands))


if __name__ == '__main__':
    # Keep simulated publisher failures out of live Actions annotations.
    unittest.main(buffer=True)
