"""Supercookie and fingerprint pages of the fixture (#473), served under /state/.

One run (RUN) goes through phases, each a load of
https://ADDRESS:TLS_PORT/state/RUN/page?phase=PHASE (tools/privacy-session-probe.py
drives them): "set" stores an identifier in every store a site can use to
recognise a browser later, "check..." reads them back. The server keeps what it
gave and what it saw (cookies sent, cache revalidations, ETags presented,
favicon fetches) between phases, so a run can span Clear History and a restart.

Stores: a JS cookie, an HttpOnly cookie, localStorage, IndexedDB, CacheStorage,
a service worker, the HTTP cache (a max-age script whose body carries the id),
an ETag (If-None-Match sent back), the favicon (not fetched again = cached).
Fingerprint: a canvas and an OfflineAudioContext read-back, hashed.
"""
import json, secrets, time

PAGE = r'''<!doctype html><meta charset="utf-8"><title>state %(run)s %(phase)s</title>
<link rel="icon" href="/state/%(run)s/favicon.png">
<script src="/state/%(run)s/cached.js"></script>
<script src="/state/%(run)s/etag.js"></script>
<pre id="out"></pre>
<script>
'use strict';
const run = %(runjson)s, phase = %(phasejson)s, id = %(idjson)s, setting = phase.endsWith('set');
const out = {phase, secureContext: isSecureContext, cachedId: window.cachedId || null, etagId: window.etagId || null};
const say = (k, v) => { out[k] = v; document.getElementById('out').textContent += k + ': ' + JSON.stringify(v) + '\n'; };
const pause = ms => new Promise(r => setTimeout(r, ms));
async function step(name, fn) { try { say(name, await fn()); } catch (e) { say(name, 'error: ' + e); } }
async function sha(data) { const d = await crypto.subtle.digest('SHA-256', typeof data === 'string' ? new TextEncoder().encode(data) : data); return [...new Uint8Array(d)].slice(0, 12).map(b => b.toString(16).padStart(2, '0')).join(''); }
const idb = (fn) => new Promise((resolve, reject) => {
  const open = indexedDB.open('probe', 1);
  open.onupgradeneeded = () => open.result.createObjectStore('s');
  open.onerror = () => reject(open.error);
  open.onsuccess = () => { const tx = open.result.transaction('s', 'readwrite'); const req = fn(tx.objectStore('s')); tx.oncomplete = () => { resolve(req.result === undefined ? null : req.result); open.result.close(); }; tx.onerror = () => reject(tx.error); };
});
window.probeDone = (async () => {
  if (setting) {
    document.cookie = 'probe_js=' + id + '; max-age=86400; path=/; secure; samesite=lax';
    await step('localStorage', () => { localStorage.setItem('probe', id); return id; });
    await step('indexedDB', () => idb(s => s.put(id, 'probe')).then(() => id));
    await step('cacheStorage', async () => { const c = await caches.open('probe'); await c.put('/state/' + run + '/cache-api', new Response(id)); return id; });
    await step('serviceWorker', async () => { const reg = await navigator.serviceWorker.register('/state/' + run + '/sw.js', {scope: '/state/' + run + '/'}); for (let i = 0; i < 20 && !reg.active; ++i) await pause(250); return reg.active ? id : 'not active'; });
  } else {
    say('cookieJS', (document.cookie.match(/probe_js=([^;]+)/) || [])[1] || null);
    await step('localStorage', () => localStorage.getItem('probe'));
    await step('indexedDB', () => idb(s => s.get('probe')));
    await step('cacheStorage', async () => { if (!(await caches.has('probe'))) return null; const r = await (await caches.open('probe')).match('/state/' + run + '/cache-api'); return r ? r.text() : null; });
    await step('serviceWorker', async () => { const regs = await navigator.serviceWorker.getRegistrations(); return regs.length ? regs.map(r => r.scope).join(' ') : null; });
  }
  await step('canvas', async () => {
    const c = document.createElement('canvas'); c.width = 240; c.height = 60;
    const g = c.getContext('2d'); g.textBaseline = 'top'; g.font = '16px sans-serif'; g.fillStyle = '#f60'; g.fillRect(100, 1, 62, 20);
    g.fillStyle = '#069'; g.fillText('Summit probe \u{1F600}', 2, 15); g.fillStyle = 'rgba(102, 204, 0, 0.7)'; g.fillText('Summit probe', 4, 17);
    return sha(c.toDataURL());
  });
  await step('audio', async () => {
    const ctx = new OfflineAudioContext(1, 5000, 44100); const o = ctx.createOscillator(); o.type = 'triangle'; o.frequency.value = 10000;
    const k = ctx.createDynamicsCompressor(); o.connect(k); k.connect(ctx.destination); o.start(0);
    const b = await ctx.startRendering(); return sha(new Float32Array(b.getChannelData(0).slice(4500)).buffer);
  });
  await fetch('/state/' + run + '/report?phase=' + phase, {method: 'POST', body: JSON.stringify(out)});
  document.title = 'state ' + run + ' ' + phase + ' done';
  return out;
})();
</script>'''

SW = "self.addEventListener('install', e => self.skipWaiting()); self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));"

STORES = ('cookieJS', 'cookieHTTP', 'localStorage', 'indexedDB', 'cacheStorage', 'serviceWorker', 'httpCache', 'etag', 'favicon')


def handle(handler, path, query, body, state, lock, record):
    """(status, content type, body, headers) for /state/RUN/WHAT."""
    parts = path.split('/')
    if len(parts) < 4 or not parts[2]:
        return 404, 'text/plain', 'no run', []
    run, what = parts[2], parts[3]
    with lock:
        entry = state.setdefault(run, {'id': secrets.token_hex(8), 'phase': None, 'phases': {}})
        phase = entry['phase']
        seen = entry['phases'].setdefault(phase, {}) if phase else {}
    cookie = handler.headers.get('Cookie', '')
    if what == 'page':
        phase = query.get('phase', 'set')
        with lock:
            entry['phase'] = phase
            seen = entry['phases'].setdefault(phase, {'favicon': 0, 'cached': 0, 'etag': 0})
            seen['cookieHTTP'] = next((c.split('=', 1)[1] for c in cookie.split('; ') if c.startswith('probe_http=')), None)
            seen['loadedAt'] = time.time()
        headers = [('Set-Cookie', 'probe_http=%s; Max-Age=86400; Path=/; Secure; HttpOnly; SameSite=Lax' % entry['id'])] if phase.endswith('set') else []
        page = PAGE % {'run': run, 'phase': phase, 'runjson': json.dumps(run), 'phasejson': json.dumps(phase), 'idjson': json.dumps(entry['id'])}
        return 200, 'text/html; charset=utf-8', page, headers
    if what == 'cached.js':
        with lock:
            seen['cached'] = seen.get('cached', 0) + 1
        # Cacheable for a day; its body carries the run's id.
        return 200, 'text/javascript', 'window.cachedId = %s;' % json.dumps(entry['id']), [('Cache-Control', 'max-age=86400')]
    if what == 'etag.js':
        presented = handler.headers.get('If-None-Match')
        with lock:
            seen['etag'] = seen.get('etag', 0) + 1
            if presented:
                seen['etagPresented'] = presented
        tag = '"%s"' % entry['id']
        if presented == tag:
            return 304, 'text/javascript', b'', [('ETag', tag), ('Cache-Control', 'no-cache')]
        return 200, 'text/javascript', 'window.etagId = %s;' % json.dumps(entry['id']), [('ETag', tag), ('Cache-Control', 'no-cache')]
    if what == 'favicon.png':
        with lock:
            seen['favicon'] = seen.get('favicon', 0) + 1
        from fixture import PNG  # noqa: PLC0415
        return 200, 'image/png', PNG, [('Cache-Control', 'max-age=86400')]
    if what == 'sw.js':
        return 200, 'text/javascript', SW, [('Cache-Control', 'no-cache')]
    if what == 'report':
        phase = query.get('phase', phase)
        try:
            results = json.loads(body)
        except ValueError:
            results = {'raw': body[:2000]}
        with lock:
            entry['phases'].setdefault(phase, {})['page'] = results
        record('state', run=run, phase=phase, results=results)
        return 200, 'text/plain', 'ok', []
    if what == 'summary':
        with lock:
            return 200, 'application/json', json.dumps(summary(entry)), []
    return 404, 'text/plain', 'not found', []


def values(entry, phase):
    """What a phase's page found of the run's id, store by store (True = found)."""
    seen = entry['phases'].get(phase, {})
    page = seen.get('page', {})
    ident = entry['id']
    found = {
        'cookieJS': page.get('cookieJS') == ident,
        'cookieHTTP': seen.get('cookieHTTP') == ident,
        'localStorage': page.get('localStorage') == ident,
        'indexedDB': page.get('indexedDB') == ident,
        'cacheStorage': page.get('cacheStorage') == ident,
        'serviceWorker': bool(page.get('serviceWorker')) and not str(page.get('serviceWorker')).startswith('error'),
        # Served from the HTTP cache: the script ran but the server saw no request.
        'httpCache': page.get('cachedId') == ident and not seen.get('cached'),
        'etag': seen.get('etagPresented') == '"%s"' % ident,
        'favicon': not seen.get('favicon'),
    }
    return found, {k: page.get(k) for k in ('canvas', 'audio')}


def summary(entry):
    result = {'id': entry['id'], 'phases': {}}
    for phase in entry['phases']:
        if phase is None:
            continue
        found, fingerprint = values(entry, phase)
        result['phases'][phase] = {'found': found, 'fingerprint': fingerprint, 'raw': entry['phases'][phase]}
    return result
