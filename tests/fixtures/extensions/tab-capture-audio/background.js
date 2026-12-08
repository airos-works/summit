const result = { events: [] };
chrome.tabCapture.onStatusChanged.addListener(({ tabId, status }) => result.events.push({ tabId, status }));

chrome.action.onClicked.addListener(async tab => {
    try {
        const page = new URL(tab.url);
        if (page.hostname !== '127.0.0.1' || page.pathname !== '/red')
            throw new Error('Select the loopback tone fixture');

        await chrome.offscreen.createDocument({
            url: 'receiver.html', reasons: ['USER_MEDIA'],
            justification: 'Measure generated tones in the selected loopback tab.'
        });
        const token = await chrome.tabCapture.getMediaStreamId({ targetTabId: tab.id });
        result.start = await chrome.runtime.sendMessage({ start: token });
    } catch (error) {
        result.error = String(error);
    }
});
