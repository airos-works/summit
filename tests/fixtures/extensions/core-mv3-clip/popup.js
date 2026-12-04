readClipboard().then(result => chrome.storage.local.set({ popup: result }));
