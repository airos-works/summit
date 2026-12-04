// An extension page shown in an iframe of a web page: the content script of
// that tab must reach it with runtime.sendMessage (#369).
browser.runtime.onMessage.addListener((message, sender) => {
    if (message && message.type === 'frame')
        return Promise.resolve({fromFrame: true, senderFrameId: sender.frameId});
    return undefined;
});
