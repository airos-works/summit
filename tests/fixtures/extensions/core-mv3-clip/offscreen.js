chrome.runtime.onMessage.addListener((message, sender, reply) => {
    if (message.target !== 'offscreen') return;
    readClipboard().then(reply);
    return true;
});
