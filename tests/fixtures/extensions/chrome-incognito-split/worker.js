const instance = crypto.randomUUID();

chrome.runtime.onMessage.addListener((message, sender, reply) => {
    async function snapshot() {
        if (typeof message.save === 'string')
            await chrome.storage.local.set({ value: message.save });
        const windows = await chrome.windows.getAll();
        return {
            private: chrome.extension.inIncognitoContext,
            instance,
            saved: (await chrome.storage.local.get('value')).value,
            windows: windows.map(window => window.incognito)
        };
    }
    snapshot().then(reply, error => reply({ error: String(error) }));
    return true;
});
