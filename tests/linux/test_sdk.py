#!/usr/bin/env python3
"""Offline checks for the handoff from the Linux builder to hosted runners."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('sdk', ROOT / 'tools/linux/ci-sdk.py')
sdk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sdk)


class LinuxSDK(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.base = Path(folder.name)
        self.builder = self.base / 'builder'
        self.runner = self.base / 'runner'
        for arch in sdk.ARCHES:
            engine = self.builder / 'engine' / arch
            deps = self.builder / 'deps' / arch
            for path in (engine / 'lib/pkgconfig/wpe-webkit-2.0.pc', engine / 'lib/libWPEWebKit-2.0.so.1',
                         engine / 'libexec/wpe-webkit-2.0/WPEWebProcess', deps / 'lib/libsoup-3.0.so',
                         deps / 'lib/libssl.a', deps / '.stamp-icu', deps / 'media/.stamp'):
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(arch)
            (engine / 'libexec/wpe-webkit-2.0/WPEWebProcess').chmod(0o755)
            (engine / 'lib/libWPEWebKit-2.0.so').symlink_to('libWPEWebKit-2.0.so.1')
        (self.builder / 'deps/build-x86_64').mkdir()
        (self.builder / 'unrelated').touch()
        self.name = sdk.sdk_name(sdk.ARCHES)
        self.artifact = dict(name=self.name, id=10, expired=False,
                             workflow_run=dict(id=7, head_branch='main', repository_id=1, head_repository_id=1))
        self.run = dict(path='.github/workflows/linux.yml', event='push', head_branch='main',
                        head_repository=dict(full_name=sdk.REPO))

    def copy_inputs(self, checkout):
        for name in sdk.INPUTS + ('engine/pgo.json',):
            (checkout / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(ROOT / name, checkout / name)
        for directory in ('engine/patches', 'tools/android/cerbero-recipes/libsoup'):
            shutil.copytree(ROOT / directory, checkout / directory)

    def test_inputs(self):
        checkout = self.base / 'checkout'
        self.copy_inputs(checkout)
        with patch.object(sdk, 'ROOT', checkout):
            (checkout / 'linux').mkdir()
            (checkout / 'linux/changed.cpp').touch()
            profiles = checkout / 'engine/pgo.json'
            data = json.loads(profiles.read_text())
            data['windows-x86_64'] = {}
            profiles.write_text(json.dumps(data))
            self.assertEqual(self.name, sdk.sdk_name(sdk.ARCHES))
            self.assertNotEqual(self.name, sdk.sdk_name(('x86_64',)))
            for name in ('tools/linux/build-engine.sh', 'tools/linux/Dockerfile', 'engine/icu.lock.json',
                         'tools/android/cerbero-recipes/libsoup/0099-test.patch'):
                with self.subTest(name=name):
                    path = checkout / name
                    path.write_text('changed')
                    self.assertNotEqual(self.name, sdk.sdk_name(sdk.ARCHES))
                    if (ROOT / name).exists():
                        shutil.copy(ROOT / name, path)
                    else:
                        path.unlink()
            data['linux-arm64'] = {'sha256': 'updated'}
            profiles.write_text(json.dumps(data))
            self.assertNotEqual(self.name, sdk.sdk_name(sdk.ARCHES))
            lock = json.loads((checkout / 'engine/sources.lock.json').read_text())
            (checkout / lock['patch']['path']).write_text('unlocked change')
            with self.assertRaisesRegex(SystemExit, 'patch differs'):
                sdk.sdk_name(sdk.ARCHES)

    def test_trust(self):
        with patch.object(sdk, 'api', return_value=self.run):
            self.assertTrue(sdk.trusted(self.artifact, self.name))
            for change in (dict(expired=True), dict(name='other'), dict(workflow_run=None),
                           dict(workflow_run=dict(self.artifact['workflow_run'], head_repository_id=2))):
                self.assertFalse(sdk.trusted(dict(self.artifact, **change), self.name))
        for change in (dict(event='pull_request'), dict(path='.github/workflows/other.yml'),
                       dict(head_branch='topic'), dict(head_repository={'full_name': 'fork/summit'})):
            with patch.object(sdk, 'api', return_value=dict(self.run, **change)):
                self.assertFalse(sdk.trusted(self.artifact, self.name))
        with patch.object(sdk, 'api', return_value={'artifacts': []}):
            self.assertIsNone(sdk.find(sdk.ARCHES))

    def test_architectures(self):
        single = dict(self.artifact, name=sdk.sdk_name(('x86_64',)))

        def api(path):
            if path == 'runs/7':
                return self.run
            return {'artifacts': [single] if single['name'] in path else []}

        with patch.object(sdk, 'api', side_effect=api):
            self.assertIsNone(sdk.find(sdk.ARCHES))
            self.assertIsNone(sdk.find(('arm64',)))
            self.assertEqual(sdk.find(('x86_64',)), single)
        with patch.object(sdk, 'api', side_effect=[{'artifacts': [self.artifact]}, self.run]):
            self.assertEqual(sdk.find(('arm64',)), self.artifact)

    def test_round_trip(self):
        sdk.pack(self.builder, sdk.ARCHES, self.base / 'sdk.tar')
        with zipfile.ZipFile(self.base / 'archive.zip', 'w', zipfile.ZIP_DEFLATED) as archive:
            archive.write(self.base / 'sdk.tar', 'sdk.tar')
        raw = (self.base / 'archive.zip').read_bytes()

        def download(command, stdout, check):
            self.assertEqual(command[-1], f'repos/{sdk.REPO}/actions/artifacts/10/zip')
            stdout.write(raw)

        with patch.object(sdk, 'api', side_effect=lambda path: self.run if path == 'runs/7' else self.artifact), \
                patch.object(sdk.subprocess, 'run', side_effect=download):
            self.artifact['digest'] = 'sha256:wrong'
            with self.assertRaisesRegex(SystemExit, 'digest'):
                sdk.fetch(self.runner, sdk.ARCHES, 10)
            self.assertFalse((self.runner / 'sdk-id').exists())
            self.artifact['digest'] = 'sha256:' + hashlib.sha256(raw).hexdigest()
            sdk.fetch(self.runner, sdk.ARCHES, 10)
            with self.assertRaisesRegex(SystemExit, 'fresh'):
                sdk.fetch(self.runner, sdk.ARCHES, 10)
        self.assertEqual((self.runner / 'sdk-id').read_text().strip(), self.name)
        self.assertEqual(sorted(p.name for p in self.runner.iterdir()), ['deps', 'engine', 'sdk-id'])
        self.assertFalse((self.runner / 'deps/build-x86_64').exists())
        self.assertTrue((self.runner / 'engine/arm64/lib/libWPEWebKit-2.0.so').is_symlink())
        self.assertTrue((self.runner / 'deps/x86_64/.stamp-icu').exists())
        (self.runner / 'deps/arm64/lib/libssl.a').unlink()
        with self.assertRaisesRegex(SystemExit, 'Incomplete'):
            sdk.check_files(self.runner, sdk.ARCHES)

    def test_engine_cleanup(self):
        # Model containers left under the same user and build directory.
        docker = self.base / 'docker'
        docker.write_text(r'''#!/bin/bash
case "$1" in
    run) printf '%s\n' "$@" ;;
    ps) printf '%s\n' local other-run other-attempt ours ;;
    inspect)
        case "$4" in
            local) echo 'SUMMIT_LINUX_JOBS=4' ;;
            other-run) echo 'SUMMIT_LINUX_CI_ATTEMPT=1123-2' ;;
            other-attempt) echo 'SUMMIT_LINUX_CI_ATTEMPT=123-20' ;;
            ours) echo 'SUMMIT_LINUX_CI_ATTEMPT=123-2' ;;
        esac ;;
    stop) echo "$2" ;;
esac
''')
        docker.chmod(0o755)
        env = dict(os.environ, PATH=f"{self.base}:{os.environ['PATH']}",
                   SUMMIT_LINUX_ROOT=str(self.runner), SUMMIT_BUILD_LOCK='', SUMMIT_LINUX_CI_ATTEMPT='123-2')
        args = subprocess.check_output([ROOT / 'tools/linux/run.sh', 'true'], env=env, text=True).splitlines()
        self.assertIn(('-e', 'SUMMIT_LINUX_CI_ATTEMPT'), zip(args, args[1:]))
        command = [ROOT / 'tools/linux/ci-stop-engine.sh']
        self.assertEqual(subprocess.check_output(command, env=env, text=True), 'ours\n')
        del env['SUMMIT_LINUX_CI_ATTEMPT']
        result = subprocess.run(command, env=env, capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, b'')

    def test_app_only(self):
        # Trace the real driver with stand-ins for the expensive commands.
        repo = self.base / 'repo'
        tools = repo / 'tools/linux'
        tools.mkdir(parents=True)
        for name in ('ci-build.sh', 'ci-sdk.py'):
            shutil.copy(ROOT / 'tools/linux' / name, tools / name)
        self.copy_inputs(repo)
        trace = self.base / 'trace'
        (repo / 'tools/pgo/fetch-profile.py').write_text('print("")')
        for name in ('run.sh', 'build-sync.sh', 'packages-start-test.sh', 'appimage-start-test.sh'):
            script = tools / name
            script.write_text('''#!/bin/bash
echo "${0##*/} $*" >> "$TRACE"
if [[ $1 == tools/linux/package.sh ]]; then touch "$3/$2.deb"; fi
''')
            script.chmod(0o755)
        subprocess.run(['git', 'init', '-q', repo], check=True)
        subprocess.run(['git', '-C', repo, '-c', 'user.name=test', '-c', 'user.email=test@example.org',
                        'commit', '-qm', 'fixture', '--allow-empty'], check=True)
        command = [tools / 'ci-build.sh', '--app-only', self.base / 'out']
        env = dict(os.environ, SUMMIT_LINUX_ROOT=str(self.builder), TRACE=str(trace),
                   SUMMIT_ENGINE_SOURCE=str(self.base / 'source'))
        marker = self.builder / 'sdk-id'
        with patch.object(sdk, 'ROOT', repo):
            marker.write_text(sdk.sdk_name(('x86_64',)))
            dual = sdk.sdk_name(sdk.ARCHES)
        result = subprocess.run(command, env=env, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('No matching Linux SDK', result.stderr)
        self.assertFalse(trace.exists())
        marker.write_text(dual)
        subprocess.run(command, env=env, check=True, capture_output=True)
        calls = trace.read_text()
        for name in ('ci-engine.sh', 'build-engine.sh', 'build-deps.sh'):
            self.assertNotIn(name, calls)
        for name in ('start-test.sh', 'packages-start-test.sh', 'appimage-start-test.sh',
                     'build-app.sh x86_64', 'build-app.sh arm64', 'build-sync.sh arm64', 'appimage.sh arm64'):
            self.assertIn(name, calls)
        self.assertLess(calls.index('prepare-lists.sh'), calls.index('package.sh arm64'))
        trace.unlink()
        subprocess.run([tools / 'ci-build.sh', self.base / 'out', 'arm64'], env=env, check=True, capture_output=True)
        self.assertFalse(marker.exists())
        self.assertEqual(trace.read_text().splitlines()[:5], [
            'run.sh tools/linux/build-deps.sh x86_64',
            'run.sh tools/linux/build-deps.sh arm64',
            'run.sh tools/linux/build-media.sh arm64',
            'run.sh tools/linux/build-engine.sh arm64',
            'run.sh tools/linux/build-app.sh arm64',
        ])


if __name__ == '__main__':
    unittest.main()
