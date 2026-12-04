// The frame's sender.documentId, as the worker saw it (runtime.getContexts must list it).
window.senderSeen = chrome.runtime.sendMessage({ from: 'frame' });
