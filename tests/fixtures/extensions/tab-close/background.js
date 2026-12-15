// The first tab is active. Only the last should become active when its
// neighbours close together. Keep the test inside tabs it created itself.
chrome.runtime.onInstalled.addListener(async () => {
    const ids = [];
    const events = [];
    const removed = id => { if (ids.includes(id)) events.push(['removed', id]); };
    const activated = ({ tabId }) => { if (ids.includes(tabId)) events.push(['active', tabId]); };
    try {
        for (let i = 0; i < 6; ++i)
            ids.push((await chrome.tabs.create({ active: false })).id);
        await chrome.tabs.update(ids[0], { active: true });
        await new Promise(resolve => setTimeout(resolve, 250));
        chrome.tabs.onRemoved.addListener(removed);
        chrome.tabs.onActivated.addListener(activated);
        const closing = ids.slice(0, -1);
        await chrome.tabs.remove(closing);
        await new Promise(resolve => setTimeout(resolve, 500));
        const remaining = (await chrome.tabs.query({})).filter(tab => ids.includes(tab.id));
        const expected = closing.map(id => ['removed', id]).concat([['active', ids.at(-1)]]);
        if (JSON.stringify(events) !== JSON.stringify(expected) || remaining.length !== 1
            || remaining[0].id !== ids.at(-1) || !remaining[0].active)
            throw new Error(JSON.stringify({ events, expected, remaining }));
        console.log('[tab-close] passed');
    } catch (error) {
        console.error('[tab-close] failed', error.message);
    } finally {
        chrome.tabs.onRemoved.removeListener(removed);
        chrome.tabs.onActivated.removeListener(activated);
        const cleanup = (await chrome.tabs.query({})).filter(tab => ids.includes(tab.id));
        if (cleanup.length)
            await chrome.tabs.remove(cleanup.map(tab => tab.id));
    }
});
