// The old version must still be able to save state after the event (#481).
const log = result => console.log('[update-notice]', JSON.stringify(result));
browser.runtime.onUpdateAvailable.addListener(async details => {
    try {
        await browser.storage.local.set({ updateVersion: details.version });
        const saved = await browser.storage.local.get('updateVersion');
        log({ details, saved });
    } catch (error) {
        log({ error: String(error) });
    }
});

if (browser.runtime.id !== 'update-notice@summit.test')
    browser.runtime.requestUpdateCheck().then(log, error => log({ error: String(error) }));
