'use strict';
// Event page: cancels /page.html?wakeblock=1 even after it unloaded.
chrome.webRequest.onBeforeRequest.addListener(details => {
  if (new URL(details.url).searchParams.get('wakeblock'))
    return { cancel: true };
  return undefined;
}, { urls: ['http://127.0.0.1/*'] }, ['blocking']);
globalThis.loadedAt = Date.now();
