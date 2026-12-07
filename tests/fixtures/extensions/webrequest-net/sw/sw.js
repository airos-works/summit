'use strict';
// MV3 service worker: cancels ?swblock=1, answers /auth with user:pass.
self.loadedAt = Date.now();
self.authCalls = [];
self.authEvents = [];
const authFilter = { urls: ['http://127.0.0.1/auth*'] };
for (const name of ['onHeadersReceived', 'onResponseStarted', 'onCompleted']) {
  chrome.webRequest[name].addListener(details => {
    const marker = details.responseHeaders?.find(header => header.name.toLowerCase() === 'x-challenge-marker');
    self.authEvents.push({ name, requestId: details.requestId, status: details.statusCode, marker: marker?.value });
  }, authFilter, name === 'onHeadersReceived' ? ['responseHeaders'] : []);
}
chrome.webRequest.onAuthRequired.addListener(details => {
  self.authEvents.push({ name: 'observedAuth', requestId: details.requestId, status: details.statusCode });
}, authFilter);
chrome.webRequest.onBeforeRequest.addListener(details => {
  if (new URL(details.url).searchParams.get('swblock'))
    return { cancel: true };
  return undefined;
}, { urls: ['http://127.0.0.1/*'] }, ['blocking']);
chrome.webRequest.onAuthRequired.addListener((details, callback) => {
  self.authCalls.push({ url: details.url, realm: details.realm, scheme: details.scheme, isProxy: details.isProxy, statusCode: details.statusCode });
  self.authEvents.push({ name: 'answeredAuth', requestId: details.requestId, status: details.statusCode });
  if (new URL(details.url).searchParams.has('cancel')) {
    callback({ cancel: true });
    return;
  }
  callback({ authCredentials: { username: 'user', password: 'pass' } });
}, { urls: ['http://127.0.0.1/*'] }, ['asyncBlocking']);
