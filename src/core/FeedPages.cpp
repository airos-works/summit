#include "FeedPages.h"
#include "Address.h"
#include "LinkPrivacy.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <ctime>
#include <set>

namespace summit {
using json = nlohmann::json;
namespace {
std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}
std::string Link(const std::string& token, const std::string& action, std::initializer_list<std::pair<const char*, std::string>> fields = {})
{
    std::string url = std::string(kFeedsPageScheme) + ":" + action + "?token=" + token;
    for (const auto& [name, value] : fields) url += std::string("&") + name + "=" + PercentEncode(value);
    return EscapeHTML(url);
}
// JSON inside a script element.
std::string ScriptJSON(const json& value)
{
    auto text = value.dump(-1, ' ', false, json::error_handler_t::replace);
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '<') out += "\\u003c";
        else out += text[i];
    }
    return out;
}
std::string Nonce(const std::string& token) { return "n" + token.substr(0, 24); }
std::string Head(const std::string& title, const std::string& token, bool allowPlayer = false)
{
    const std::string frames = allowPlayer ? "frame-src https://www.youtube-nocookie.com/embed/; " : "";
    return "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"color-scheme\" content=\"light dark\">"
        "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; img-src http: https: data:; "
        "media-src http: https:; " + frames + "style-src 'unsafe-inline'; script-src 'nonce-" + Nonce(token) + "'\"><title>" + EscapeHTML(title) + "</title>";
}
const char* kStyle = R"(<style>
*{box-sizing:border-box}[hidden]{display:none!important}
body{margin:0;color:#243f36;font:14px/1.45 system-ui,sans-serif;background:#f9fbf8}
a{color:#2c6e58}
.button{font:inherit;font-size:13px;color:#243f36;text-decoration:none;padding:4px 11px;border:1px solid #d5e0d6;border-radius:7px;background:white;cursor:pointer;white-space:nowrap}
.button:hover{background:#eef5ed}
input,select{font:inherit;font-size:13px;padding:4px 9px;border:1px solid #d5e0d6;border-radius:7px;background:white;color:inherit}
.content{font-size:15px;line-height:1.6;overflow-wrap:anywhere}
.content img,.content video{max-width:100%;height:auto}
.content pre{overflow:auto;background:#eef2ed;padding:8px 10px;border-radius:6px}
.content blockquote{margin:0 0 0 4px;padding-left:14px;border-left:3px solid #d5e0d6;color:#4f6158}
.content table{border-collapse:collapse}.content td,.content th{border:1px solid #e2e9e1;padding:3px 6px}
.meta{color:#71877b;font-size:12px}
.icon{flex:none;width:16px;height:16px;border-radius:3px;background:center/16px 16px no-repeat}
.letter{background:#dfeade;color:#456c51;font-size:10px;font-weight:700;display:grid;place-items:center}
@media (prefers-color-scheme:dark){
body{color:#dce6df;background:#1d2320}a{color:#8fd0b5}
.button,input,select{background:#29312d;color:#dce6df;border-color:#3b4741}.button:hover{background:#33403a}
.content pre{background:#29312d}.content blockquote{border-color:#3b4741;color:#b2c2b8}
.meta{color:#93a69a}.letter{background:#33403a;color:#b9d6c2}}
</style>
)";
const char* kFeedsStyle = R"(<style>
html,body{height:100%}
body{display:grid;grid-template:auto 1fr/230px minmax(280px,380px) 1fr;overflow:hidden}
header{grid-column:1/-1;display:flex;gap:8px;align-items:center;padding:10px 14px;border-bottom:1px solid #e2e9e1}
header h1{font-size:18px;margin:0 12px 0 0}header form{display:flex;gap:6px;margin-right:auto}
header input[type=search]{width:240px}
nav{overflow:auto;padding:8px 6px;border-right:1px solid #e2e9e1}
nav a{display:flex;gap:8px;align-items:center;padding:4px 8px;border-radius:6px;color:inherit;text-decoration:none}
nav a:hover{background:#eef5ed}nav a.on{background:#dfeade;font-weight:600}
nav .name{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
nav .count{color:#456c51;font-size:12px}nav .count:empty,nav .count[data-n="0"]{display:none}
nav h2{font-size:11px;letter-spacing:1.2px;text-transform:uppercase;color:#71877b;margin:14px 8px 4px}
nav .folder{font-weight:600}nav .in{padding-left:22px}.problem{color:#b5552b}
#list{overflow:auto;border-right:1px solid #e2e9e1}
#list .info{padding:10px 14px;border-bottom:1px solid #e2e9e1}
.post{display:flex;gap:8px;padding:8px 12px;border-bottom:1px solid #eef2ed;color:inherit;text-decoration:none}
.post:hover{background:#eef5ed}.post.current{background:#dfeade}
.post .dot{flex:none;width:8px;height:8px;margin-top:6px;border-radius:50%;background:#2c7d68}.post.read .dot{background:none}
.post .body{flex:1;min-width:0}.post .t{display:block;font-weight:600}.post.read .t{font-weight:400;color:#5d7166}
.post .star{color:#c78a12}
#reader{overflow:auto;padding:22px 34px 60px}
#reader h2{font-size:24px;line-height:1.25;margin:0 0 6px}#reader h2 a{color:inherit;text-decoration:none}
#reader .tools{display:flex;flex-wrap:wrap;gap:6px;margin:12px 0 18px}
#reader .video{position:relative;display:block;margin-bottom:16px;width:100%;aspect-ratio:16/9;min-height:200px;
min-width:200px;border:0;padding:0;background:#111;border-radius:8px;overflow:hidden}
#reader button.video{cursor:pointer}
#reader .video img{display:block;width:100%;height:100%;object-fit:cover}
#reader .video .play{position:absolute;left:50%;top:50%;transform:translate(-50%,-50%);width:68px;height:48px;border-radius:12px;
background:rgba(0,0,0,.75);color:white;font-size:24px;display:grid;place-items:center}
#reader .video:hover .play{background:#e02020}
#reader .enclosure{margin:0 0 14px}#reader audio{width:100%}
.empty{color:#71877b;padding:30px;text-align:center}
form.settings{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin-top:8px}
form.settings input[name=title]{width:100%}
@media (prefers-color-scheme:dark){
header,nav,#list,#list .info{border-color:#3b4741}.post{border-color:#2c3531}
nav a:hover,.post:hover{background:#29312d}nav a.on,.post.current{background:#33403a}
.post.read .t{color:#a3b4aa}nav .count{color:#b9d6c2}}
</style>
)";
const char* kFeedsScript = R"(
const data = JSON.parse(document.getElementById('data').textContent);
const list = document.getElementById('posts'), reader = document.getElementById('reader');
let current = -1, readButton, starButton;
// Actions are summit-feeds: navigations the window carries out; one at a
// time so that none replaces another.
const queue = [];
function act(action, fields) {
  queue.push('summit-feeds:' + action + '?' + new URLSearchParams(Object.assign({token: data.token}, fields)));
  if (queue.length == 1) setTimeout(next, 0);
}
function next() {
  if (!queue.length) return;
  location.href = queue[0];
  setTimeout(() => { queue.shift(); next(); }, 120);
}
function when(seconds) {
  if (!seconds) return '';
  const date = new Date(seconds * 1000), now = new Date();
  if (date.toDateString() == now.toDateString()) return date.toLocaleTimeString([], {hour: '2-digit', minute: '2-digit'});
  return date.toLocaleDateString([], {day: 'numeric', month: 'short', year: date.getFullYear() == now.getFullYear() ? undefined : 'numeric'});
}
function count(key, change) {
  for (const element of document.querySelectorAll('[data-count="' + CSS.escape(key) + '"]')) {
    const n = Math.max(0, Number(element.dataset.n) + change);
    element.dataset.n = n;
    element.textContent = n || '';
  }
}
function setRead(index, read) {
  const post = data.posts[index];
  if (post.r == read) return;
  post.r = read;
  const change = read ? -1 : 1;
  for (const key of ['all', 'unread', 'feed:' + post.f, 'folder:' + post.d]) count(key, change);
  list.children[index].classList.toggle('read', read);
  readButton.textContent = read ? 'Mark as Unread' : 'Mark as Read';
  act(read ? 'read' : 'unread', {feed: post.f, post: post.id});
}
function setStarred(index, starred) {
  const post = data.posts[index];
  post.s = starred;
  count('starred', starred ? 1 : -1);
  list.children[index].querySelector('.star').textContent = starred ? '★' : '';
  starButton.textContent = starred ? 'Unstar' : 'Star';
  act(starred ? 'star' : 'unstar', {feed: post.f, post: post.id});
}
function element(tag, properties, ...children) {
  const node = document.createElement(tag);
  Object.assign(node, properties || {});
  node.append(...children);
  return node;
}
function button(label, action) {
  const node = element('button', {className: 'button', textContent: label, type: 'button'});
  node.addEventListener('click', action);
  return node;
}
function show(index, opened = true) {
  if (index < 0 || index >= data.posts.length) return;
  if (current >= 0) list.children[current].classList.remove('current');
  current = index;
  const row = list.children[index];
  row.classList.add('current');
  row.scrollIntoView({block: 'nearest'});
  const post = data.posts[index];
  reader.textContent = '';
  const title = element('h2');
  title.append(post.l ? element('a', {href: post.l, textContent: post.t}) : post.t);
  reader.append(title, element('div', {className: 'meta', textContent: [post.ft, post.a, when(post.p)].filter(Boolean).join(' · ')}));
  const tools = element('div', {className: 'tools'});
  const watch = post.y && 'https://www.youtube.com/watch?v=' + post.y;
  if (watch) tools.append(element('a', {className: 'button', href: watch, textContent: 'Watch on YouTube'}));
  else if (post.l) tools.append(element('a', {className: 'button', href: post.l, textContent: 'Open Original'}));
  // Changing flags must not detach a playing video or audio enclosure.
  readButton = button(post.r ? 'Mark as Unread' : 'Mark as Read', () => setRead(index, !post.r));
  starButton = button(post.s ? 'Unstar' : 'Star', () => setStarred(index, !post.s));
  tools.append(readButton, starButton);
  if (post.l) tools.append(button('Save to Reading List', () => act('save', {feed: post.f, post: post.id})));
  reader.append(tools);
  if (post.y) {
    // Keep the player and its scripts out of the page until Play. On older
    // file-based readers only the direct link can play the video.
    const inline = location.href === 'summit:feeds' || location.href === 'summit-page:///feeds.html';
    const picture = element('img', {src: 'https://i.ytimg.com/vi/' + post.y + '/hqdefault.jpg', alt: '', referrerPolicy: 'no-referrer'});
    const label = inline ? 'Play video in Feeds' : 'Watch on YouTube';
    const play = element('button', {type: 'button', className: 'video', title: label}, picture, element('span', {className: 'play', textContent: '\u25b6'}));
    play.setAttribute('aria-label', label);
    play.addEventListener('click', () => {
      if (!inline) { location.href = watch; return; }
      const player = element('iframe', {className: 'video', title: post.t || 'YouTube video', referrerPolicy: 'origin',
        allow: 'autoplay; encrypted-media; picture-in-picture', allowFullscreen: true,
        src: 'https://www.youtube-nocookie.com/embed/' + post.y + '?autoplay=1'});
      play.replaceWith(player);
      player.focus();
    });
    reader.append(play);
  }
  for (const enclosure of post.e || []) {
    const type = enclosure.t || '';
    let player;
    if (type.startsWith('audio/')) player = element('audio', {controls: true, preload: 'none', src: enclosure.u});
    else if (type.startsWith('video/')) player = element('video', {controls: true, preload: 'none', src: enclosure.u});
    else if (type.startsWith('image/')) player = element('img', {src: enclosure.u, loading: 'lazy'});
    const name = decodeURIComponent(enclosure.u.split('?')[0].split('/').pop() || 'file');
    const size = enclosure.n ? ' (' + (enclosure.n > 1048576 ? (enclosure.n / 1048576).toFixed(1) + ' MB' : Math.ceil(enclosure.n / 1024) + ' KB') + ')' : '';
    const box = element('div', {className: 'enclosure'});
    if (player) box.append(player);
    box.append(element('div', {className: 'meta'}, element('a', {href: enclosure.u, textContent: name}), size));
    reader.append(box);
  }
  const content = element('div', {className: 'content'});
  // Made safe when the feed was read (SanitizeFeedHTML); the page's policy
  // runs no script it did not bring.
  content.innerHTML = post.c || (post.l ? '' : '<p>This post has no text.</p>');
  for (const link of content.querySelectorAll('a[href]')) link.removeAttribute('target');
  reader.append(content);
  reader.scrollTop = 0;
  // Shown when the page opened is not read yet.
  if (!post.r && opened) setRead(index, true);
}
for (const [index, post] of data.posts.entries()) {
  const row = element('a', {className: 'post' + (post.r ? ' read' : ''), href: post.l || '#'});
  const body = element('span', {className: 'body'}, element('span', {className: 't', textContent: post.t || 'Untitled'}),
    element('span', {className: 'meta', textContent: post.ft + ' · ' + when(post.p)}));
  row.append(element('span', {className: 'dot'}), body, element('span', {className: 'star', textContent: post.s ? '★' : ''}));
  row.addEventListener('click', event => {
    if (event.button || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
    event.preventDefault();
    show(index);
  });
  list.append(row);
}
document.addEventListener('keydown', event => {
  if (event.target.closest('input,select,textarea') || event.metaKey || event.ctrlKey || event.altKey) return;
  const post = data.posts[current];
  if (event.key == 'j' || event.key == 'ArrowDown' && event.target == document.body) show(current + 1);
  else if (event.key == 'k') show(Math.max(0, current - 1));
  else if (event.key == 'o' && post && post.l) location.href = post.l;
  else if (event.key == 's' && post) setStarred(current, !post.s);
  else if (event.key == 'm' && post) { setRead(current, !post.r); }
  else return;
  event.preventDefault();
});
window.summitFeedsNew = n => {
  const notice = document.getElementById('new');
  notice.hidden = false;
  notice.querySelector('span').textContent = n == 1 ? '1 new post' : n > 1 ? n + ' new posts' : 'New posts';
};
if (data.posts.length && innerWidth > 700) show(0, false);
)";

const std::map<int, const char*>& Intervals()
{
    static const std::map<int, const char*> intervals {{15, "Every 15 minutes"}, {30, "Every 30 minutes"}, {60, "Every hour"},
        {180, "Every 3 hours"}, {360, "Every 6 hours"}, {720, "Every 12 hours"}, {1440, "Once a day"}, {0, "Only when I ask"}};
    return intervals;
}
std::string IntervalSelect(int chosen)
{
    std::string html = "<select name=\"interval\">";
    bool found = false;
    for (const auto& [minutes, label] : Intervals()) {
        if (minutes == 0) continue;
        found |= minutes == chosen;
        html += "<option value=\"" + std::to_string(minutes) + "\"" + (minutes == chosen ? " selected" : "") + ">" + label + "</option>";
    }
    if (!found && chosen > 0)
        html += "<option value=\"" + std::to_string(chosen) + "\" selected>Every " + std::to_string(chosen) + " minutes</option>";
    return html + "<option value=\"0\"" + (chosen == 0 ? " selected" : "") + ">Only when I ask</option></select>";
}
std::string Ago(int64_t seconds, int64_t now)
{
    const auto minutes = (now - seconds) / 60;
    if (minutes < 1) return "just now";
    if (minutes < 60) return std::to_string(minutes) + " min ago";
    if (minutes < 48 * 60) return std::to_string(minutes / 60) + " h ago";
    return std::to_string(minutes / 1440) + " days ago";
}
bool Matches(const FeedPost& post, const std::string& query)
{
    if (query.empty()) return true;
    for (const auto* text : {&post.title, &post.author, &post.content})
        if (Lower(*text).find(query) != std::string::npos) return true;
    return false;
}
}

std::string FeedPreviewAddress(const std::string& feedURL) { return kFeedPreviewPrefix + PercentEncode(feedURL); }
std::string FeedPreviewTarget(std::string_view address)
{
    if (!address.starts_with(kFeedPreviewPrefix)) return {};
    auto url = linkprivacy::PercentDecode(address.substr(std::string_view(kFeedPreviewPrefix).size()));
    return url.starts_with("http://") || url.starts_with("https://") ? url : std::string();
}

std::string FeedsPageLink::Field(const std::string& name) const
{
    auto found = fields.find(name);
    return found == fields.end() ? std::string() : found->second;
}

std::optional<FeedsPageLink> ParseFeedsPageLink(std::string_view url)
{
    const std::string prefix = std::string(kFeedsPageScheme) + ":";
    if (url.size() > 8192 || url.size() < prefix.size() || Lower(std::string(url.substr(0, prefix.size()))) != prefix)
        return std::nullopt;
    url.remove_prefix(prefix.size());
    FeedsPageLink link;
    const auto query = url.find('?');
    link.action = std::string(url.substr(0, query));
    static const std::set<std::string> actions {"view", "read", "unread", "star", "unstar", "read-all", "refresh", "follow",
        "unfollow", "settings", "save", "import", "export", "raw"};
    if (!actions.contains(link.action)) return std::nullopt;
    std::string_view rest = query == std::string_view::npos ? std::string_view() : url.substr(query + 1);
    while (!rest.empty()) {
        const auto end = rest.find('&');
        const auto field = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        const auto equals = field.find('=');
        if (equals == std::string_view::npos) continue;
        auto value = linkprivacy::PercentDecode(field.substr(equals + 1));
        if (field.substr(0, equals) == "token") link.token = value;
        else link.fields[linkprivacy::PercentDecode(field.substr(0, equals))] = std::move(value);
    }
    if (link.token.empty() || link.token.size() > 64
        || !std::all_of(link.token.begin(), link.token.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); }))
        return std::nullopt;
    return link;
}

std::vector<std::pair<std::string, FeedPost>> FeedsViewPosts(const FeedStore& store, const FeedsPageView& view, size_t limit)
{
    std::vector<std::pair<std::string, FeedPost>> result;
    const auto query = Lower(view.query);
    for (const auto& feed : store.Feeds()) {
        if (view.view.starts_with("feed:") && feed.id != view.view.substr(5)) continue;
        if (view.view.starts_with("folder:") && feed.folder != view.view.substr(7)) continue;
        for (auto& post : store.Posts(feed.id)) {
            if (view.view == "unread" && post.read) continue;
            if (view.view == "starred" && !post.starred) continue;
            if (view.view == "search" && !Matches(post, query)) continue;
            result.emplace_back(feed.id, std::move(post));
        }
    }
    auto when = [](const FeedPost& post) { return post.published ? post.published : post.received; };
    std::stable_sort(result.begin(), result.end(), [&](const auto& a, const auto& b) { return when(a.second) > when(b.second); });
    if (result.size() > limit) result.resize(limit);
    return result;
}

std::string RenderFeedsPage(const FeedStore& store, const FeedsPageView& view, const std::string& token, const FeedIconSource& icons)
{
    const auto feeds = store.Feeds();
    const int64_t now = std::time(nullptr);
    std::map<std::string, const FeedSubscription*> byID;
    std::map<std::string, size_t> unread, folderUnread;
    std::map<std::string, std::vector<const FeedSubscription*>> folders;
    size_t allUnread = 0, starred = 0;
    for (const auto& feed : feeds) {
        byID[feed.id] = &feed;
        folders[feed.folder].push_back(&feed);
        const auto posts = store.Posts(feed.id);
        const auto count = size_t(std::count_if(posts.begin(), posts.end(), [](const FeedPost& post) { return !post.read; }));
        starred += std::count_if(posts.begin(), posts.end(), [](const FeedPost& post) { return post.starred; });
        unread[feed.id] = count;
        folderUnread[feed.folder] += count;
        allUnread += count;
    }
    for (auto& [name, list] : folders)
        std::stable_sort(list.begin(), list.end(), [](const auto* a, const auto* b) { return Lower(a->title) < Lower(b->title); });
    auto countSpan = [](const std::string& key, size_t n) {
        return "<span class=\"count\" data-count=\"" + EscapeHTML(key) + "\" data-n=\"" + std::to_string(n) + "\">"
            + (n ? std::to_string(n) : std::string()) + "</span>";
    };
    auto navLink = [&](const std::string& key, const std::string& label, size_t n, const std::string& extra = {}, const std::string& icon = {}) {
        return "<a href=\"" + Link(token, "view", {{"view", key}}) + "\" class=\"" + extra + (view.view == key ? " on" : "") + "\">"
            + icon + "<span class=\"name\">" + EscapeHTML(label) + "</span>" + countSpan(key, n) + "</a>";
    };
    auto feedIcon = [&](const FeedSubscription& feed) {
        const auto data = icons && !feed.siteURL.empty() ? icons(feed.siteURL) : std::string();
        if (!data.empty()) return "<span class=\"icon\" style=\"background-image:url(" + EscapeHTML(data) + ")\"></span>";
        const auto first = feed.title.empty() ? std::string("?") : std::string(1, char(std::toupper(static_cast<unsigned char>(feed.title[0]))));
        return "<span class=\"icon letter\">" + EscapeHTML(std::isalnum(static_cast<unsigned char>(first[0])) ? first : "#") + "</span>";
    };
    auto feedLink = [&](const FeedSubscription& feed, bool inFolder) {
        std::string label = feed.title.empty() ? feed.url : feed.title;
        return navLink("feed:" + feed.id, label, unread[feed.id], std::string(inFolder ? "in" : "") + (feed.error.empty() ? "" : " problem"),
            feedIcon(feed));
    };

    std::string title = "Feeds";
    const FeedSubscription* selected = nullptr;
    if (view.view.starts_with("feed:"))
        if (auto found = byID.find(view.view.substr(5)); found != byID.end()) { selected = found->second; title = selected->title; }
    if (view.view.starts_with("folder:")) title = view.view.substr(7);
    if (view.view == "starred") title = "Starred";
    if (view.view == "all") title = "All Posts";
    if (view.view == "unread") title = "Unread";
    if (view.view == "search") title = "Search: " + view.query;

    std::string html = Head("Feeds", token, true) + kStyle + kFeedsStyle + "</head><body><header><h1>Feeds</h1>";
    html += "<form action=\"summit-feeds:view\" method=\"get\"><input type=\"hidden\" name=\"token\" value=\"" + EscapeHTML(token)
        + "\"><input type=\"hidden\" name=\"view\" value=\"search\"><input type=\"search\" name=\"q\" placeholder=\"Search posts\" value=\""
        + EscapeHTML(view.query) + "\"></form>";
    html += "<span id=\"new\" hidden><span></span> <a class=\"button\" href=\"" + Link(token, "view", {{"view", view.view}, {"q", view.query}})
        + "\">Show</a></span>";
    html += "<a class=\"button\" href=\"" + Link(token, "refresh") + "\">Refresh All</a>";
    html += "<a class=\"button\" href=\"" + Link(token, "read-all", {{"view", view.view}, {"q", view.query}}) + "\">Mark All as Read</a>";
    html += "<a class=\"button\" href=\"" + Link(token, "import") + "\">Import OPML…</a>";
    html += "<a class=\"button\" href=\"" + Link(token, "export") + "\">Export OPML…</a></header>";

    html += "<nav>" + navLink("unread", "Unread", allUnread) + navLink("all", "All Posts", allUnread) + navLink("starred", "Starred", starred);
    if (!feeds.empty()) html += "<h2>Feeds</h2>";
    for (const auto* feed : folders[""]) html += feedLink(*feed, false);
    for (const auto& [folder, list] : folders) {
        if (folder.empty()) continue;
        html += navLink("folder:" + folder, folder, folderUnread[folder], "folder");
        for (const auto* feed : list) html += feedLink(*feed, true);
    }
    html += "</nav>";

    const auto posts = FeedsViewPosts(store, view);
    json items = json::array();
    size_t contentBytes = 0;
    for (const auto& [feedID, post] : posts) {
        const auto* feed = byID[feedID];
        // A page of at most a few megabytes: past that, posts open as the
        // original.
        const bool withContent = contentBytes + post.content.size() < 6 * 1024 * 1024;
        if (withContent) contentBytes += post.content.size();
        json enclosures = json::array();
        for (const auto& enclosure : post.enclosures)
            enclosures.push_back({{"u", enclosure.url}, {"t", enclosure.type}, {"n", enclosure.length}});
        items.push_back({{"f", feedID}, {"ft", feed ? feed->title : std::string()}, {"d", feed ? feed->folder : std::string()},
            {"id", post.id}, {"t", post.title}, {"l", post.link}, {"a", post.author}, {"c", withContent ? post.content : std::string()},
            {"p", post.published ? post.published : post.received}, {"r", post.read}, {"s", post.starred}, {"y", post.youtube},
            {"e", enclosures}});
    }

    html += "<section id=\"list\"><div class=\"info\"><strong>" + EscapeHTML(title) + "</strong>";
    if (selected) {
        html += "<div class=\"meta\"><a href=\"" + EscapeHTML(selected->url) + "\">" + EscapeHTML(selected->url) + "</a><br>";
        if (selected->lastChecked) html += "Checked " + Ago(selected->lastChecked, now);
        else html += "Not fetched yet";
        if (!selected->error.empty()) html += " · <span class=\"problem\">" + EscapeHTML(selected->error) + "</span>";
        html += "</div><form class=\"settings\" action=\"summit-feeds:settings\" method=\"get\">"
            "<input type=\"hidden\" name=\"token\" value=\"" + EscapeHTML(token) + "\"><input type=\"hidden\" name=\"id\" value=\""
            + EscapeHTML(selected->id) + "\"><input name=\"title\" value=\"" + EscapeHTML(selected->title) + "\" aria-label=\"Name\">"
            "<input name=\"folder\" list=\"folders\" placeholder=\"Folder\" value=\"" + EscapeHTML(selected->folder) + "\">"
            + IntervalSelect(selected->interval) + "<label><input type=\"checkbox\" name=\"notify\" value=\"1\""
            + (selected->notify ? " checked" : "") + "> Notify</label><button class=\"button\">Save</button>"
            "<a class=\"button\" href=\"" + Link(token, "refresh", {{"id", selected->id}}) + "\">Refresh</a>"
            "<a class=\"button\" href=\""
            + Link(token, "unfollow", {{"id", selected->id}}) + "\">Unfollow</a></form><datalist id=\"folders\">";
        for (const auto& [folder, list] : folders) if (!folder.empty()) html += "<option value=\"" + EscapeHTML(folder) + "\">";
        html += "</datalist>";
    }
    html += "</div><div id=\"posts\"></div>";
    if (feeds.empty())
        html += "<p class=\"empty\">You follow no feeds yet. When a site has a feed, the feed button appears in the address "
                "field; or import the feeds of another reader as OPML.</p>";
    else if (posts.empty())
        html += std::string("<p class=\"empty\">") + (view.view == "unread" ? "Nothing unread." : "No posts.") + "</p>";
    html += "</section><article id=\"reader\"><p class=\"empty\">Choose a post.</p></article>";
    html += "<script type=\"application/json\" id=\"data\">" + ScriptJSON({{"token", token}, {"posts", items}}) + "</script>";
    html += "<script nonce=\"" + Nonce(token) + "\">" + kFeedsScript + "</script></body></html>";
    return html;
}

std::string RenderFeedPreview(const FeedPreview& preview, const std::vector<std::string>& folders, const std::string& token)
{
    const auto& feed = preview.feed;
    const std::string title = feed && !feed->title.empty() ? feed->title : preview.url;
    std::string html = Head(title, token) + kStyle + R"(<style>
main{max-width:820px;margin:auto;padding:32px 40px 60px}
h1{font-size:28px;line-height:1.2;margin:0 0 4px}
.follow{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin:20px 0;padding:14px 16px;border:1px solid #e2e9e1;border-radius:10px;background:white}
.follow input[name=title]{flex:1;min-width:200px}
article{padding:18px 0;border-top:1px solid #e2e9e1}article h2{font-size:19px;margin:0 0 4px}article h2 a{color:inherit}
.video img{max-width:100%;border-radius:8px}
@media (prefers-color-scheme:dark){.follow{background:#29312d;border-color:#3b4741}article{border-color:#3b4741}}
</style></head><body><main>)";
    const auto raw = "<a href=\"" + Link(token, "raw", {{"url", preview.url}}) + "\">Show the feed file</a>";
    if (preview.loading) {
        html.insert(html.find("<style>"), "<meta http-equiv=\"refresh\" content=\"1\">");
        html += "<h1>Fetching the feed…</h1><p class=\"meta\">" + EscapeHTML(preview.url) + "</p></main></body></html>";
        return html;
    }
    if (!feed) {
        html += "<h1>No feed to show</h1><p>" + EscapeHTML(preview.error.empty() ? "The address does not give a feed." : preview.error)
            + "</p><p class=\"meta\">" + EscapeHTML(preview.url) + " · " + raw + "</p></main></body></html>";
        return html;
    }
    html += "<h1>" + EscapeHTML(title) + "</h1><div class=\"meta\">";
    if (!feed->link.empty()) html += "<a href=\"" + EscapeHTML(feed->link) + "\">" + EscapeHTML(feed->link) + "</a> · ";
    static const std::map<std::string, std::string> formats {{"rss", "RSS"}, {"rdf", "RSS 1.0"}, {"atom", "Atom"}, {"json", "JSON Feed"}};
    html += EscapeHTML(formats.contains(feed->format) ? formats.at(feed->format) : feed->format) + " feed · "
        + std::to_string(feed->posts.size()) + (feed->posts.size() == 1 ? " post · " : " posts · ") + raw + "</div>";
    if (!feed->description.empty()) html += "<p>" + EscapeHTML(feed->description) + "</p>";
    if (!preview.followed.empty()) {
        html += "<div class=\"follow\"><strong>You follow this feed.</strong><a class=\"button\" href=\""
            + Link(token, "view", {{"view", "feed:" + preview.followed}}) + "\">Show in Feeds</a><a class=\"button\" href=\""
            + Link(token, "unfollow", {{"id", preview.followed}, {"preview", preview.url}}) + "\">Unfollow</a></div>";
    } else {
        html += "<form class=\"follow\" action=\"summit-feeds:follow\" method=\"get\"><input type=\"hidden\" name=\"token\" value=\""
            + EscapeHTML(token) + "\"><input type=\"hidden\" name=\"url\" value=\"" + EscapeHTML(preview.url) + "\">"
            "<input type=\"hidden\" name=\"site\" value=\"" + EscapeHTML(feed->link) + "\">"
            "<input name=\"title\" value=\"" + EscapeHTML(feed->title) + "\" aria-label=\"Name\">"
            "<input name=\"folder\" list=\"folders\" placeholder=\"Folder (optional)\">" + IntervalSelect(60)
            + "<label><input type=\"checkbox\" name=\"notify\" value=\"1\"> Notify me of new posts</label>"
            "<button class=\"button\"><strong>Follow</strong></button><datalist id=\"folders\">";
        for (const auto& folder : folders) html += "<option value=\"" + EscapeHTML(folder) + "\">";
        html += "</datalist></form>";
    }
    size_t shown = 0;
    for (const auto& post : feed->posts) {
        if (++shown > 30) break;
        html += "<article><h2>" + (post.link.empty() ? EscapeHTML(post.title)
            : "<a href=\"" + EscapeHTML(post.link) + "\">" + EscapeHTML(post.title) + "</a>") + "</h2><div class=\"meta\">";
        if (!post.author.empty()) html += EscapeHTML(post.author) + " · ";
        if (post.published) html += "<time data-time=\"" + std::to_string(post.published) + "\"></time>";
        html += "</div>";
        if (!post.youtube.empty())
            html += "<p class=\"video\"><a href=\"" + EscapeHTML(post.link) + "\"><img loading=\"lazy\" referrerpolicy=\"no-referrer\" "
                "alt=\"\" src=\"https://i.ytimg.com/vi/" + EscapeHTML(post.youtube) + "/hqdefault.jpg\"></a></p>";
        for (const auto& enclosure : post.enclosures) {
            if (enclosure.type.starts_with("audio/"))
                html += "<p><audio controls preload=\"none\" src=\"" + EscapeHTML(enclosure.url) + "\"></audio></p>";
            else if (enclosure.type.starts_with("video/"))
                html += "<p><video controls preload=\"none\" src=\"" + EscapeHTML(enclosure.url) + "\"></video></p>";
        }
        // Posts after the first ten as headlines.
        if (shown <= 10) html += "<div class=\"content\">" + post.content + "</div>";
        html += "</article>";
    }
    html += "</main><script nonce=\"" + Nonce(token) + "\">for (const time of document.querySelectorAll('time[data-time]'))"
        " time.textContent = new Date(time.dataset.time * 1000).toLocaleString([], {dateStyle: 'medium', timeStyle: 'short'});"
        "</script></body></html>";
    return html;
}
}
