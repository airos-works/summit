importScripts('walk.js');
let requestDetails = null;
chrome.webRequest.onBeforeRequest.addListener((details) => { requestDetails ??= details; }, {urls: ['<all_urls>']});
chrome.runtime.onMessage.addListener((message, sender, reply) => {
  if (message === 'summit-probe-walk') reply({context: 'worker', members: summitWalk(chrome),
    webRequestDetailKeys: requestDetails ? Object.keys(requestDetails).sort() : null});
});
