// check.html asks; the worker makes the offscreen document (reason CLIPBOARD), which reads.
chrome.runtime.onMessage.addListener((message, sender, reply) => {
    if (message.ask !== 'offscreen') return;
    chrome.offscreen.createDocument({ url: 'offscreen.html', reasons: ['CLIPBOARD'], justification: 'Reads the clipboard for the test.' })
        .catch(() => {})
        .then(() => chrome.runtime.sendMessage({ target: 'offscreen' }))
        .then(reply, error => reply({ error: String(error) }));
    return true;
});
