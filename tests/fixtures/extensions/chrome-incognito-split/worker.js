const instance = crypto.randomUUID();

chrome.runtime.onMessage.addListener((message, sender, reply) => {
    async function snapshot() {
        if (typeof message.save === 'string')
            await chrome.storage.local.set({ value: message.save });
        const [windows, tabs, stores, allowed] = await Promise.all([
            chrome.windows.getAll(), chrome.tabs.query({}), chrome.cookies.getAllCookieStores(),
            new Promise(resolve => chrome.extension.isAllowedIncognitoAccess(resolve))
        ]);
        return {
            private: chrome.extension.inIncognitoContext,
            instance,
            saved: (await chrome.storage.local.get('value')).value,
            windows: windows.map(window => window.incognito),
            tabs: tabs.map(tab => tab.incognito),
            cookieStores: stores.map(store => store.id),
            allowed
        };
    }
    snapshot().then(reply, error => reply({ error: String(error) }));
    return true;
});
