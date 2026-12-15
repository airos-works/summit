# Proxy-leak and clearing probes (#473)

Lab fixtures for the parts of Summit's privacy self-test that `summit:privacy-test`
cannot do by itself: whether every request goes through the proxy (or tor) the
session is told to use, and whether clearing and a new session really forget a
site. They stay a lab kit, driven over MCP, rather than part of the built-in test:
telling a proxied request from a direct one needs a second machine (the fixture
sees the source address) and a look at the browser machine's own name lookups,
and a proxy Summit started for itself would mean a test-only session that is not
the one being tested.

| File | Runs on | What |
|---|---|---|
| `fixture.py` | a lab machine (not the browser's) | origin (http and TLS), HTTP and SOCKS5 proxies, STUN and QUIC listeners, the probe pages, an event log |
| `session_pages.py` | (part of the fixture) | the `/state/` pages: supercookies and fingerprints across clearing and sessions |
| `setup-profile.py` | the browser machine | points a test profile at the fixture's proxy, secure DNS off, the probe certificate trusted |
| `fake-tor/` | the browser machine | a stand-in for Summit's tor (`SUMMIT_TOR_DIR`): its SOCKS port relays to the fixture |
| `tools/privacy-proxy-probe.py` | anywhere | drives the probe pages in normal, private and Tor windows, Summit's own requests; lists leaks |
| `tools/privacy-session-probe.py` | anywhere | set / check / clear / cleared / restarted phases, private sessions |
| `vm_transport.py`, `vm_identity.py` | QEMU host | HTTPS upgrades, HSTS, Alt-Svc, HTTP/3, SOCKS5 with local lookup and hyperlink auditing in a disposable VM |

For the [transport comparison](../../docs/isolation.md#network-identity-572)
each origin event records the HTTP request version. On TLS connections
it also records the negotiated TLS version and ALPN protocol. The
fixture offers only HTTP/1.1. Keep the event log local because it
contains addresses, names and request paths.

## Running it (the X399 and airos-summit, as on 11 December 2026)

On the lab machine (here 192.168.1.93):

    python3 fixture.py --address 192.168.1.93 --port 8950 --log events.jsonl --certificates certs

On the browser machine: start the test copy once with a new profile folder and
quit it (Summit makes the profile), then

    python3.12 setup-profile.py PROFILE http://192.168.1.93:8950 http     # or socks, socks-local, none

and start it again with its MCP server on and private windows allowed
(`SUMMIT_MCP=1 SUMMIT_MCP_PORT=… SUMMIT_MCP_TOKEN=… SUMMIT_MCP_PRIVATE=1`; for
Tor windows also `SUMMIT_TOR_DIR=…/fake-tor PROBE_TOR_UPSTREAM=192.168.1.93:8952`).
Watch the browser machine's own traffic while the probes run, e.g. on air/OS

    tcpdump -n -l -i /dev/net/ipro1000/0 'src host BROWSER and not dst host MCP_CLIENT and not (dst host 192.168.1.93 and tcp and (dst port 8951 or dst port 8952))' > dump.txt

(anything in it from Summit is a leak; probe names in DNS queries are listed by
the probe script with `--dns dump.txt`). Then

    tools/privacy-proxy-probe.py --url http://BROWSER:PORT/mcp --token TOKEN --fixture http://192.168.1.93:8950 \
        --window normal,private,tor --secure --own --browser-address BROWSER [--dns dump.txt]
    tools/privacy-session-probe.py --url … --token … --fixture … --run NAME --phase all     # profile: none
    tools/privacy-session-probe.py … --run NAME --phase restarted                          # after a restart
    tools/privacy-session-probe.py … --run NAME2 --private

## What the probe page asks for

Through names under `probe.test` (only the proxies resolve them) and again
through the fixture's address literal: favicon, feed link, `dns-prefetch`,
`preconnect`, `prefetch`, style sheet, script, web font, an anchor, image, frame
(with a `ping` link it follows), video and audio (the media player's own
requests), `fetch`, XHR, `sendBeacon`, WebSocket, EventSource, WebTransport
(QUIC port), WebRTC (STUN over UDP, TURN over TCP; the candidates are reported),
and an HTTP/3 offer (`Alt-Svc` on every response). The secure page
(`https://s.probe.test`) adds WebTransport (secure contexts only), a service worker's fetch and a WebAuthn request
whose RP ID needs the related-origins file of another host. `--own` asks for the
update check, a filter-list update, a feed followed and refreshed, and the Chrome
Web Store page (its card). In a Tor window every request must reach the fixture's
SOCKS port with an isolation user name (the top-level site); Tor windows load
https only, except onion services, so there the page and its resources come
from a well-formed v3 onion name that the fixture answers.

Results on the X399 (11 December 2026, main's engine): no leak with a manual
HTTP proxy or SOCKS5 (proxy resolves names) in normal and private windows, nor
in a Tor window; with a PAC proxy, Summit's own requests went straight out
(fixed: they take the engine's PAC answer). The browser made no preconnect
or DNS prefetch under a proxy. The VM test below checks `socks-local` and
requires a completed link navigation without its `ping`.

## Disposable stock Haiku VM

Use the image and key from `tools/haiku-vm/make-stock-vm.sh`. The package
list is a text file with the paths to the x86_64 R1/beta6 Summit and
summit_webkit packages, one per line. Run from the root of the checkout.

    python3 tools/haiku-vm/test-extension-handshake.py VM_DIR PACKAGES.txt
    python3 -m venv /tmp/summit-transport
    /tmp/summit-transport/bin/pip install aioquic==1.9.3
    /tmp/summit-transport/bin/python tools/haiku-vm/test-extension-handshake.py VM_DIR PACKAGES.txt --transport

The first command is the release check. It runs the extension handshake
and the built-in privacy tests with the standard library. The optional
transport run boots a separate QEMU snapshot. All listeners bind to host
loopback. The VM uses its own hosts file, a one-day root restricted to
`.test` names and two temporary Certificate Transparency logs. It must
accept both signed timestamps. The root and log keys stay on the host
in memory. The extra trust and all test profiles disappear with the snapshot.

The test serves HTTP, HTTPS and HTTP/3 on the same port. It checks the
protocol used for each request and waits for the page to load a marker.
HTTPS-First has its own profile. With it off, a third-party HSTS header
must leave a load under another site and a top-level load on HTTP. A
first-party header must upgrade the next navigation. An Alt-Svc offer must
lead to a real HTTP/3 request only in the partition that received it.
Private windows must start without the normal window's HSTS and Alt-Svc
state. Clear History with site data and cache must remove both.

The last profile uses the SOCKS5 proxy with local name resolution.
Only the proxy can reach the responding fixture. Separate listeners
record direct attempts to reach the advertised HTTP, STUN and QUIC ports.
Normal and private windows must load the probe resources through the
proxy. The frame must reach its destination without an audit ping. This
check covers fixture traffic. Use the two-machine test for system DNS
traffic and Summit's background requests.

## The clearing pages

`/state/RUN/page?phase=set` stores the run's identifier in a JS cookie, an
HttpOnly cookie, localStorage, IndexedDB, CacheStorage, a service worker, the
HTTP cache (a max-age script), an ETag and the favicon, and hashes a canvas and an
`OfflineAudioContext` rendering; later phases read them back. The fixture keeps
what it gave and saw per run, so phases can span a restart. Expected
(docs/fingerprinting.md): the same fingerprint for one site in one run of
Summit, clearing or not, and another one after a restart or in another private
session. The transport checks use the trusted names in the VM above.
