chrome.action.onClicked.addListener(async () => {
    const { warm } = await chrome.storage.local.get('warm');
    await chrome.storage.local.set({ warm: !warm });
    await chrome.action.setBadgeText({ text: !warm ? 'ON' : '' });
});

// Version 2 requests tabs on update. Confirm that the worker can find
// the sender without passing any browsing data back to the test page.
chrome.runtime.onMessage.addListener((message, sender, reply) => {
    if (message !== 'reading-light-check') return;
    async function check() {
        const { os } = await chrome.runtime.getPlatformInfo();
        if (!chrome.runtime.getManifest().permissions.includes('tabs')) return os;
        const tabs = await chrome.tabs.query({ active: true });
        const found = tabs.some(tab => tab.id === sender.tab.id && tab.url === sender.tab.url && !tab.incognito);
        return os + (found ? ' active tab' : ' missing tab');
    }
    check().then(reply, () => reply('worker error'));
    return true;
});
