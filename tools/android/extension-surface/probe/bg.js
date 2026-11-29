function members(o) {
  const out = new Set();
  for (let p = o; p && p !== Object.prototype; p = Object.getPrototypeOf(p))
    for (const k of Object.getOwnPropertyNames(p)) if (k !== 'constructor') out.add(k);
  return [...out].sort();
}
function surface(root) {
  const r = {};
  if (!root) return r;
  for (const ns of members(root)) {
    let v; try { v = root[ns]; } catch (e) { r[ns] = 'THROWS'; continue; }
    if (v && typeof v === 'object') {
      r[ns] = {};
      for (const m of members(v)) {
        let w; try { w = v[m]; } catch (e) { r[ns][m] = 'THROWS'; continue; }
        r[ns][m] = (w && typeof w === 'object' && !Array.isArray(w)) ? members(w) : typeof w;
      }
    } else r[ns] = typeof v;
  }
  return r;
}
const text = JSON.stringify({browser: surface(globalThis.browser), chrome: surface(globalThis.chrome), ua: navigator.userAgent});
// Posted to tools/android/extension-surface/run.sh's receiver (adb reverse tcp:8769).
fetch('http://localhost:8769/probe', {method: 'POST', body: text}).then(r => console.log('PROBE sent ' + r.status), e => console.log('PROBE failed ' + e));
