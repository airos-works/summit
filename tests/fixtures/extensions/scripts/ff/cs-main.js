'use strict';
// Firefox content-script checks; results land on <html data-*> for the page.
const root = document.documentElement;
const record = (key, value) => { root.dataset[key] = typeof value === 'string' ? value : JSON.stringify(value); };
const kind = location.href === 'about:blank' ? 'blank' : location.href === 'about:srcdoc' ? 'srcdoc' : location.protocol.replace(':', '');
record('csMain', kind);

if (window === window.top) {
    record('lastErrorInRuntime', 'lastError' in browser.runtime);
    record('helpers', [typeof cloneInto, typeof exportFunction, typeof createObjectIn, typeof XPCNativeWrapper, typeof window.wrappedJSObject].join(','));
    try {
        const page = window.wrappedJSObject;
        const results = {};
        results.answer = page.pageValue && page.pageValue.answer;
        results.nested = page.pageValue && page.pageValue.nested.list.length;
        results.call = typeof page.pageAdd === 'function' ? page.pageAdd(2, 3) : 'no function';
        results.passed = page.pageTake ? page.pageTake({a: 1}) : 'no function';
        results.docTitle = document.wrappedJSObject ? document.wrappedJSObject.title : 'no document.wrappedJSObject';
        const heading = document.getElementById('h');
        results.expando = heading && heading.wrappedJSObject ? heading.wrappedJSObject.pageExpando : 'no node.wrappedJSObject';
        results.xpc = typeof XPCNativeWrapper === 'function' && XPCNativeWrapper.unwrap ? typeof XPCNativeWrapper.unwrap(window).pageAdd : 'none';
        record('wrapped', results);
    } catch (error) {
        record('wrapped', 'error: ' + error.message);
    }
    (async () => {
        const out = {};
        try { out.reject = await browser.runtime.sendMessage({type: 'reject'}); } catch (error) { out.reject = 'rejected: ' + error.message; }
        try { out.echo = await browser.runtime.sendMessage({type: 'echo', value: 7}); } catch (error) { out.echo = 'error: ' + error.message; }
        try { out.none = String(await browser.runtime.sendMessage({type: 'none'})); } catch (error) { out.none = 'error: ' + error.message; }
        try { out.war = await (await fetch(browser.runtime.getURL('war.json'))).json(); } catch (error) { out.war = 'error: ' + error.message; }
        try { out.inner = await (await fetch(browser.runtime.getURL('inner.json'))).json(); } catch (error) { out.inner = 'error: ' + error.message; }
        try { out.module = (await import(browser.runtime.getURL('mod.js'))).value; } catch (error) { out.module = 'error: ' + error.message; }
        try { out.contentFetch = typeof content === 'object' && content.fetch ? (await content.fetch(location.href)).status : 'no content.fetch'; } catch (error) { out.contentFetch = 'error: ' + error.message; }
        try { out.crossFetch = (await fetch('http://127.0.0.1:8905/plain.html')).status; } catch (error) { out.crossFetch = 'error: ' + error.message; }
        out.url = browser.runtime.getURL('');
        if (location.pathname.endsWith('plain.html')) {
            const frame = document.createElement('iframe');
            frame.src = browser.runtime.getURL('frame.html');
            await new Promise(resolve => { frame.onload = resolve; document.body.append(frame); });
            try { out.frameReply = await browser.runtime.sendMessage({type: 'frame'}); } catch (error) { out.frameReply = 'error: ' + error.message; }
        }
        record('messages', out);
    })();
}
