// Evaluated through the MCP server's evaluate {extension, expression}:
// t(async () => ...) keeps the outcome (or the error) in results[name].
const api = globalThis.browser || globalThis.chrome;
const events = [];
const results = {};
function log(name, ...args) { events.push([name, ...args.map(a => JSON.parse(JSON.stringify(a ?? null)))]); }
function t(name, fn) {
  results[name] = 'pending';
  Promise.resolve().then(fn).then(v => { results[name] = v === undefined ? 'undefined' : v; },
    e => { results[name] = 'ERR ' + (e && e.message || e); });
  return name;
}
function r(name) { return JSON.stringify(results[name]); }
function ev(filter) { return JSON.stringify(events.filter(e => !filter || e[0].startsWith(filter))); }
function clear() { events.length = 0; }
api.tabs.onUpdated.addListener((id, change, tab) => log('updated', id, change));
api.tabs.onUpdated.addListener((id, change) => log('updatedFiltered', id, change), {properties: ['title', 'hidden', 'audible', 'favIconUrl']});
api.tabs.onReplaced.addListener((added, removed) => log('replaced', added, removed));
api.tabs.onActivated.addListener(info => log('activated', info));
api.tabs.onHighlighted.addListener(info => log('highlighted', info));
api.tabs.onMoved.addListener((id, info) => log('moved', id, info));
api.tabs.onCreated.addListener(tab => log('created', tab.id));
api.tabs.onRemoved.addListener((id, info) => log('removed', id, info));
if (api.tabs.onActiveChanged) api.tabs.onActiveChanged.addListener((id, info) => log('activeChanged', id, info));
if (api.tabs.onSelectionChanged) api.tabs.onSelectionChanged.addListener((id, info) => log('selectionChanged', id, info));
if (api.tabs.onHighlightChanged) api.tabs.onHighlightChanged.addListener(info => log('highlightChanged', info));
api.webNavigation.onTabReplaced.addListener(info => log('navReplaced', info));
api.windows.onCreated.addListener(w => log('windowCreated', {id: w.id, type: w.type, state: w.state}));
