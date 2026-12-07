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
