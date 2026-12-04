self.kind = 'worker'; chrome.runtime.onMessage.addListener((m, s, r) => { r({kind: self.kind}); });
