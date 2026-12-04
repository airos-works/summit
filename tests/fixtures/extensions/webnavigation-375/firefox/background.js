// #375 fixture: webNavigation with no host permissions. Every event is kept in
// self.events; the test reads it with the MCP evaluate tool, e.g.
//   JSON.stringify(events.filter(e => e.url.includes(':8903/')))
self.events = [];
const names = ['onBeforeNavigate', 'onCommitted', 'onDOMContentLoaded', 'onCompleted', 'onErrorOccurred',
    'onHistoryStateUpdated', 'onReferenceFragmentUpdated', 'onCreatedNavigationTarget'];
for (const name of names) {
    browser.webNavigation[name].addListener(details => {
        self.events.push({ event: name, ...details });
    });
}

// cidrBlocks (Chrome 123): only loads from 127.0.0.0/8 and ::1.
self.cidrEvents = [];
try {
    browser.webNavigation.onCompleted.addListener(details => {
        self.cidrEvents.push(details.url);
    }, { url: [{ cidrBlocks: ['127.0.0.0/8', '::1/128'] }] });
    self.cidrAccepted = true;
} catch (e) {
    self.cidrAccepted = String(e);
}
try {
    browser.webNavigation.onCompleted.addListener(() => {}, { url: [{ cidrBlocks: ['300.1.2.3/8'] }] });
    self.badCidrAccepted = true;
} catch (e) {
    self.badCidrAccepted = String(e);
}

// getFrame({documentId}) and getAllFrames for the tab of the last onCompleted
// main-frame event: self.frameChecks after calling checkFrames().
self.checkFrames = async () => {
    const top = [...self.events].reverse().find(e => e.event === 'onCompleted' && e.frameId === 0);
    const all = await browser.webNavigation.getAllFrames({ tabId: top.tabId });
    const byDocument = await Promise.all(all.map(frame => browser.webNavigation.getFrame({ documentId: frame.documentId })));
    let badDocument;
    try {
        badDocument = await browser.webNavigation.getFrame({ documentId: '00000000-0000-4000-8000-000000000000' });
    } catch (e) {
        badDocument = 'threw: ' + e.message;
    }
    self.frameChecks = { all, byDocument, badDocument };
    return self.frameChecks;
};
