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

// Run in a disposable window. The empty selection and the invalid second
// index must leave the active tab and the event list untouched.
async function checkTabHighlights(firefox = false) {
  const win = await api.windows.getLastFocused();
  const original = await api.tabs.query({windowId: win.id, active: true});
  const created = [];
  const seen = [];
  const listener = info => { if (info.windowId === win.id) seen.push(info.tabIds); };
  const highlight = (tabs, options = {}) => api.tabs.highlight({windowId: win.id, tabs, ...options});
  const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
  const check = (ok, message) => { if (!ok) throw Error(message); };
  const settle = () => new Promise(resolve => setTimeout(resolve, 150));
  try {
    for (let i = 0; i < 3; ++i)
      created.push(await api.tabs.create({windowId: win.id, url: 'about:blank', active: false}));
    const [a, b, c] = created;
    await highlight(a.index);
    await settle();
    api.tabs.onHighlighted.addListener(listener);
    for (const indices of [[], [b.index, 2147483647], [b.index, 0.5], [b.index, -1], [b.index, '0']]) {
      let rejected = false;
      try { await highlight(indices); } catch { rejected = true; }
      check(rejected, 'accepted invalid tab indices ' + JSON.stringify(indices));
    }
    await settle();
    check((await api.tabs.get(a.id)).active && seen.length === 0, 'invalid indices changed the selection');
    const result = await highlight([c.index, a.index, c.index]);
    await settle();
    check(result.id === win.id && result.tabs.find(t => t.id === c.id)?.active, 'wrong active tab in the returned window');
    check(same(result.tabs.filter(t => t.highlighted).map(t => t.id), [a.id, c.id]), 'wrong highlights in the returned window');
    check(same(seen, [[a.id, c.id]]), 'wrong highlight event ' + JSON.stringify(seen));
    await highlight([c.index, a.index]);
    await settle();
    check(seen.length === 1, 'a repeated selection fired an event');
    if (firefox) check(!('tabs' in await highlight([c.index, a.index], {populate: false})), 'populate:false returned tabs');
    await highlight([a.index, c.index]);
    await settle();
    check(same(seen.slice(1), [[a.id, c.id]]), 'changing the active highlighted tab missed its event');
    await api.tabs.move(c.id, {index: a.index});
    await settle();
    check(seen.length === (firefox ? 2 : 3), 'wrong highlight events after reordering');
    await highlight([a.index, a.index + 1]);
    await settle();
    check(same(seen.at(-1), firefox ? [c.id, a.id] : [a.id, c.id]), 'wrong event ID order after moving');
    await api.tabs.move(c.id, {index: c.index});
    await highlight([c.index, a.index]);
    await api.tabs.update(b.id, {highlighted: true, active: false});
    const active = await api.tabs.query({windowId: win.id, active: true});
    check(active[0]?.id === (firefox ? c.id : b.id), 'wrong active tab after adding a highlight');
    check(same((await api.tabs.query({windowId: win.id, highlighted: true})).map(t => t.id), [a.id, b.id, c.id]), 'query missed a highlighted tab');
    await api.tabs.update(a.id, {highlighted: false});
    check(!(await api.tabs.get(a.id)).highlighted, 'unhighlight kept the tab selected');
    await api.tabs.update(a.id, {active: true});
    check(same((await api.tabs.query({windowId: win.id, highlighted: true})).map(t => t.id), [a.id]), 'activation kept secondary highlights');
    await Promise.all([b, c].map(tab => api.tabs.update(tab.id, {highlighted: true})));
    check(same((await api.tabs.query({windowId: win.id, highlighted: true})).map(t => t.id), [a.id, b.id, c.id]), 'overlapping updates lost a highlight');
    await highlight([b.index, a.index, c.index]);
    await api.tabs.remove(b.id);
    created.splice(1, 1);
    const remaining = await api.tabs.query({windowId: win.id, highlighted: true});
    check(same(remaining.map(t => t.id), firefox ? [c.id] : [a.id, c.id]) && remaining[0].active, 'wrong selection after closing the active tab');
    await highlight(a.index);
    let rejected = false;
    try { await api.tabs.update(a.id, {highlighted: false}); } catch { rejected = true; }
    check(rejected === !firefox && (await api.tabs.get(a.id)).highlighted, 'wrong result removing the last highlight');
    const popup = await api.windows.create({type: 'popup', url: 'about:blank', focused: false});
    try {
      const [other] = await api.tabs.query({windowId: popup.id});
      await api.tabs.highlight({windowId: popup.id, tabs: other.index});
      const main = await api.tabs.query({windowId: win.id, highlighted: true});
      const popupActive = await api.tabs.query({windowId: popup.id, active: true});
      check(same(main.map(t => t.id), [a.id]) && main[0].active && popupActive[0]?.id === other.id, 'highlight crossed window boundaries');
    } finally {
      // A navigation that commits during native close approval cancels the close.
      // Wait for this new popup's first document before releasing the fixture.
      for (let tries = 0; tries < 60; ++tries) {
        const [tab] = await api.tabs.query({windowId: popup.id});
        if (tab?.status === 'complete') break;
        await settle();
      }
      await api.windows.remove(popup.id);
    }
    return 'passed';
  } finally {
    api.tabs.onHighlighted.removeListener(listener);
    if (created.length) await api.tabs.remove(created.map(tab => tab.id));
    if (original.length) await api.tabs.update(original[0].id, {active: true});
  }
}
