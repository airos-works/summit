#!/usr/bin/env node
// Runs privacytests.org's test pages (github.com/privacytests/privacytests) in a
// running Summit through its MCP server (#354), the way the suite's own
// harness (scripts/test.js) does for desktop browsers: it opens the live test
// pages with a session id and takes their results from the suite's results
// WebSocket. WebDriver is not used: Summit turns its fingerprinting
// protection off for pages a WebDriver session drives.
//
//   node tools/privacytests-summit.mjs --mcp http://HOST:PORT/mcp --token T [--out results.json]
//
// Covered: the main supercookie/navigation/misc page pair, the top-level
// page (GPC, IP address), HTTPS upgrade and insecure-page tests, and the
// device fingerprinting page on three sites. Not covered (needs the suite's
// local proxies or restarts): cross-session state, HSTS cache, tracker
// cookies (cookie proxy), DNS, screen and settings fingerprinting.
// The suite's README asks that results are not published without
// contacting its author.
import { writeFileSync } from 'node:fs';

const args = Object.fromEntries(process.argv.slice(2).reduce((pairs, value, i, all) => (i % 2 ? pairs : [...pairs, [value.replace(/^--/, ''), all[i + 1]]]), []));
const MCP = args.mcp, TOKEN = args.token;
const Same = 'https://test-pages.privacytests2.org', Different = 'https://test-pages.privacytests.org', Third = 'https://test-pages.privacytests3.org';
const Live = 'https://test-pages.privacytests2.org/live', Insecure = 'http://insecure.privacytests3.org', Upgradable = 'http://upgradable.privacytests2.org';

let rpcId = 1, mcpSession = null;
async function rpc(method, params) {
  const headers = { 'Content-Type': 'application/json', Accept: 'application/json', Authorization: 'Bearer ' + TOKEN };
  if (mcpSession) headers['Mcp-Session-Id'] = mcpSession;
  const response = await fetch(MCP, { method: 'POST', headers, body: JSON.stringify({ jsonrpc: '2.0', id: rpcId++, method, params }) });
  mcpSession = response.headers.get('Mcp-Session-Id') || mcpSession;
  const text = await response.text();
  return text.trim() ? JSON.parse(text) : null;
}
async function tool(name, args) {
  const answer = await rpc('tools/call', { name, arguments: args });
  if (answer.error || answer.result?.isError) throw new Error(JSON.stringify(answer.error || answer.result));
  return answer.result.structuredContent;
}

const socket = new WebSocket('wss://results.privacytests.org/ws');
const queue = [], waiters = [];
socket.onmessage = event => {
  const message = JSON.parse(event.data);
  if (message.data === undefined) return;
  const waiter = waiters.shift();
  waiter ? waiter(message.data) : queue.push(message.data);
};
const first = await new Promise((done, failed) => {
  socket.onerror = failed;
  socket.addEventListener('message', event => done(JSON.parse(event.data)), { once: true });
});
const sessionId = first.sessionId;
setInterval(() => socket.send('{"message":"ping"}'), 30000).unref();
const next = (ms = 60000) => queue.length ? Promise.resolve(queue.shift()) : new Promise((done, failed) => {
  const timer = setTimeout(() => { waiters.splice(waiters.indexOf(waiter), 1); failed(new Error('timed out')); }, ms);
  const waiter = value => { clearTimeout(timer); done(value); };
  waiters.push(waiter);
});
const withSession = url => url + (url.includes('?') ? '&' : '?') + 'sessionId=' + sessionId;

await rpc('initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'privacytests-summit', version: '1' } });
const opened = await tool('open_tab', { url: 'about:blank' });
const tab = opened.opened;
const open = url => tool('navigate', { tab, url: withSession(url) });
async function page(url, ms) { const result = next(ms); await open(url); return await result; }

const results = { sessionId, started: new Date().toISOString() };
const signal = await page(`${Same}/supercookies.html?mode=write&thirdparty=same`, 90000);
if (!signal.supercookie_write_finished) throw new Error('no write signal');
const read = next(120000);
const readTab = (await tool('open_tab', { url: withSession(`${Same}/supercookies.html?mode=read&thirdparty=same`) })).opened;
Object.assign(results, await read);
const topLevel = await page(`${Live}/toplevel.html`, 60000);
results.misc = { ...results.misc, 'GPC enabled first-party': topLevel['GPC enabled first-party'], 'IP address (page)': topLevel['IP address hidden'] };
results.https = { ...(await page(`${Upgradable}/upgradable.html?source=address`, 60000)) };
try {
  results.https = { ...results.https, ...(await page(`${Insecure}/insecure.html`, 8000)) };
} catch (e) {
  results.https['Insecure website warning'] = { passed: true, result: 'Insecure website never loaded' };
}
results.device_fingerprinting = {};
for (const root of [Same, Different, Third]) {
  const perDomain = await page(`${root}/deviceFingerprinting.html`, 90000);
  for (const [name, item] of Object.entries(perDomain)) {
    const merged = results.device_fingerprinting[name] ||= { description: item.description, values: [], passed: [] };
    merged.values.push(item.value); merged.passed.push(item.passed);
  }
}
// The suite passes a probe that differs between sites (randomized) or that
// is the same across machines; one machine cannot tell the second, so the
// others are listed with their values, without a verdict.
for (const [name, merged] of Object.entries(results.device_fingerprinting)) {
  merged.randomized = new Set(merged.values.map(v => JSON.stringify(v))).size > 1;
  merged.value = merged.randomized ? merged.values : merged.values[0];
  merged.passed = merged.randomized ? true : undefined;
  delete merged.values;
}
await tool('tab_control', { tab: readTab, action: 'close' }).catch(() => {});
await tool('tab_control', { tab, action: 'close' }).catch(() => {});
if (args.out) writeFileSync(args.out, JSON.stringify(results, null, 1));
// Summary: every test with passed false.
for (const [category, tests] of Object.entries(results)) {
  if (typeof tests !== 'object' || tests === null) continue;
  for (const [name, test] of Object.entries(tests)) {
    if (test && typeof test === 'object' && 'passed' in test)
      console.log(`${test.passed === false ? 'FAIL' : test.passed === undefined ? 'info' : '  ok'}  ${category}: ${name}`
        + (test.passed === undefined && 'value' in test ? ' = ' + JSON.stringify(test.value) : ''));
  }
}
process.exit(0);
