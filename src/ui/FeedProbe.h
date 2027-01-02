#pragma once

// The feeds a page lists (<link rel=alternate>), and whether the page is an
// XML document: the engine shows those as a tree, which keeps nothing of the
// source to tell a feed by, so the window fetches it to see.
inline constexpr const char* kFeedProbeScript = R"((() => {
  const kinds = ['application/rss+xml', 'application/atom+xml', 'application/feed+json', 'application/rdf+xml', 'application/json'];
  const feeds = [];
  for (const link of document.querySelectorAll('link[rel~="alternate" i][href]')) {
    const type = (link.getAttribute('type') || '').toLowerCase().trim();
    if (!kinds.includes(type) || type == 'application/json' && !/feed/i.test(link.getAttribute('href'))) continue;
    let url;
    try { url = new URL(link.getAttribute('href'), document.baseURI).href; } catch (error) { continue; }
    if (!/^https?:/.test(url) || feeds.some(feed => feed.url == url)) continue;
    feeds.push({url, title: (link.getAttribute('title') || '').trim().slice(0, 200)});
    if (feeds.length >= 12) break;
  }
  const type = document.contentType || '';
  return {feeds, xml: /xml/.test(type) && !/xhtml/.test(type)};
})())";
