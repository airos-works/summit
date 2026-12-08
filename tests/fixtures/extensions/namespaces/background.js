// Records the namespaces' events for the MCP evaluate checks (#393-#395).
self.events = [];
function record(name) {
    return (...args) => events.push({name, args: JSON.parse(JSON.stringify(args))});
}
const listen = (object, names, prefix) => {
    for (const name of names) {
        if (object && object[name] && object[name].addListener)
            object[name].addListener(record(prefix + '.' + name));
    }
};
listen(chrome.readingList, ['onEntryAdded', 'onEntryRemoved', 'onEntryUpdated'], 'readingList');
listen(chrome.fontSettings, ['onFontChanged', 'onDefaultFontSizeChanged', 'onDefaultFixedFontSizeChanged', 'onMinimumFontSizeChanged'], 'fontSettings');
listen(chrome.tts, ['onVoicesChanged'], 'tts');
listen(chrome.system && chrome.system.display, ['onDisplayChanged'], 'system.display');
if (self.browser && browser.browserSettings && browser.browserSettings.zoomFullPage)
    browser.browserSettings.zoomFullPage.onChange.addListener(record('browserSettings.zoomFullPage.onChange'));

// tts.speak with its utterance events, as a promise of the events.
self.speak = (text, options = {}) => new Promise((resolve) => {
    const seen = [];
    chrome.tts.speak(text, Object.assign({}, options, {
        onEvent(event) {
            seen.push(event.type + (event.charIndex !== undefined ? '@' + event.charIndex : ''));
            if (['end', 'interrupted', 'cancelled', 'error'].includes(event.type))
                resolve(seen);
        }
    }), () => { if (chrome.runtime.lastError) resolve(['lastError: ' + chrome.runtime.lastError.message]); });
});

// declarativeContent: the action is disabled except on pages the rule shows it for.
self.setUpRules = (host, selector) => new Promise((resolve) => {
    chrome.browserAction.disable();
    chrome.declarativeContent.onPageChanged.removeRules(undefined, () => {
        const conditions = [new chrome.declarativeContent.PageStateMatcher({pageUrl: {hostEquals: host}, css: selector ? [selector] : undefined})];
        chrome.declarativeContent.onPageChanged.addRules([{id: 'show', conditions, actions: [new chrome.declarativeContent.ShowAction()]}],
            (rules) => resolve(chrome.runtime.lastError ? 'lastError: ' + chrome.runtime.lastError.message : rules));
    });
});

async function checkDesktopRequests() {
    const capture = chrome.desktopCapture;
    const result = { canceledCallbacks: 0 };
    const ids = [];
    const canceled = () => {
        void chrome.runtime.lastError;
        ++result.canceledCallbacks;
    };
    for (const sources of [[], ['audio'], ['tab'], ['window', 'screen']]) {
        const id = capture.chooseDesktopMedia(sources, canceled);
        ids.push(id);
        capture.cancelChooseDesktopMedia(id);
        capture.cancelChooseDesktopMedia(id);
    }
    result.distinct = new Set(ids).size === ids.length && ids.every(Number.isSafeInteger);
    for (const [name, args] of [['badSource', [['unknown'], canceled]], ['missingCallback', [['screen']]]]) {
        try {
            const id = capture.chooseDesktopMedia(...args);
            capture.cancelChooseDesktopMedia(id);
            result[name] = false;
        } catch (error) {
            result[name] = !!error.message;
        }
    }
    await new Promise(resolve => setTimeout(resolve, 120));
    return result;
}
