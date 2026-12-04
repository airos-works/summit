// chrome.debugger on Summit (WebExtensionContextAPIDebuggerHaiku.cpp). The MCP
// evaluate tool (extension: "debugger@summit.test") calls these; page.html is
// the page they act on.
globalThis.events = [];
// What content.js found in the page (dom.openOrClosedShadowRoot).
globalThis.contentReports = [];
chrome.runtime.onMessage.addListener((message) => { if (message && message.shadow !== undefined) contentReports.push(message); });
globalThis.detached = [];
chrome.debugger.onEvent.addListener((source, method, params) => {
    events.push({ tabId: source.tabId, method, params });
    if (events.length > 500) events.shift();
});
chrome.debugger.onDetach.addListener((source, reason) => detached.push({ tabId: source.tabId, reason }));
const call = (promise) => promise.then((value) => value === undefined ? "ok" : value, (error) => "error: " + error.message);
const send = (tabId, method, params = {}) => call(chrome.debugger.sendCommand({ tabId }, method, params));
globalThis.checks = {
    present: () => ({
        debugger: typeof chrome.debugger,
        methods: ["attach", "detach", "sendCommand", "getTargets"].filter((name) => typeof chrome.debugger[name] === "function"),
        tabGroupsColor: chrome.tabGroups.Color,
        dnr: [chrome.declarativeNetRequest.RuleActionType.MODIFY_HEADERS, chrome.declarativeNetRequest.HeaderOperation.SET,
            chrome.declarativeNetRequest.ResourceType.WEBSOCKET],
        getContexts: typeof chrome.runtime.getContexts,
    }),
    contexts: (filter = {}) => call(chrome.runtime.getContexts(filter)),
    targets: () => call(chrome.debugger.getTargets()),
    tabs: async () => (await chrome.tabs.query({})).map((tab) => ({ id: tab.id, url: tab.url })),
    attach: (tabId) => call(chrome.debugger.attach({ tabId }, "1.3")),
    attachTarget: (targetId) => call(chrome.debugger.attach({ targetId }, "1.3")),
    detach: (tabId) => call(chrome.debugger.detach({ tabId })),
    send,
    // As Claude's javascript tool sends it: REPL mode, by value, awaited.
    repl: (tabId, code) => send(tabId, "Runtime.evaluate", { expression: `x:{{${code}\n};break x}`, returnByValue: true, awaitPromise: true, replMode: true }),
    click: async (tabId, x, y) => [
        await send(tabId, "Input.dispatchMouseEvent", { type: "mouseMoved", x, y }),
        await send(tabId, "Input.dispatchMouseEvent", { type: "mousePressed", x, y, button: "left", buttons: 1, clickCount: 1 }),
        await send(tabId, "Input.dispatchMouseEvent", { type: "mouseReleased", x, y, button: "left", buttons: 0, clickCount: 1 }),
    ],
    type: async (tabId, text) => send(tabId, "Input.insertText", { text }),
    key: async (tabId, key, code, windowsVirtualKeyCode, text = "") => [
        await send(tabId, "Input.dispatchKeyEvent", { type: text ? "keyDown" : "rawKeyDown", key, code, windowsVirtualKeyCode, text }),
        await send(tabId, "Input.dispatchKeyEvent", { type: "keyUp", key, code, windowsVirtualKeyCode }),
    ],
    screenshot: async (tabId, params = { format: "png" }) => {
        const result = await send(tabId, "Page.captureScreenshot", params);
        if (typeof result === "string")
            return result;
        const image = await createImageBitmap(await (await fetch(`data:image/${params.format || "png"};base64,${result.data}`)).blob());
        return { width: image.width, height: image.height, bytes: result.data.length };
    },
    events: (prefix = "") => events.filter((event) => event.method.startsWith(prefix)),
    // A sign-in ending at a page of the extension itself, as Claude in Chrome's
    // (chrome-extension://ID/oauth_callback.html): auth.html sends the window
    // to its ?redirect= with ?code=42.
    signIn: (authPage) => call(chrome.identity.launchWebAuthFlow({
        url: `${authPage}?redirect=${encodeURIComponent(chrome.runtime.getURL("oauth_callback.html"))}`, interactive: true })),
    // A sign-in without interaction, as Claude in Chrome's after a restart
    // (silent.html loaded unseen; query as silent.html reads it). Ends at
    // identity.getRedirectURL("cb"), or at a page of the extension with
    // ownPage. Reports the answer, the time it took and whether the browser's
    // tabs changed (they must not).
    silentSignIn: async (silentPage, query = "", flow = {}, ownPage = false) => {
        const redirect = ownPage ? chrome.runtime.getURL("oauth_callback.html") : chrome.identity.getRedirectURL("cb");
        const tabsBefore = (await chrome.tabs.query({})).length;
        const started = Date.now();
        const result = await call(chrome.identity.launchWebAuthFlow({
            url: `${silentPage}?redirect=${encodeURIComponent(redirect)}&${query}`, interactive: false, ...flow }));
        return { result, ms: Date.now() - started, tabsChanged: (await chrome.tabs.query({})).length - tabsBefore };
    },
    // Chrome's favicon permission: the icon the browser shows for a page.
    favicon: async (pageUrl) => {
        const response = await fetch(chrome.runtime.getURL(`/_favicon/?pageUrl=${encodeURIComponent(pageUrl)}&size=32`)).catch((error) => error);
        if (!(response instanceof Response))
            return "error: " + response;
        if (!response.ok)
            return response.status;
        const image = await createImageBitmap(await response.blob());
        return { type: response.headers.get("content-type"), width: image.width, height: image.height };
    },
    // A dialog the page opens, answered with Page.handleJavaScriptDialog.
    dialog: async (tabId, kind, accept, promptText) => {
        events.length = 0;
        await send(tabId, "Runtime.evaluate", { expression: `setTimeout(() => { window.dialogResult = ${kind}("dialog from the fixture", "default"); }, 50); 0` });
        for (let i = 0; i < 50 && !events.some((event) => event.method === "Page.javascriptDialogOpening"); ++i)
            await new Promise((resolve) => setTimeout(resolve, 100));
        const opening = events.find((event) => event.method === "Page.javascriptDialogOpening");
        const handled = await send(tabId, "Page.handleJavaScriptDialog", { accept, promptText });
        await new Promise((resolve) => setTimeout(resolve, 300));
        const closed = events.find((event) => event.method === "Page.javascriptDialogClosed");
        const result = await send(tabId, "Runtime.evaluate", { expression: "window.dialogResult", returnByValue: true });
        return { opening: opening && opening.params, handled, closed: closed && closed.params, result: result.result };
    },
    clear: () => { events.length = 0; detached.length = 0; return "ok"; },
    // A session's command (flat sessions: a worker's, by sessionId).
    sendSession: (tabId, sessionId, method, params = {}) => call(chrome.debugger.sendCommand({ tabId, sessionId }, method, params)),
    // The full-page screenshot as extensions take it: the layout's size, a
    // viewport that tall, a capture beyond the view, the override cleared.
    // Reports the picture's size and the colour of rows down it (longpage.html
    // paints a band of a colour every 1000 CSS pixels).
    fullPage: async (tabId, mode = "metrics") => {
        const metrics = await send(tabId, "Page.getLayoutMetrics");
        if (typeof metrics === "string")
            return metrics;
        const size = metrics.cssContentSize || metrics.contentSize;
        const width = Math.ceil(size.width), height = Math.ceil(size.height);
        let shot;
        if (mode === "metrics") {
            const set = await send(tabId, "Emulation.setDeviceMetricsOverride", { width, height, deviceScaleFactor: 1, mobile: false });
            shot = await send(tabId, "Page.captureScreenshot", { format: "png", captureBeyondViewport: true });
            await send(tabId, "Emulation.clearDeviceMetricsOverride");
            if (typeof set === "string" && set.startsWith("error"))
                return { set };
        } else
            shot = await send(tabId, "Page.captureScreenshot", { format: "png", captureBeyondViewport: true, clip: { x: 0, y: 0, width, height, scale: 1 } });
        if (typeof shot === "string")
            return shot;
        globalThis.lastShot = shot.data;
        const image = await createImageBitmap(await (await fetch(`data:image/png;base64,${shot.data}`)).blob());
        const canvas = new OffscreenCanvas(image.width, image.height);
        const context = canvas.getContext("2d");
        context.drawImage(image, 0, 0);
        const rows = [];
        for (let y = 500; y < image.height; y += 1000) {
            const [r, g, b] = context.getImageData(Math.floor(image.width / 2), y, 1, 1).data;
            rows.push(`${y}:${r},${g},${b}`);
        }
        return { layout: { width, height, viewport: metrics.cssLayoutViewport }, width: image.width, height: image.height, bytes: shot.data.length, rows };
    },
    // Fetch interception: requests matching pattern are paused; "fulfill"
    // answers them with body, "modify" sends them on with a header, "fail"
    // fails them. Each paused request is logged in globalThis.paused.
    intercept: async (tabId, pattern, action = "fulfill", body = "replaced by the debugger", stage = "Request") => {
        globalThis.paused = [];
        globalThis.interception = { tabId, action, body };
        return send(tabId, "Fetch.enable", { patterns: [{ urlPattern: pattern, requestStage: stage }] });
    },
    stopIntercepting: (tabId) => { globalThis.interception = null; return send(tabId, "Fetch.disable"); },
    // The page's fetch() of a URL: its status and text.
    pageFetch: (tabId, url) => send(tabId, "Runtime.evaluate", {
        expression: `fetch(${JSON.stringify(url)}, { cache: "no-store" }).then(async (r) => r.status + " " + await r.text(), (e) => "failed: " + e.message)`,
        awaitPromise: true, returnByValue: true }),
};
// Answers Fetch.requestPaused as checks.intercept() set up.
chrome.debugger.onEvent.addListener(async (source, method, params) => {
    const setup = globalThis.interception;
    if (method !== "Fetch.requestPaused" || !setup || source.tabId !== setup.tabId)
        return;
    paused.push({ url: params.request.url, resourceType: params.resourceType, requestId: params.requestId, status: params.responseStatusCode });
    let result;
    if (setup.action === "fulfill")
        result = await send(source.tabId, "Fetch.fulfillRequest", { requestId: params.requestId, responseCode: 200,
            responseHeaders: [{ name: "Content-Type", value: "text/plain" }, { name: "Access-Control-Allow-Origin", value: "*" }], body: btoa(setup.body) });
    else if (setup.action === "modify")
        result = await send(source.tabId, "Fetch.continueRequest", { requestId: params.requestId,
            headers: Object.entries(params.request.headers).map(([name, value]) => ({ name, value })).concat([{ name: "X-Fixture", value: "1" }]) });
    else if (setup.action === "fail")
        result = await send(source.tabId, "Fetch.failRequest", { requestId: params.requestId, errorReason: "BlockedByClient" });
    else
        result = await send(source.tabId, params.responseStatusCode ? "Fetch.continueResponse" : "Fetch.continueRequest", { requestId: params.requestId });
    paused[paused.length - 1].result = result;
});
