// proxy.onRequest test (#352): example.com, *.example.org and httpforever.com go through the
// logging proxy (../proxy-log.py on the X399, port 8927; change the host for your set-up), the rest direct.
self.seen = [];
browser.proxy.onRequest.addListener(details => {
  const host = new URL(details.url).hostname;
  self.seen.push(details.type + " " + details.url + " tab=" + details.tabId + " hdrs=" + (details.requestHeaders ? details.requestHeaders.length : "-"));
  if (host === "example.com" || host.endsWith(".example.org") || host === "httpforever.com")
    return { type: "http", host: "192.168.1.219", port: 8927 };
  if (host === "info.cern.ch")
    return Promise.resolve([{ type: "direct" }]);
  return { type: "direct" };
}, { urls: ["<all_urls>"] }, ["requestHeaders"]);
