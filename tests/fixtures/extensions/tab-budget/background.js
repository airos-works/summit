// Install with one page open on a Linux VM with a four-page budget. Leave
// that page and the last tab of the new window selected.
chrome.runtime.onInstalled.addListener(async () => {
    let windowId;
    const ids = [];
    const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
    const check = async expected => {
        // A discarded page is replaced by a placeholder with its own ID.
        const tabs = await chrome.tabs.query({ windowId });
        const live = tabs.filter(tab => !tab.discarded).map(tab => tab.id);
        if (tabs.length !== ids.length || tabs.find(tab => tab.active)?.id !== ids.at(-1)
            || live.length !== expected.length || !expected.every(id => live.includes(id)))
            throw new Error(JSON.stringify({ expected, live, tabs }));
    };
    try {
        windowId = (await chrome.windows.create({ url: 'about:blank' })).id;
        ids.push((await chrome.tabs.query({ windowId }))[0].id);
        for (let i = 1; i < 8; ++i)
            ids.push((await chrome.tabs.create({ windowId, active: true, url: 'about:blank' })).id);
        const protectedIds = ids.slice(0, 3);
        for (const id of protectedIds)
            await chrome.tabs.update(id, { autoDiscardable: false });
        await wait(5000);
        await check(ids);
        // Query between waits so the worker stays awake across the grace period.
        await wait(15000);
        await chrome.tabs.query({ windowId });
        await wait(15000);
        await check([...protectedIds, ids.at(-1)]);
        // Five protected views, one over budget. Releasing one suffices.
        await chrome.tabs.update(ids[0], { autoDiscardable: true });
        await wait(1000);
        await check([...protectedIds.slice(1), ids.at(-1)]);
        console.log('[tab-budget] passed');
    } catch (error) {
        console.error('[tab-budget] failed', error.message);
    } finally {
        if (windowId !== undefined)
            await chrome.windows.remove(windowId);
    }
});
