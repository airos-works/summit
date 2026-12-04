'use strict';
// Firefox-family fixture: StreamFilter, getSecurityInfo, details fields.
// Results are kept in globalThis.results for evaluate {extension}.
const results = globalThis.results = { events: [], filters: {}, security: {} };
const port = 8903;
const filter = { urls: ['http://127.0.0.1/*', 'https://*/*', 'ws://127.0.0.1/*'] };
const query = (url, key) => new URL(url).searchParams.get(key);

for (const name of ['onBeforeRequest', 'onBeforeSendHeaders', 'onSendHeaders', 'onHeadersReceived', 'onResponseStarted', 'onBeforeRedirect', 'onCompleted', 'onErrorOccurred']) {
  browser.webRequest[name].addListener(details => {
    if (results.events.length < 400)
      results.events.push(Object.assign({ event: name }, details, { requestHeaders: undefined, responseHeaders: undefined }));
  }, filter);
}

function rewrite(details, mode) {
  const filter = browser.webRequest.filterResponseData(details.requestId);
  const record = results.filters[mode] = { status: [], chunks: 0, bytes: 0, error: null };
  const decoder = new TextDecoder('utf-8'), encoder = new TextEncoder();
  let text = '';
  filter.onstart = () => record.status.push('start:' + filter.status);
  filter.ondata = event => {
    record.chunks++;
    record.bytes += event.data.byteLength;
    if (mode === 'replace') {
      text += decoder.decode(event.data, { stream: true });
    } else if (mode === 'disconnect') {
      filter.write(encoder.encode('<!-- prefix -->'));
      filter.write(event.data);
      filter.disconnect();
      record.status.push('disconnected:' + filter.status);
    } else if (mode === 'closeearly') {
      filter.write(encoder.encode('<p id="t">CLOSED EARLY</p>'));
      filter.close();
      record.status.push('closed:' + filter.status);
    } else if (mode === 'passthrough') {
      if (record.chunks === 1) {
        filter.suspend();
        record.status.push('suspended:' + filter.status);
        setTimeout(() => { filter.resume(); record.status.push('resumed:' + filter.status); }, 300);
      }
      filter.write(event.data);
    }
  };
  filter.onstop = () => {
    record.status.push('stop:' + filter.status);
    if (mode === 'replace') {
      text += decoder.decode();
      filter.write(encoder.encode(text.replace('ORIGINAL TEXT', 'FILTERED BY STREAMFILTER')));
    }
    if (mode === 'replace' || mode === 'passthrough')
      filter.close();
  };
  filter.onerror = () => { record.error = filter.error; record.status.push('error:' + filter.status); };
}

browser.webRequest.onBeforeRequest.addListener(details => {
  const mode = query(details.url, 'filter');
  if (mode)
    rewrite(details, mode);
  if (query(details.url, 'upgrade'))
    return { upgradeToSecure: true };
  return {};
}, { urls: ['http://127.0.0.1/*'] }, ['blocking']);

// Firefox lets onBeforeSendHeaders redirect.
browser.webRequest.onBeforeSendHeaders.addListener(details => {
  if (query(details.url, 'bshredirect'))
    return { redirectUrl: `http://127.0.0.1:${port}/page.html?from=bsh` };
  return {};
}, { urls: ['http://127.0.0.1/*'] }, ['blocking', 'requestHeaders']);

browser.webRequest.onHeadersReceived.addListener(async details => {
  if (details.url.startsWith('https:')) {
    try {
      results.security[details.url] = await browser.webRequest.getSecurityInfo(details.requestId, { certificateChain: true, rawDER: false });
    } catch (e) {
      results.security[details.url] = 'error:' + e.message;
    }
  }
  return {};
}, { urls: ['https://*/*'] }, ['blocking']);

globalThis.invalidFilter = () => new Promise(resolve => {
  const f = browser.webRequest.filterResponseData('987654321');
  f.onerror = () => resolve('onerror:' + f.error + ':' + f.status);
  setTimeout(() => resolve('no error, status ' + f.status), 3000);
});
globalThis.byUrl = (part, event) => results.events.filter(e => e.url.includes(part) && (!event || e.event === event));
