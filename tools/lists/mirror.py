#!/usr/bin/env python3
"""Refresh Summit's runtime lists. Only --publish signs or writes a release."""
import argparse
import datetime
import hashlib
import json
import os
import pathlib
import re
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET
import zipfile

import licences


def run(*command, **options):
    return subprocess.run(command, check=True, **options)


def download(url, path, limit):
    # Do not pass the workflow token to curl or to the list parser.
    run('curl', '--disable', '--fail', '--silent', '--show-error', '--location',
        '--proto', '=https', '--proto-redir', '=https', '--max-redirs', '5',
        '--connect-timeout', '15', '--max-time', '120', '--max-filesize', str(limit),
        '--output', path, '--', url)
    size = path.stat().st_size
    if not 0 < size <= limit:
        raise ValueError(f'unexpected size {size}')
    return size


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


CRL_ID = 'hfnkpimlhhgieaddgfemjhofmfblmnib'
CRL_LICENSE = pathlib.Path(__file__).with_name('crlset-LICENSE.txt')


def download_crlset(url, path, limit):
    # The component service responds with an XML update, not the list.
    # Restrict the second download to this component on Google's CDN.
    download(url, path, 65536)
    data = path.read_bytes()
    if b'<!' in data or b'\0' in data:
        raise ValueError('unexpected component XML')
    try:
        root = ET.fromstring(data)
    except ET.ParseError as exc:
        raise ValueError('invalid component XML') from exc
    app = root.find('{*}app')
    if app is None or app.get('appid') != CRL_ID or app.get('status') != 'ok':
        raise ValueError('unexpected component')
    update = app.find('{*}updatecheck')
    if update is None or update.get('status') != 'ok':
        raise ValueError('component unavailable')
    location = update.get('codebase', '')
    if not re.fullmatch(r'https?://(?:www\.google\.com/dl|dl\.google\.com|edgedl\.me\.gvt1\.com/edgedl)'
                        r'/release2/chrome_component/'
                        r'[a-zA-Z0-9_-]+/' + CRL_ID + r'_[a-zA-Z0-9._-]+\.crx3', location):
        raise ValueError('unexpected component location')
    version = int(update.get('version', ''))
    expected = int(update.get('size', ''))
    if version < 1 or not 0 < expected <= limit:
        raise ValueError('invalid component metadata')
    size = download(location.replace('http://', 'https://', 1), path, limit)
    if size != expected or digest(path) != update.get('hash_sha256'):
        raise ValueError('component metadata mismatch')
    return size, version


def check_crlset(path, sequence, version, old, sha):
    # Called only after the native checker verified the pinned CRX signature.
    if sequence != version or (old and (sequence < old['sequence'] or
                                       (sequence == old['sequence'] and sha != old['sha256']))):
        raise ValueError('unexpected CRLSet sequence')
    try:
        with zipfile.ZipFile(path) as archive:
            if (archive.getinfo('LICENSE').file_size > 4096 or
                    archive.read('LICENSE') != CRL_LICENSE.read_bytes()):
                raise ValueError('changed CRLSet licence')
    except (KeyError, zipfile.BadZipFile) as exc:
        raise ValueError('missing CRLSet licence') from exc


def publisher_refresh(path, now):
    # Some digest-only feeds change faster than the mirror. Their own
    # generation time and lifetime describe how long the bytes are offered.
    with path.open('rb') as source:
        header = source.read(2048)
    published = re.search(rb'^[!#] (?:Updated|Generated): (\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ)', header, re.M)
    lifetime = re.search(rb'^[!#] Expires: ([0-9]{1,3}) hours?\b', header, re.M)
    if published and lifetime:
        date = datetime.datetime.strptime(published[1].decode(), '%Y-%m-%dT%H:%M:%SZ')
        start = int(date.replace(tzinfo=datetime.timezone.utc).timestamp())
        refresh = start + int(lifetime[1]) * 3600
        if start > now + 300 or refresh <= now:
            raise ValueError('publisher timestamp is in the future or already stale')
        return min(refresh, now + 7 * 86400)
    return None


def refresh(check, output, previous):
    catalogue = json.loads(run(check, stdout=subprocess.PIPE).stdout)
    saved, last_issued = {}, 0
    manifest = previous / 'lists.json'
    if manifest.exists():
        run(check, '--verify-previous', manifest, previous / 'lists.json.minisig')
        prior = json.loads(manifest.read_bytes())
        saved = {item['name']: item for item in prior['lists']}
        last_issued = prior['issued']
    entries = []
    path = output / 'download'
    for source in catalogue:
        name = source['name']
        old = saved.get(name)
        for url in source['urls']:
            try:
                if name == 'crlset':
                    size, version = download_crlset(url, path, source['limit'])
                else:
                    size = download(url, path, source['limit'])
                if old and size < old['size'] * 0.75:
                    raise ValueError(f"shrank from {old['size']} to {size} bytes")
                # A stuck or crashed parser is a failed update of just this list.
                result = run(check, name, path, timeout=120, stdout=subprocess.PIPE)
                sha = digest(path)
                if name == 'crlset':
                    check_crlset(path, int(result.stdout), version, old, sha)
                filename = f'list-{name}-{sha[:16]}' if name in licences.HOSTED else ''
                if filename:
                    path.replace(output / filename)
                now = int(time.time())
                item = dict(name=name, file=filename, size=size, url=url, fetched=now,
                            expires=now + 7 * 86400, sha256=sha)
                if name == 'crlset':
                    item['sequence'] = version
                if not filename and (refresh_at := publisher_refresh(path, now)):
                    item['publisherRefresh'] = refresh_at
                entries.append(item)
                print(name, size, 'bytes', filename or '(hash only)', flush=True)
                break
            except (ValueError, subprocess.SubprocessError) as exc:
                print(f'{name} from {url} failed ({exc})', flush=True)
            finally:
                path.unlink(missing_ok=True)
        else:
            if not old:
                raise RuntimeError(f'no usable first copy of {name}')
            # A failed download cannot extend the life of a previous copy.
            if name not in licences.HOSTED:
                old['file'] = ''
            entries.append(old)
            print(f'::warning::Keeping last verified {name} until its original expiry', flush=True)
    issued = int(time.time())
    if issued <= last_issued:
        raise RuntimeError('clock has not advanced since previous manifest')
    (output / 'lists.json').write_text(json.dumps(dict(issued=issued, lists=entries), indent=2) + '\n')
    (output / 'notes.md').write_text(licences.notes(catalogue))
    return {item['file'] for item in saved.values() if item['file'] and item['name'] in licences.HOSTED}


def notices(output):
    path = output / 'licence'
    with (output / 'LIST-LICENCES.txt').open('wb') as file:
        file.write(b'Chromium CRLSet\n\n' + CRL_LICENSE.read_bytes() + b'\n\n')
        for url, sha in licences.TEXTS:
            download(url, path, 128 * 1024)
            if digest(path) != sha:
                raise RuntimeError(f'licence changed: {url}')
            file.write(f'{url}\n\n'.encode() + path.read_bytes() + b'\n\n')
            path.unlink()


def sign(check, output):
    manifest = output / 'lists.json'
    signature = output / 'lists.json.minisig'
    issued = json.loads(manifest.read_bytes())['issued']
    date = datetime.datetime.fromtimestamp(issued, datetime.timezone.utc).date().isoformat()
    run('minisign', '-S', '-s', '/data2/signing/summit-lists.key', '-m', manifest, '-x', signature,
        '-t', 'summit lists ' + date)
    run(check, '--verify', manifest, signature)


def previous_release(previous):
    # Only an empty pre-provisioned draft may initialise the release.
    result = run('gh', 'release', 'view', 'lists', '--json', 'apiUrl,isDraft,isPrerelease', stdout=subprocess.PIPE)
    release = json.loads(result.stdout)
    if not release['isPrerelease']:
        raise RuntimeError('lists must be a separate prerelease')
    result = run('gh', 'api', '--paginate', release['apiUrl'] + '/assets?per_page=100',
                 '--jq', '.[] | [.name, (.digest // "missing")] | @tsv', stdout=subprocess.PIPE)
    assets = dict(line.split('\t', 1) for line in result.stdout.decode().splitlines())
    if not release['isDraft'] or assets:
        if not {'lists.json', 'lists.json.minisig'} <= assets.keys():
            raise RuntimeError('release is missing its signed manifest')
        run('gh', 'release', 'download', 'lists', '--pattern', 'lists.json*', '--dir', previous)
        if not (previous / 'lists.json').is_file():
            raise RuntimeError('could not download previous manifest')
    return assets


def upload_manifest_file(path):
    # A GitHub error can interrupt --clobber between deletion and upload.
    # Retry the same verified bytes, including during rollback.
    for attempt in range(3):
        try:
            run('gh', 'release', 'upload', 'lists', '--clobber', path)
            return
        except subprocess.CalledProcessError:
            if attempt == 2:
                raise
            delay = 2 ** attempt
            print(f'Retrying {path.name} upload in {delay}s', flush=True)
            time.sleep(delay)


def publish(check, output, assets, keep):
    manifest = output / 'lists.json'
    signature = output / 'lists.json.minisig'
    run(check, '--verify', manifest, signature)
    entries = json.loads(manifest.read_bytes())['lists']
    files = {entry['file'] for entry in entries if entry['file']}
    upload = []
    for entry in entries:
        name = entry['file']
        if not name:
            continue
        if entry['name'] not in licences.HOSTED:
            raise RuntimeError(f'not approved for redistribution: {name}')
        if assets.get(name) != 'sha256:' + entry['sha256']:
            path = output / name
            if not path.is_file() or digest(path) != entry['sha256']:
                raise RuntimeError(f'missing or changed asset: {name}')
            upload.append(path)

    # Content-addressed filenames leave the live manifest usable throughout
    # an upload. A failed refresh cannot overwrite any of its list files.
    if upload:
        run('gh', 'release', 'upload', 'lists', '--clobber', *upload)
    notices = output / 'LIST-LICENCES.txt'
    if assets.get(notices.name) != 'sha256:' + digest(notices):
        run('gh', 'release', 'upload', 'lists', '--clobber', notices)
    run('gh', 'release', 'edit', 'lists', '--notes-file', output / 'notes.md')
    try:
        for path in (signature, manifest):
            upload_manifest_file(path)
    except subprocess.CalledProcessError:
        # --clobber may have removed a live file before the upload failed.
        # The previous generation's assets are still available.
        previous = output / 'previous'
        if (previous / manifest.name).is_file():
            run(check, '--verify-previous', previous / manifest.name, previous / signature.name)
            for path in (signature, manifest):
                upload_manifest_file(previous / path.name)
        raise
    # Keep the preceding generation for clients midway through an update.
    for name in sorted(assets.keys() - files - keep):
        if re.fullmatch(r'list-[A-Za-z0-9_.-]+-[a-f0-9]{16}', name):
            run('gh', 'release', 'delete-asset', 'lists', name, '--yes')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('check', type=pathlib.Path)
    parser.add_argument('--publish', action='store_true')
    args = parser.parse_args()
    check = args.check.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        previous = root / 'previous'
        previous.mkdir()
        if args.publish:
            os.environ['GH_REPO'] = 'airos-works/summit'
            assets = previous_release(previous)
        token = os.environ.pop('GH_TOKEN', None)
        keep = refresh(check, root, previous)
        notices(root)
        if args.publish:
            sign(check, root)
            if token:
                os.environ['GH_TOKEN'] = token
            publish(check, root, assets, keep)
