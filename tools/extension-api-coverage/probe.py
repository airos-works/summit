#!/usr/bin/env python3
"""Run-time half of the extension API coverage check (#400).

  probe.py --url http://HOST:PORT/mcp --token T --fixture DEVICE_PATH --idl IDL_DIR
           [--page URL] [--out report.json]

Drives a running Summit through its MCP server (Preferences > Developer, or
SUMMIT_MCP=1): installs tests/fixtures/extensions/api-surface (copied to
DEVICE_PATH on the machine Summit runs on) unless it is installed, opens a web
page (--page, for the content script) and the fixture's probe.html, and runs
summitProbe() there. It then compares the members each context sees (service
worker, extension page, offscreen document, content script) with the surface
coverage.py reads from the IDL, and prints:
- members the IDL has and a context does not show (hidden at run time: by a
  missing permission, by the context, or by a bug),
- members a context shows that the IDL does not have,
- the keys of the objects the getters returned (Tab, Window, Cookie, ...), for
  comparison with Chrome's and Firefox's field lists.
Run it on each port (air/OS, Linux, Android): the app answers differ per port.
"""
import argparse, json, os, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'interop2026'))
from mcp import Client  # noqa: E402
from coverage import summit_surface  # noqa: E402

PROBE_NAME = 'Summit API surface probe'


def text_of(result):
    if isinstance(result, dict) and 'content' in result:
        return ''.join(item.get('text', '') for item in result['content'])
    return result if isinstance(result, str) else json.dumps(result)


def data(client, tool, args, timeout=120):
    text = text_of(client.call(tool, args, timeout=timeout))
    try:
        return json.loads(text)
    except ValueError:
        return text


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--url', required=True)
    parser.add_argument('--token', required=True)
    parser.add_argument('--fixture', required=True, help='the api-surface fixture folder on the device')
    parser.add_argument('--idl', required=True, help='Source/WebKit/WebProcess/Extensions/Interfaces (patched)')
    parser.add_argument('--page', default='https://example.com/')
    parser.add_argument('--out')
    args = parser.parse_args()
    client = Client(args.url, args.token).init()

    def probe_entry():
        listing = data(client, 'extensions', {})
        return next((entry for entry in listing.get('extensions', []) if entry.get('name') == PROBE_NAME), None)

    entry = probe_entry()
    if not entry:
        print(data(client, 'install_extension', {'path': args.fixture}))
        for _ in range(120):
            time.sleep(1)
            listing = data(client, 'extensions', {})
            if not listing.get('installerBusy'):
                break
        entry = probe_entry()
        if not entry:
            raise SystemExit('the probe did not install: ' + str(listing.get('installerStatus')))
    data(client, 'open_tab', {'url': args.page})
    time.sleep(3)
    data(client, 'open_tab', {'url': entry['baseURL'] + 'probe.html'})
    time.sleep(2)
    tab = None
    for window in data(client, 'tabs', {}).get('windows', []):
        for item in window.get('tabs', []):
            if item.get('url', '').startswith(entry['baseURL']) and item.get('url', '').endswith('probe.html'):
                tab = item.get('id')
    if tab is None:
        raise SystemExit('the probe page did not open')
    text = data(client, 'evaluate', {'tab': str(tab), 'expression': 'summitProbe().then((r) => JSON.stringify(r))'}, timeout=180)
    try:
        result = json.loads(text) if isinstance(text, str) else text
    except ValueError:
        raise SystemExit('summitProbe() failed: ' + text[:2000])
    idl = summit_surface(args.idl)
    report = {'contexts': {}, 'fields': result.get('fields', {})}
    contexts = {'page': result.get('page')} | result.get('contexts', {})
    for name, context in contexts.items():
        if not isinstance(context, dict) or 'members' not in context:
            report['contexts'][name] = {'error': context}
            continue
        seen = context['members']
        hidden = sorted(member for member in idl if member not in seen and member.split('.')[0] in {m.split('.')[0] for m in seen})
        absent_namespaces = sorted({member.split('.')[0] for member in idl} - {member.split('.')[0] for member in seen})
        extra = sorted(member for member in seen if member not in idl)
        report['contexts'][name] = {'members': len(seen), 'hiddenNamespaces': absent_namespaces,
                                    'hiddenMembers': hidden, 'notInIDL': extra}
        for key in ('webRequestDetailKeys', 'helpers', 'wrappedJSObject'):
            if key in context:
                report['contexts'][name][key] = context[key]
    text = json.dumps(report, indent=1, sort_keys=True)
    if args.out:
        open(args.out, 'w').write(text)
    print(text)


if __name__ == '__main__':
    main()
