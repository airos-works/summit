// Records what the browser's own parts report, for evaluate {extension}.
const log = [];
globalThis.uiLog = log;
const note = (name, ...args) => log.push([name, JSON.parse(JSON.stringify(args ?? null))]);

browser.runtime.onInstalled.addListener(() => {
  const item = (id, title, contexts, extra = {}) =>
    browser.menus.create({ id, title, contexts, ...extra }, () => browser.runtime.lastError && note("createError", id, browser.runtime.lastError.message));
  item("action-1", "Action item", ["action"], { icons: { 16: "red.png" } });
  item("action-radio-a", "Radio A", ["action"], { type: "radio", checked: true });
  item("action-radio-b", "Radio B", ["action"], { type: "radio" });
  item("page-action-1", "Page action item", ["page_action"]);
  item("tab-1", "Tab item", ["tab"]);
  item("tools-1", "Tools item", ["tools_menu"]);
  item("bookmark-1", "Bookmark item", ["bookmark"]);
  item("page-1", "Page item (tab view only)", ["page"], { viewTypes: ["tab"] });
  item("page-popup", "Page item (popup view only)", ["page"], { viewTypes: ["popup"] });
  item("frame-1", "Frame item", ["frame"]);
});

browser.menus.onClicked.addListener((info, tab) => note("menus.onClicked", info, tab && tab.id));
browser.menus.onShown.addListener((info, tab) => {
  note("menus.onShown", info.contexts, info.menuIds);
  // A page's menu: its details, and the element getTargetElement finds in that frame.
  if (info.targetElementId === undefined || !tab)
    return;
  const { pageUrl, frameUrl, frameId, viewType, targetElementId } = info;
  note("menus.onShown.page", { pageUrl, frameUrl, frameId, viewType, hasTarget: targetElementId !== undefined });
  browser.tabs.sendMessage(tab.id, { target: targetElementId }, { frameId: frameId ?? 0 })
    .then((found) => note("menus.getTargetElement", found), (e) => note("menus.getTargetElement", "error " + e.message));
});
browser.menus.onHidden.addListener(() => note("menus.onHidden"));
browser.action.onClicked.addListener((tab, info) => note("action.onClicked", tab && tab.id, info));
browser.pageAction.onClicked.addListener((tab, info) => note("pageAction.onClicked", tab && tab.id, info));
browser.action.onUserSettingsChanged?.addListener((settings) => note("action.onUserSettingsChanged", settings));
browser.omnibox.onInputStarted.addListener(() => note("omnibox.onInputStarted"));
browser.omnibox.onInputChanged.addListener((text, suggest) => {
  note("omnibox.onInputChanged", text);
  suggest([
    { content: "first " + text, description: "First <match>" + text + "</match> <dim>dim</dim>", deletable: true },
    { content: "https://example.com/" + text, description: "<url>example.com/" + text + "</url>" },
  ]);
});
browser.omnibox.onInputEntered.addListener((text, disposition) => note("omnibox.onInputEntered", text, disposition));
browser.omnibox.onInputCancelled.addListener(() => note("omnibox.onInputCancelled"));
browser.omnibox.onDeleteSuggestion?.addListener((text) => note("omnibox.onDeleteSuggestion", text));
browser.omnibox.setDefaultSuggestion({ description: "Search the fixture for <match>%s</match>" });
browser.notifications.onClosed.addListener((id, byUser) => note("notifications.onClosed", id, byUser));
browser.notifications.onClicked.addListener((id) => note("notifications.onClicked", id));
browser.notifications.onButtonClicked.addListener((id, index) => note("notifications.onButtonClicked", id, index));
browser.notifications.onShown?.addListener((id) => note("notifications.onShown", id));
browser.theme.onUpdated.addListener((info) => note("theme.onUpdated", Object.keys(info.theme?.colors ?? {}).length));
