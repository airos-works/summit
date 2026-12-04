'use strict';
// MV3 service worker: cancels ?swblock=1, answers /auth with user:pass.
self.loadedAt = Date.now();
self.authCalls = [];
chrome.webRequest.onBeforeRequest.addListener(details => {
  if (new URL(details.url).searchParams.get('swblock'))
    return { cancel: true };
  return undefined;
}, { urls: ['http://127.0.0.1/*'] }, ['blocking']);
chrome.webRequest.onAuthRequired.addListener((details, callback) => {
  self.authCalls.push({ url: details.url, realm: details.realm, scheme: details.scheme, isProxy: details.isProxy, statusCode: details.statusCode });
  callback({ authCredentials: { username: 'user', password: 'pass' } });
}, { urls: ['http://127.0.0.1/*'] }, ['asyncBlocking']);
