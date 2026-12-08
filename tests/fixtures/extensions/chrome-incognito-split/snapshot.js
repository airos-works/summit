// Open page.html?visit=regular, then ?visit=private in an approved private
// window. The extension settings are shared. Each window keeps its own DOM marker.
(async () => {
    const visit = new URLSearchParams(location.search).get("visit");
    if (!visit) {
        if (!location.search) {
            const worker = await chrome.runtime.sendMessage({});
            const result = { private: chrome.extension.inIncognitoContext, visit: localStorage.getItem("visit"), worker };
            document.querySelector("pre").textContent = JSON.stringify(result, null, 2);
        }
        return;
    }
    const worker = await chrome.runtime.sendMessage({});
    const previousDOM = localStorage.getItem("visit");
    localStorage.setItem("visit", visit);
    const previousSettings = {};
    for (const name of ["local", "session", "sync"]) {
        const area = chrome.storage[name];
        previousSettings[name] = (await area.get("visit")).visit ?? null;
        await area.set({ visit });
    }
    const scopes = (await navigator.serviceWorker.getRegistrations()).map(registration => registration.scope);
    const result = { visit, private: chrome.extension.inIncognitoContext, previousDOM, previousSettings, worker, scopes };
    document.querySelector("pre").textContent = JSON.stringify(result, null, 2);
})().catch(error => {
    document.querySelector("pre").textContent = String(error);
});
