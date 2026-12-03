// summitProbe(): every context's members, and the keys of the objects getters
// return, as JSON-able data. Needs a web page open in some tab for the content
// script's walk.
const keysOf = (value) => value && typeof value === 'object' ? Object.keys(value).sort() : null;
async function attempt(label, call) {
  try { return {label, value: await call()}; } catch (error) { return {label, error: String(error.message || error)}; }
}
async function summitProbe() {
  const result = {page: {context: 'page', members: summitWalk(chrome)}, contexts: {}, fields: {}};
  result.contexts.worker = (await attempt('worker', () => chrome.runtime.sendMessage('summit-probe-walk'))).value;
  const tabs = await chrome.tabs.query({});
  const web = tabs.find((tab) => /^https?:/.test(tab.url || ''));
  if (web) result.contexts.content = (await attempt('content', () => chrome.tabs.sendMessage(web.id, 'summit-probe-walk'))).value;
  try {
    if (!(await chrome.offscreen.hasDocument?.()))
      await chrome.offscreen.createDocument({url: 'offscreen.html', reasons: ['DOM_PARSER'], justification: 'API surface probe'});
    result.contexts.offscreen = (await attempt('offscreen', () => chrome.runtime.sendMessage('summit-probe-offscreen-walk'))).value;
  } catch (error) { result.contexts.offscreen = {error: String(error)}; }
  const getters = {
    'tabs.Tab': async () => (await chrome.tabs.query({}))[0],
    'windows.Window': async () => (await chrome.windows.getAll({populate: false}))[0],
    'cookies.Cookie': async () => (await chrome.cookies.getAll({}))[0],
    'cookies.CookieStore': async () => (await chrome.cookies.getAllCookieStores())[0],
    'downloads.DownloadItem': async () => (await chrome.downloads.search({}))[0],
    'management.ExtensionInfo': () => chrome.management.getSelf(),
    'runtime.PlatformInfo': () => chrome.runtime.getPlatformInfo(),
    'runtime.ExtensionContext': async () => (await chrome.runtime.getContexts({}))[0],
    'history.HistoryItem': async () => (await chrome.history.search({text: '', maxResults: 1}))[0],
    'bookmarks.BookmarkTreeNode': async () => (await chrome.bookmarks.getTree())[0],
    'webNavigation.Frame': async () => web && (await chrome.webNavigation.getAllFrames({tabId: web.id}))[0],
    'sessions.Session': async () => (await chrome.sessions.getRecentlyClosed({maxResults: 1}))[0],
    'tabGroups.TabGroup': async () => (await chrome.tabGroups.query({}))[0],
    'permissions.Permissions': () => chrome.permissions.getAll(),
    'debugger.TargetInfo': async () => (await chrome.debugger.getTargets())[0],
  };
  for (const [name, call] of Object.entries(getters)) {
    const outcome = await attempt(name, call);
    result.fields[name] = outcome.error ? {error: outcome.error} : keysOf(outcome.value);
  }
  return result;
}
