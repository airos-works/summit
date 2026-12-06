#!/usr/bin/env node
// browseraudit-chrome.mjs CHROME OUT.json: the same BrowserAudit run as browseraudit.py, in a local Chrome or
// Chromium (headless, fresh profile), for the "For comparison" numbers. Drives it over the DevTools protocol with
// Node's built-in WebSocket (Node 22+); reads the page with browseraudit.py's own collector.
import { spawn, execFileSync } from 'node:child_process';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const [chromePath, outPath] = process.argv.slice(2);
if (!chromePath || !outPath) { console.error('usage: browseraudit-chrome.mjs CHROME OUT.json'); process.exit(2); }
const kit = dirname(fileURLToPath(import.meta.url));
const collect = execFileSync('python3', [join(kit, 'browseraudit.py'), '--print-collect'], { encoding: 'utf8' });
const profile = mkdtempSync(join(process.env.TMPDIR || tmpdir(), 'browseraudit-chrome-'));
const port = 9300 + Math.floor(Math.random() * 500);
// --no-sandbox: hosts without unprivileged user namespaces (Ubuntu 24.04+ AppArmor) refuse Chrome's sandbox, as
// Playwright does there; the profile is a throwaway one that visits the test site only.
const chrome = spawn(chromePath, ['--headless=new', '--no-sandbox', `--remote-debugging-port=${port}`, `--user-data-dir=${profile}`,
  '--no-first-run', '--no-default-browser-check', '--window-size=1280,900', 'about:blank'], { stdio: 'ignore' });
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

let target;
for (let i = 0; i < 50 && !target; i++) {
  await sleep(200);
  try { target = (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()).find(t => t.type === 'page'); } catch {}
}
if (!target) { console.error('Chrome did not start'); chrome.kill(); process.exit(1); }
const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise(resolve => ws.addEventListener('open', resolve, { once: true }));
let next = 1; const pending = new Map();
ws.addEventListener('message', event => {
  const message = JSON.parse(event.data);
  if (message.id && pending.has(message.id)) { pending.get(message.id)(message); pending.delete(message.id); }
});
const send = (method, params = {}) => new Promise(resolve => { const id = next++; pending.set(id, resolve); ws.send(JSON.stringify({ id, method, params })); });
const evaluate = async expression => {
  const reply = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
  return reply.result?.result?.value;
};

const version = (await send('Browser.getVersion')).result;
await send('Page.navigate', { url: 'https://browseraudit.com/' });
let started = 0;
const deadline = Date.now() + 3600e3;
let report;
while (Date.now() < deadline) {
  await sleep(started ? 10000 : 2000);
  if (!started) {
    const where = await evaluate(`(() => { if (location.pathname === '/test') return 'running';
      const off = document.getElementById('sendresults-off'), go = document.querySelector('.browseraudit-start');
      if (!off || !go) return 'not ready'; off.click(); go.click(); return 'clicked'; })()`);
    if (where === 'running') { started = Date.now(); console.log('suite running'); }
    continue;
  }
  const text = await evaluate(`(document.getElementById('notification-bar') || document.body).innerText.slice(0, 200)`);
  if (typeof text !== 'string' || !text.includes('has finished executing')) continue;
  await sleep(3000);
  report = await evaluate(collect);
  break;
}
ws.close(); chrome.kill(); await sleep(500); rmSync(profile, { recursive: true, force: true });
if (!report) { console.error('no result'); process.exit(1); }
report.build = version.product; report.window = 'headless'; report.date = new Date().toISOString().slice(0, 16).replace('T', ' ');
report.seconds = Math.round((Date.now() - started) / 1000);
writeFileSync(outPath, JSON.stringify(report, null, 1) + '\n');
const t = report.tally;
console.log(`${version.product}: ${t.pass || 0} passed, ${t.warning || 0} warnings, ${t.critical || 0} critical, ${t.skip || 0} skipped (${report.tests.length} tests in ${report.seconds} s) -> ${outPath}`);
for (const test of report.tests)
  if (test.outcome !== 'pass') console.log(`  ${test.outcome.padEnd(8)} ${test.category} :: ${test.title} -- ${test.reason || ''}`);
