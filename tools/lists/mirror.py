#!/usr/bin/env python3
"""Refresh Summit's list mirror. Only --publish can write a release."""
import argparse
import datetime
import hashlib
import json
import pathlib
import subprocess
import tempfile
import time


def run(*command, **options):
    return subprocess.run(command, check=True, **options)


def refresh(check, output, previous):
    catalogue = json.loads(run(check, stdout=subprocess.PIPE).stdout)
    saved = {}
    manifest = previous / 'lists.json'
    if manifest.exists():
        run(check, '--verify', manifest, previous / 'lists.json.minisig')
        saved = {item['name']: item for item in json.loads(manifest.read_bytes())['lists']}
    entries, notes = [], ['Summit runtime lists', '']
    for source in catalogue:
        name = source['name']
        filename = 'list-' + name
        path = output / filename
        old = saved.get(name)
        for url in source['urls']:
            try:
                run('curl', '--fail', '--silent', '--show-error', '--location', '--proto', '=https',
                    '--max-filesize', str(source['limit']), '--max-time', '120', '--output', path, url)
                size = path.stat().st_size
                if size > source['limit'] or (old and size < old['size'] * 0.75):
                    raise ValueError(f'unexpected size {size}')
                run(check, name, path)
                now = int(time.time())
                entries.append(dict(name=name, file=filename, size=size, url=url, fetched=now,
                                    expires=now + 7 * 86400, sha256=hashlib.sha256(path.read_bytes()).hexdigest()))
                break
            except (ValueError, subprocess.CalledProcessError) as exc:
                print(f'{name} from {url} failed ({exc})', flush=True)
                path.unlink(missing_ok=True)
        else:
            if not old:
                raise RuntimeError(f'no usable first copy of {name}')
            # Its old asset stays on the release, with the original expiry.
            entries.append(old)
        notes.append(f"- [{name}]({source['homepage']}) — {source['licence']}")
    issued = int(time.time())
    if saved and issued <= json.loads(manifest.read_bytes())['issued']:
        raise RuntimeError('clock has not advanced since previous manifest')
    (output / 'lists.json').write_text(json.dumps(dict(issued=issued, lists=entries), indent=2) + '\n')
    (output / 'notes.md').write_text('\n'.join(notes) + '\n')


def publish(check, output):
    manifest = output / 'lists.json'
    signature = output / 'lists.json.minisig'
    date = datetime.datetime.now(datetime.timezone.utc).date().isoformat()
    run('minisign', '-S', '-s', '/data2/signing/summit-lists.key', '-m', manifest, '-x', signature,
        '-t', 'summit lists ' + date)
    run(check, '--verify', manifest, signature)
    run('gh', 'release', 'edit', 'lists', '--notes-file', output / 'notes.md')
    for path in sorted(output.glob('list-*')):
        run('gh', 'release', 'upload', 'lists', '--clobber', path)
    for path in (signature, manifest):
        run('gh', 'release', 'upload', 'lists', '--clobber', path)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('check', type=pathlib.Path)
    parser.add_argument('--publish', action='store_true')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        previous = root / 'previous'
        previous.mkdir()
        if args.publish:
            # Require an explicitly provisioned release. Do not mistake a
            # network failure for a first run without a last good manifest.
            assets = json.loads(run('gh', 'release', 'view', 'lists', '--json', 'assets',
                                    stdout=subprocess.PIPE).stdout)['assets']
            if assets:
                run('gh', 'release', 'download', 'lists', '--pattern', 'lists.json*', '--dir', previous)
                if not (previous / 'lists.json').is_file():
                    raise RuntimeError('release is missing its manifest')
        refresh(args.check.resolve(), root, previous)
        if args.publish:
            publish(args.check.resolve(), root)
