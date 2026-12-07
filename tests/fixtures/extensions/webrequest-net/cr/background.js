'use strict';
// Chrome-family fixture. Results in globalThis.results for evaluate {extension}.
const results = globalThis.results = { events: [], seenHeaders: {} };
chrome.webRequest.onActionIgnored.addListener(details => {
  results.events.push({ event: 'onActionIgnored', ...details });
});
const port = 8903;
const all = { urls: ['<all_urls>'] };
const query = (url, key) => new URL(url).searchParams.get(key);

for (const name of ['onBeforeRequest', 'onBeforeSendHeaders', 'onSendHeaders', 'onHeadersReceived', 'onResponseStarted', 'onBeforeRedirect', 'onCompleted', 'onErrorOccurred']) {
  const extra = name === 'onBeforeSendHeaders' || name === 'onSendHeaders' ? ['requestHeaders', 'extraHeaders']
    : name === 'onHeadersReceived' || name === 'onResponseStarted' || name === 'onCompleted' ? ['responseHeaders', 'extraHeaders']
    : name === 'onBeforeRequest' ? ['requestBody'] : [];
  chrome.webRequest[name].addListener(details => {
    if (results.events.length < 600)
      results.events.push(Object.assign({ event: name }, details));
  }, all, extra);
}

chrome.webRequest.onBeforeRequest.addListener(details => {
  if (query(details.url, 'block'))
    return { cancel: true };
  return undefined;
}, { urls: ['http://127.0.0.1/*', 'ws://127.0.0.1/*'] }, ['blocking']);

chrome.webRequest.onBeforeSendHeaders.addListener(details => {
  const headers = details.requestHeaders;
  results.seenHeaders[details.url] = headers.map(h => h.name.toLowerCase() + '=' + h.value);
  if (query(details.url, 'setcookie')) {
    const cookie = headers.find(h => h.name.toLowerCase() === 'cookie');
    if (cookie) cookie.value = 'ext=1'; else headers.push({ name: 'Cookie', value: 'ext=1' });
    return { cancel: false, requestHeaders: headers };
  }
  if (query(details.url, 'removecookie'))
    return { requestHeaders: headers.filter(h => h.name.toLowerCase() !== 'cookie') };
  if (query(details.url, 'encoding')) {
    const encoding = headers.find(h => h.name.toLowerCase() === 'accept-encoding');
    if (encoding) encoding.value = 'identity';
    return { requestHeaders: headers };
  }
  if (details.type === 'websocket') {
    headers.push({ name: 'X-From-Extension', value: 'ws-header' });
    return { requestHeaders: headers };
  }
  return undefined;
}, { urls: ['http://127.0.0.1/*', 'ws://127.0.0.1/*'] }, ['blocking', 'requestHeaders', 'extraHeaders']);

chrome.webRequest.onHeadersReceived.addListener(details => {
  if (query(details.url, 'hrredirect'))
    return { redirectUrl: `http://127.0.0.1:${port}/page.html?from=headersreceived` };
  if (details.url.includes('/resp-headers')) {
    results.seenHeaders['resp:' + details.url] = details.responseHeaders.map(h => h.name.toLowerCase() + '=' + h.value);
    return { responseHeaders: details.responseHeaders.concat([{ name: 'X-Listener', value: 'from-listener' }]) };
  }
  if (query(details.url, 'cachehr')) {
    return { responseHeaders: details.responseHeaders.concat([{ name: 'X-Cache-Listener', value: '1' }]) };
  }
  return undefined;
}, { urls: ['http://127.0.0.1/*'] }, ['blocking', 'responseHeaders', 'extraHeaders']);

globalThis.ownFetch = (path) => fetch(`http://127.0.0.1:${port}${path}`).then(r => r.status, e => 'error:' + e.message);
globalThis.byUrl = (part, event) => results.events.filter(e => e.url.includes(part) && (!event || e.event === event));

globalThis.checkRestrictedPorts = () => {
  const paths = new Map([['GET', 'xmlhttprequest'], ['POST', 'xmlhttprequest'], ['image', 'image'], ['frame', 'sub_frame']]);
  const phases = ['onBeforeRequest', 'onBeforeSendHeaders', 'onSendHeaders', 'onErrorOccurred'];
  const control = results.events.find(e => e.url?.endsWith('/echo?restricted-port-control') && e.event === 'onCompleted');
  if (!control) throw Error('control request is missing');
  const ids = new Set();
  for (const [path, type] of paths) {
    const events = results.events.filter(e => e.url === 'http://127.0.0.1:1/restricted-port/' + path);
    if (events.length !== phases.length) throw Error(path + ' event count ' + events.length);
    const first = events[0];
    for (const [index, event] of events.entries()) {
      if (event.event !== phases[index] || event.type !== type || event.requestId !== first.requestId
          || event.tabId !== control.tabId || event.method !== (path === 'POST' ? 'POST' : 'GET'))
        throw Error(path + ' unexpected event ' + event.event);
      if (path === 'frame' ? event.parentFrameId !== control.frameId || event.frameId === control.frameId
          : event.frameId !== control.frameId || event.documentId !== control.documentId)
        throw Error(path + ' unexpected frame or document');
    }
    if (events.at(-1).error !== 'net::ERR_UNSAFE_PORT' || ids.has(first.requestId))
      throw Error(path + ' unexpected error or reused request ID');
    ids.add(first.requestId);
  }
  const redirected = 'http://127.0.0.1:1/restricted-port/redirected';
  const source = results.events.filter(e => e.url?.endsWith('/restricted-port-redirect'));
  const target = results.events.filter(e => e.url === redirected);
  const phasesAtSource = ['onBeforeRequest', 'onBeforeSendHeaders', 'onSendHeaders', 'onHeadersReceived', 'onBeforeRedirect'];
  if (source.length !== phasesAtSource.length || source.some((e, i) => e.event !== phasesAtSource[i])
      || source.at(-1).statusCode !== 302 || source.at(-1).redirectUrl !== redirected)
    throw Error('wrong redirect events at the source');
  if ([...source, ...target].some(e => e.requestId !== source[0].requestId))
    throw Error('redirect changed the request ID');
  if (target.length !== phases.length || target.some((e, i) => e.event !== phases[i])
      || target.at(-1).error !== 'net::ERR_UNSAFE_PORT')
    throw Error('wrong restricted redirect failure');
  return 'passed';
};
