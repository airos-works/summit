'use strict';
globalThis.kind = 'scripts';
globalThis.T = {
    async register() {
        if (!browser.contentScripts) return 'no contentScripts';
        try {
            const registered = await browser.contentScripts.register({matches: ['http://localhost/plain.html'], js: [{code: 'document.documentElement.dataset.ff3 = "ran"'}]});
            return typeof registered.unregister;
        } catch (error) { return 'error: ' + error.message; }
    },
    async commands() { return (await browser.commands.getAll()).map(c => c.name + '=' + (c.shortcut || '')); },
    environment() { return [typeof document, location.href]; },
    isolated() { return [crossOriginIsolated, typeof SharedArrayBuffer]; },
};
