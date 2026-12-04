// The extension's devtools_page: reports what devtools.* gives it.
const report = (kind, data) => browser.runtime.sendMessage({ fixture: "report", entry: Object.assign({ kind, time: Date.now() }, data) });
const devtools = chrome.devtools;
report("loaded", {
    tabId: devtools.inspectedWindow.tabId,
    theme: devtools.panels.themeName,
    hasElements: !!(devtools.panels.elements && devtools.panels.elements.onSelectionChanged),
    hasNetwork: typeof devtools.network.getHAR === "function",
});
devtools.panels.create("Fixture", "icon.png", "panel.html", (panel) => {
    report("created", { error: chrome.runtime.lastError ? chrome.runtime.lastError.message : null });
    panel.onShown.addListener((panelWindow) => {
        report("shown", {
            hasWindow: !!panelWindow,
            marker: panelWindow ? panelWindow.marker : null,
            title: panelWindow ? panelWindow.document.title : null,
        });
        // As React DevTools does: draw into the panel's document from here.
        if (panelWindow) panelWindow.document.getElementById("from-devtools-page").textContent = "drawn by the devtools page";
    });
    panel.onHidden.addListener(() => report("hidden", {}));
    // The panel's bar: a status bar button and the search field.
    const button = panel.createStatusBarButton("icon.png", "Fixture button", false);
    button.onClicked.addListener(() => report("button-clicked", {}));
    globalThis.fixtureButton = button;
    panel.onSearch.addListener((action, query) => report("search", { action, query }));
});
// Sidebar panes: an object in the Elements panel's side (the selection's tag
// once there is one), a page in the Sources panel's.
devtools.panels.elements.createSidebarPane("Fixture pane", (pane) => {
    globalThis.elementsPane = pane;
    report("pane-created", { error: chrome.runtime.lastError ? chrome.runtime.lastError.message : null,
        methods: ["setObject", "setExpression", "setPage", "setHeight"].filter((name) => typeof pane[name] === "function") });
    pane.onShown.addListener((paneWindow) => report("pane-shown", { hasWindow: !!paneWindow }));
    pane.onHidden.addListener(() => report("pane-hidden", {}));
    pane.setHeight("12ex");
    pane.setObject({ fixture: "sidebar pane", list: [1, 2, 3], nested: { answer: 42 } }, "Fixture object", () => report("pane-object", {}));
});
devtools.panels.sources.createSidebarPane("Fixture page pane", (pane) => {
    globalThis.sourcesPane = pane;
    pane.setPage("pane.html");
    pane.onShown.addListener((paneWindow) => report("sources-pane-shown", { marker: paneWindow ? paneWindow.marker : null }));
    pane.onHidden.addListener(() => report("sources-pane-hidden", {}));
});
devtools.inspectedWindow.onResourceAdded.addListener((resource) => report("resource-added", { url: resource.url, type: resource.type }));
devtools.inspectedWindow.onResourceContentCommitted.addListener((resource, content) => report("resource-committed", { url: resource.url, type: resource.type, content }));
devtools.panels.setThemeChangeHandler((theme) => report("theme-handler", { theme }));
devtools.performance.onProfilingStarted.addListener(() => report("profiling", { started: true }));
devtools.performance.onProfilingStopped.addListener(() => report("profiling", { started: false }));
devtools.network.onNavigated.addListener((url) => report("navigated", { url }));
devtools.network.onRequestFinished.addListener((entry) => {
    report("request", {
        url: entry && entry.request ? entry.request.url : null,
        status: entry && entry.response ? entry.response.status : null,
        hasGetContent: typeof entry.getContent === "function",
    });
    // The body of the page's script and style sheet (getContent).
    if (entry && entry.request && /(script\.js|style\.css)$/.test(entry.request.url))
        entry.getContent((content, encoding) => report("request-content", { url: entry.request.url, content, encoding }));
});
devtools.panels.elements.onSelectionChanged.addListener(() => {
    devtools.inspectedWindow.eval("$0 ? $0.tagName + (($0.id && '#' + $0.id) || '') : null", (result, error) => report("selection", { result, error }));
});
devtools.panels.onThemeChanged.addListener((theme) => report("theme", { theme }));
devtools.inspectedWindow.eval("document.title", (result, error) => report("eval-title", { result, error }));
devtools.inspectedWindow.eval("throw new Error('fixture failure')", (result, error) => report("eval-throw", { result, error }));
devtools.inspectedWindow.eval("({ answer: 42, list: [1, 2], nothing: null })", (result, error) => report("eval-object", { result, error }));
browser.devtools.inspectedWindow.eval("location.href").then((pair) => report("eval-promise", { pair }));

browser.runtime.onMessage.addListener((message) => {
    if (!message || message.fixture !== "ask") return undefined;
    const request = message.request || {};
    if (request.call === "eval")
        return new Promise((resolve) => devtools.inspectedWindow.eval(request.expression, request.options || {}, (result, error) => resolve({ result, error })));
    if (request.call === "getHAR")
        return new Promise((resolve) => devtools.network.getHAR((log) => resolve({
            version: log && log.version, creator: log && log.creator && log.creator.name,
            entries: log && log.entries ? log.entries.length : -1,
            urls: log && log.entries ? log.entries.slice(0, 5).map((entry) => entry.request.url) : [],
        })));
    if (request.call === "reload") {
        devtools.inspectedWindow.reload({ ignoreCache: !!request.ignoreCache });
        return Promise.resolve({ reloaded: true });
    }
    if (request.call === "openResource")
        return new Promise((resolve) => devtools.panels.openResource(request.url, request.line || 0, (result) => resolve({ result: result || null })));
    if (request.call === "resources")
        return new Promise((resolve) => devtools.inspectedWindow.getResources((resources) => resolve({
            resources: resources.map((resource) => ({ url: resource.url, type: resource.type })) })));
    // A resource's content (getContent), or a new one (setContent).
    const findResource = (url) => new Promise((resolve) => devtools.inspectedWindow.getResources((resources) => resolve(resources.find((resource) => resource.url === url))));
    if (request.call === "getContent")
        return findResource(request.url).then((resource) => resource
            ? new Promise((resolve) => resource.getContent((content, encoding) => resolve({ content, encoding, error: chrome.runtime.lastError ? chrome.runtime.lastError.message : null })))
            : { missing: request.url });
    if (request.call === "setContent")
        return findResource(request.url).then((resource) => resource
            ? new Promise((resolve) => resource.setContent(request.content, request.commit !== false, (error) => resolve({ error: error || null })))
            : { missing: request.url });
    if (request.call === "reloadWith") {
        devtools.inspectedWindow.reload({ userAgent: request.userAgent, injectedScript: request.injectedScript });
        return Promise.resolve({ reloaded: true });
    }
    if (request.call === "paneExpression")
        return new Promise((resolve) => elementsPane.setExpression(request.expression, "Expression", () => resolve({ done: true })));
    if (request.call === "button")
        return Promise.resolve(fixtureButton.update(request.iconPath, request.tooltipText, request.disabled) || { updated: true });
    if (request.call === "stubs")
        return devtools.recorder.registerRecorderExtensionPlugin({ stringify() {} }, "Fixture", "application/json")
            .then(() => devtools.recorder.createView("View", "panel.html"))
            .then(() => ({ createView: "resolved" }), (error) => ({ registered: true, createView: error.message,
                performance: typeof devtools.performance.onProfilingStarted.addListener,
                handlers: [typeof devtools.panels.setOpenResourceHandler, typeof devtools.panels.setThemeChangeHandler] }));
    if (request.call === "openResourceHandler") {
        devtools.panels.setOpenResourceHandler(request.set === false ? undefined : (resource, line) => report("open-resource", { url: resource.url, type: resource.type, line }));
        return Promise.resolve({ set: request.set !== false });
    }
    return Promise.resolve({ unknown: request.call });
});
