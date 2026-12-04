// Records what happened in storage.local "log" (it outlives the page), and
// in self.events while the page lives. The checks are run with MCP evaluate.
self.events = [];
function note(entry) {
  entry.at = Date.now();
  self.events.push(entry);
  chrome.storage.local.get({log: []}, (items) => {
    items.log.push(entry);
    chrome.storage.local.set({log: items.log.slice(-200)});
  });
}
note({event: "started"});
chrome.runtime.onSuspend.addListener(() => note({event: "onSuspend"}));
chrome.runtime.onSuspendCanceled.addListener(() => note({event: "onSuspendCanceled"}));
chrome.alarms.onAlarm.addListener((alarm) => note({event: "onAlarm", name: alarm.name}));
chrome.idle.onStateChanged.addListener((state) => note({event: "idle", state}));
chrome.identity.onSignInChanged.addListener(() => note({event: "onSignInChanged"}));
chrome.bookmarks.onImportBegan.addListener(() => note({event: "onImportBegan"}));
chrome.bookmarks.onImportEnded.addListener(() => note({event: "onImportEnded"}));
chrome.bookmarks.onChildrenReordered.addListener((id, info) => note({event: "onChildrenReordered", id, info}));
chrome.bookmarks.onCreated.addListener((id, node) => note({event: "bookmarkCreated", id, type: node.type}));
chrome.history.onVisitRemoved.addListener((removed) => note({event: "onVisitRemoved", removed}));
chrome.history.onTitleChanged && chrome.history.onTitleChanged.addListener((changed) => note({event: "onTitleChanged", changed}));
chrome.cookies.onChanged.addListener((info) => {
  if (info.cookie.name.startsWith("summit-data")) note({event: "cookie", cause: info.cause, removed: info.removed, name: info.cookie.name});
});
// Renames downloads whose name starts with "rename-me" (asynchronously).
chrome.downloads.onDeterminingFilename.addListener((item, suggest) => {
  note({event: "onDeterminingFilename", filename: item.filename});
  if (!item.filename.startsWith("rename-me")) return;
  setTimeout(() => suggest({filename: "summit-data/renamed-" + item.filename, conflictAction: "uniquify"}), 200);
  return true;
});
// Answers a message after a delay: a pending sendResponse keeps the page.
chrome.runtime.onMessage.addListener((message, sender, sendResponse) => {
  if (message && message.delay) {
    setTimeout(() => sendResponse({waited: message.delay}), message.delay);
    return true;
  }
});
