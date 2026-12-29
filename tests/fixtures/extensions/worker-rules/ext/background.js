const dnr = chrome.declarativeNetRequest;
async function run(action) {
    if (action === "clear")
        await chrome.browsingData.remove({}, { cacheStorage: true, serviceWorkers: true });
    if (["set", "allow", "reset"].includes(action)) {
        const addRules = [];
        if (action !== "reset") {
            addRules.push({ id: 1, action: { type: "block" },
                condition: { tabIds: [-1], urlFilter: "worker-only" } });
            const condition = { urlFilter: "page-only" };
            if (action === "set")
                condition.excludedTabIds = [-1];
            addRules.push({ id: 2, action: { type: "block" }, condition });
            if (action === "allow")
                addRules.push({ id: 3, priority: 2, action: { type: "allow" },
                    condition: { tabIds: [-1], requestDomains: ["127.0.0.1"], urlFilter: "page-only" } });
        }
        await dnr.updateSessionRules({ removeRuleIds: [1, 2, 3], addRules });
    }
    const cache = await caches.open("worker-test");
    if (action === "set")
        await cache.put("https://example.invalid/marker", new Response("kept"));
    const marker = await cache.match("https://example.invalid/marker");
    return marker ? await marker.text() : "empty";
}
chrome.runtime.onMessage.addListener((action, sender, respond) => {
    if (action === "clear" && !sender.url?.startsWith(chrome.runtime.getURL("")))
        return false;
    run(action).then(respond, error => respond(String(error)));
    return true;
});
