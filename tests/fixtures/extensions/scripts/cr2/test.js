globalThis.T = {
    async background() { try { return await chrome.runtime.sendMessage('which'); } catch (e) { return 'error: ' + e.message; } },
    async managed() { try { return JSON.stringify(await chrome.storage.managed.get()); } catch (e) { return 'error: ' + e.message; } },
};
