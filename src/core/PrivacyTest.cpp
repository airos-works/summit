#include "PrivacyTest.h"
#include <algorithm>
#include <cstdio>
#include <random>
#include <thread>

namespace summit::privacytest {
using json = nlohmann::json;
namespace {
std::string Escape(const std::string& text)
{
    std::string out;
    for (char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

std::string Answer(int status, const std::string& type, const std::string& body, bool keepAlive, const std::string& extra = { })
{
    std::string response = "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : status == 204 ? " No Content" : " Not Found") + "\r\n";
    if (!type.empty()) response += "Content-Type: " + type + "\r\n";
    response += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    // Only cache.js may be kept (the cache partitioning check).
    if (extra.find("Cache-Control") == std::string::npos) response += "Cache-Control: no-store\r\n";
    response += extra;
    response += keepAlive ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n";
    return response + body;
}

// The pages' shared script: reporting, the fingerprint a page can read, and
// the storage helpers.
constexpr const char* kScript = R"JS(
const T = document.documentElement.dataset.token, A = document.documentElement.dataset.a, B = document.documentElement.dataset.b;
const say = text => { document.getElementById('state').textContent = text; };
async function post(step, data) {
  try { await fetch('/' + T + '/report?step=' + step, { method: 'POST', body: JSON.stringify(data) }); } catch (e) { }
}
function fnv(text) { let h = 2166136261; for (let i = 0; i < text.length; ++i) { h ^= text.charCodeAt(i); h = Math.imul(h, 16777619) >>> 0; } return h.toString(16); }
function fonts() {
  const c = document.createElement('canvas').getContext('2d'), found = [];
  const width = font => { c.font = '40px ' + font; return c.measureText('mmmmmmmmmmlli WQ 0123').width; };
  const bases = new Map(['monospace', 'serif', 'sans-serif'].map(base => [base, width(base)]));
  // Compare each alias with its shared face even with another fallback.
  const aliases = new Map([['Arial', 'sans-serif'], ['Verdana', 'sans-serif'], ['Tahoma', 'sans-serif'],
    ['Georgia', 'serif'], ['Courier New', 'monospace']]);
  const local = ['DejaVu Sans', 'DejaVu Sans Mono', 'DejaVu Serif', 'Ubuntu', 'Cantarell', 'Roboto', 'Bitstream Vera Sans'];
  if (document.documentElement.dataset.liberation) {
    // Haiku ships these families with Summit (#532). Linux still checks
    // that an installed copy is hidden.
    for (const name of ['Arial', 'Helvetica', 'Helvetica Neue']) aliases.set(name, 'Liberation Sans');
    for (const name of ['Times', 'Times New Roman']) aliases.set(name, 'Liberation Serif');
    for (const name of ['Courier', 'Courier New']) aliases.set(name, 'Liberation Mono');
  } else local.push('Liberation Sans');
  const reference = new Map(bases);
  for (const family of aliases.values())
    if (!reference.has(family)) reference.set(family, width('"' + family + '"'));
  for (const name of [...local, ...aliases.keys()]) {
    for (const base of bases.keys()) {
      if (width('"' + name + '", ' + base) !== reference.get(aliases.get(name) ?? base)) {
        found.push(name);
        break;
      }
    }
  }
  return found;
}
async function fingerprint() {
  const f = {};
  try {
    const canvas = document.createElement('canvas'); canvas.width = 240; canvas.height = 60;
    const g = canvas.getContext('2d'), gradient = g.createLinearGradient(0, 0, 240, 60);
    gradient.addColorStop(0, '#f60'); gradient.addColorStop(1, '#06c');
    g.fillStyle = gradient; g.fillRect(0, 0, 240, 60); g.font = '18px sans-serif'; g.fillStyle = '#fff';
    g.fillText('Summit privacy test', 6, 36); g.beginPath(); g.arc(200, 30, 18, 0, 6.3); g.stroke();
    f.canvas = fnv(canvas.toDataURL());
  } catch (e) { f.canvas = 'error'; }
  try {
    const gl = document.createElement('canvas').getContext('webgl');
    const info = gl && gl.getExtension('WEBGL_debug_renderer_info');
    f.webgl = !gl ? 'none' : info ? gl.getParameter(info.UNMASKED_VENDOR_WEBGL) + ' / ' + gl.getParameter(info.UNMASKED_RENDERER_WEBGL)
      : gl.getParameter(gl.VENDOR) + ' / ' + gl.getParameter(gl.RENDERER);
  } catch (e) { f.webgl = 'error'; }
  try {
    const context = new OfflineAudioContext(1, 5000, 44100), oscillator = context.createOscillator(), compressor = context.createDynamicsCompressor();
    oscillator.type = 'triangle'; oscillator.frequency.value = 1000; oscillator.connect(compressor); compressor.connect(context.destination); oscillator.start(0);
    const data = (await context.startRendering()).getChannelData(0); let sum = 0;
    for (let i = 4500; i < 5000; ++i) sum += Math.abs(data[i]);
    f.audio = String(sum);
  } catch (e) { f.audio = 'error'; }
  f.fonts = fonts();
  f.cores = navigator.hardwareConcurrency; f.languages = navigator.languages; f.platform = navigator.platform;
  f.timeZone = Intl.DateTimeFormat().resolvedOptions().timeZone; f.offset = new Date().getTimezoneOffset();
  f.screen = screen.width + 'x' + screen.height; f.userAgent = navigator.userAgent; f.gpc = navigator.globalPrivacyControl === true;
  return f;
}
async function webrtc() {
  if (!window.RTCPeerConnection) return { available: false, addresses: [] };
  const found = new Set();
  try {
    const connection = new RTCPeerConnection({ iceServers: [] });
    connection.createDataChannel('t');
    connection.onicecandidate = event => { if (event.candidate && event.candidate.candidate) found.add(event.candidate.candidate.split(' ')[4]); };
    await connection.setLocalDescription(await connection.createOffer());
    await new Promise(done => setTimeout(done, 1500));
    connection.close();
  } catch (e) { return { available: true, error: String(e), addresses: [...found] }; }
  return { available: true, addresses: [...found] };
}
function database() {
  return new Promise((done, failed) => { const r = indexedDB.open('summit_pt', 1); r.onupgradeneeded = () => r.result.createObjectStore('s'); r.onsuccess = () => done(r.result); r.onerror = () => failed(r.error); });
}
async function databasePut(value) {
  const db = await database();
  await new Promise(done => { const t = db.transaction('s', 'readwrite'); t.objectStore('s').put(value, 'k'); t.oncomplete = done; t.onerror = done; });
  db.close();
}
async function databaseGet() {
  const db = await database();
  const value = await new Promise(done => { const q = db.transaction('s').objectStore('s').get('k'); q.onsuccess = () => done(q.result ?? null); q.onerror = () => done(null); });
  db.close(); return value;
}
const later = (promise, ms) => Promise.race([promise, new Promise(done => setTimeout(() => done('timeout'), ms))]);
)JS";

// Each step's own script.
std::string StepScript(const std::string& step)
{
    if (step == "start") return R"JS(
(async () => {
  say('Reading what this site can read about the computer…');
  const fp = await fingerprint(), rtc = await webrtc();
  await post('a', { fp, rtc });
  say('Opening the second site…');
  location.href = B + '/' + T + '/first?fbclid=summittest&gclid=summittest&keep=1';
})();)JS";
    if (step == "first") return R"JS(
(async () => {
  document.cookie = 'summit_pt_js=first; path=/; max-age=600';
  try { localStorage.setItem('summit_pt', 'first'); } catch (e) { }
  try { await later(databasePut('first'), 3000); } catch (e) { }
  const fp = await fingerprint();
  await post('b', { fp, cookie: document.cookie, address: location.href });
  location.href = A + '/' + T + '/third';
})();)JS";
    if (step == "third") return R"JS(
(async () => {
  say('Embedding the second site in the first…');
  const frameDone = new Promise(done => addEventListener('message', event => { if (event.data === 'summit-pt-frame') done(); }));
  const frame = document.createElement('iframe'); frame.src = B + '/' + T + '/frame'; document.body.append(frame);
  await later(frameDone, 6000);
  let cors = null;
  try { cors = await (await fetch(B + '/' + T + '/cors', { credentials: 'include' })).text(); } catch (e) { cors = 'error'; }
  await post('third', { cors, cached: window.summitCacheLoaded === 1 });
  location.href = B + '/' + T + '/check';
})();)JS";
    if (step == "frame") return R"JS(
(async () => {
  const report = { cookie: document.cookie, local: null, database: null };
  try { report.local = localStorage.getItem('summit_pt'); localStorage.setItem('summit_pt_third', 'third'); } catch (e) { report.local = 'blocked'; }
  try { report.database = await later(databaseGet(), 3000); } catch (e) { report.database = 'blocked'; }
  document.cookie = 'summit_pt_third=1; path=/; max-age=600';
  await post('frame', report);
  parent.postMessage('summit-pt-frame', '*');
})();)JS";
    if (step == "cleanup") return R"JS(
try { localStorage.removeItem('summit_pt_third'); indexedDB.deleteDatabase('summit_pt'); } catch (e) { }
document.cookie = 'summit_pt_third=; path=/; max-age=0';)JS";
    if (step == "check") return R"JS(
(async () => {
  let local = null, third = null;
  try { local = localStorage.getItem('summit_pt'); third = localStorage.getItem('summit_pt_third'); localStorage.removeItem('summit_pt'); localStorage.removeItem('summit_pt_third'); } catch (e) { }
  const cookie = document.cookie;
  for (const name of ['summit_pt_js', 'summit_pt_third']) document.cookie = name + '=; path=/; max-age=0';
  try { indexedDB.deleteDatabase('summit_pt'); } catch (e) { }
  await post('check', { local, third, cookie });
  location.href = A + '/' + T + '/done';
})();)JS";
    return { };
}

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}

Run::Run(Settings settings, std::string token, uint16_t port)
    : fSettings(std::move(settings)), fToken(std::move(token)), fPort(port)
{
}

std::string Run::SiteA() const { return "http://127.0.0.1:" + std::to_string(fPort); }
std::string Run::SiteB() const { return "http://localhost:" + std::to_string(fPort); }
std::string Run::StartURL() const { return SiteA() + "/" + fToken + "/start"; }

bool Run::Finished() const
{
    std::lock_guard lock(fLock);
    return fFinished;
}

std::string Run::Page(char site, const std::string& step) const
{
    std::string head = "<!DOCTYPE html><html data-token=\"" + fToken + "\" data-a=\"" + SiteA() + "\" data-b=\"" + SiteB()
        + "\"" + (fSettings.bundledLiberation ? " data-liberation=\"1\"" : "")
        + "><head><meta charset=\"utf-8\"><title>Summit privacy test</title>"
        "<style>body{font:15px sans-serif;margin:3em auto;max-width:42em;color:#222}</style>";
    // The cache partitioning check loads one script first-party, then as a third party.
    if (step == "first") head += "<script src=\"/" + fToken + "/cache.js\"></script>";
    if (step == "third") head += "<script src=\"" + SiteB() + "/" + fToken + "/cache.js\"></script>";
    std::string body = "</head><body><h1>Privacy test</h1><p id=\"state\">Testing… (site " + std::string(1, site)
        + ", step " + step + ")</p>";
    if (step == "third") body += "<img alt=\"\" width=\"1\" height=\"1\" src=\"" + SiteB() + "/" + fToken + "/pixel.gif\">";
    return head + body + "<script>" + kScript + StepScript(step) + "</script></body></html>";
}

std::string Run::Respond(const mcp::HttpRequest& request, bool& keepAlive)
{
    keepAlive = request.keepAlive;
    const auto host = request.headers.find("host");
    const std::string hostName = host == request.headers.end() ? std::string() : host->second;
    const std::string port = ":" + std::to_string(fPort);
    const char site = hostName == "127.0.0.1" + port ? 'A' : hostName == "localhost" + port ? 'B' : 0;
    const std::string prefix = "/" + fToken + "/";
    if (!site || request.path.rfind(prefix, 0) != 0) return Answer(404, "text/plain", "Not found\n", keepAlive);
    std::string rest = request.path.substr(prefix.size()), query = request.query;
    std::lock_guard lock(fLock);
    if (fRecords.size() < 200) {
        Record record { site, rest, query, { } };
        for (const char* name : {"cookie", "referer", "sec-gpc", "accept-language", "user-agent", "origin"})
            if (auto found = request.headers.find(name); found != request.headers.end()) record.headers[name] = found->second;
        fRecords.push_back(std::move(record));
    }
    if (rest == "report" && request.method == "POST") {
        const std::string step = query.rfind("step=", 0) == 0 ? query.substr(5) : std::string();
        auto data = json::parse(request.body, nullptr, false);
        if (!step.empty() && !data.is_discarded() && fReports.size() < 16) fReports[step] = std::move(data);
        return Answer(204, { }, { }, keepAlive);
    }
    if (rest == "cache.js" && site == 'B') {
        ++fCacheHits;
        return Answer(200, "text/javascript", "window.summitCacheLoaded = 1;\n", keepAlive, "Cache-Control: max-age=600\r\n");
    }
    if (rest == "pixel.gif" && site == 'B') {
        static const std::string gif("GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff\xff\xff!\xf9\x04\x01\x00\x00\x00\x00,"
            "\x00\x00\x00\x00\x01\x00\x01\x00\x00\x02\x02\x44\x01\x00;", 43);
        return Answer(200, "image/gif", gif, keepAlive);
    }
    if (rest == "cors" && site == 'B')
        return Answer(200, "text/plain", "ok", keepAlive, "Access-Control-Allow-Origin: " + SiteA() + "\r\nAccess-Control-Allow-Credentials: true\r\n");
    if (rest == "done" && site == 'A') {
        fFinished = true;
        return Answer(200, "text/html; charset=utf-8", ResultsPage(), keepAlive);
    }
    const bool known = (site == 'A' && (rest == "start" || rest == "third"))
        || (site == 'B' && (rest == "first" || rest == "frame" || rest == "check" || rest == "cleanup"));
    if (!known) return Answer(404, "text/plain", "Not found\n", keepAlive);
    std::string extra;
    if (rest == "first") extra = "Set-Cookie: summit_pt=first; Path=/; Max-Age=600\r\n";
    if (rest == "check") extra = "Set-Cookie: summit_pt=; Path=/; Max-Age=0\r\n";
    return Answer(200, "text/html; charset=utf-8", Page(site, rest), keepAlive, extra);
}

json Run::Results() const
{
    std::lock_guard lock(fLock);
    return ResultsLocked();
}

json Run::ResultsLocked() const
{
    json checks = json::array(), failures = json::array();
    const auto report = [&](const std::string& step) -> const json& {
        static const json none = json::object();
        auto found = fReports.find(step);
        return found == fReports.end() ? none : found->second;
    };
    const auto text = [](const json& value) { return value.is_string() ? value.get<std::string>() : value.is_null() ? std::string() : value.dump(); };
    const auto add = [&](const std::string& id, const std::string& name, bool expected, int outcome, const std::string& detail) {
        // outcome: 1 protected, 0 exposed, -1 not run (a step did not report).
        const std::string status = outcome < 0 ? "untested" : outcome ? "protected" : expected ? "exposed" : "off";
        if (status == "exposed") failures.push_back(id);
        checks.push_back({{"id", id}, {"name", name}, {"expected", expected}, {"status", status}, {"detail", detail}});
    };
    const auto records = [&](char site, const std::string& path) {
        std::vector<const Record*> found;
        for (const auto& record : fRecords)
            if (record.site == site && record.path == path) found.push_back(&record);
        return found;
    };
    const auto header = [](const Record* record, const char* name) {
        auto found = record->headers.find(name);
        return found == record->headers.end() ? std::string() : found->second;
    };
    const json& a = report("a");
    const json& b = report("b");
    const json& frame = report("frame");
    const json& check = report("check");
    const json& fpA = a.value("fp", json::object());
    const json& fpB = b.value("fp", json::object());

    // Global Privacy Control (#325).
    {
        size_t sent = 0;
        for (const auto& record : fRecords) sent += header(&record, "sec-gpc") == "1";
        const bool script = fpA.value("gpc", false);
        add("gpc", "Global Privacy Control (Sec-GPC and navigator.globalPrivacyControl)", fSettings.gpc || fSettings.privateWindow,
            fRecords.empty() || !a.contains("fp") ? -1 : sent == fRecords.size() && script,
            "Sec-GPC: 1 on " + std::to_string(sent) + " of " + std::to_string(fRecords.size()) + " requests; navigator.globalPrivacyControl "
            + (script ? "true" : "false"));
    }
    // Tracking parameters (#324).
    {
        const auto first = records('B', "first");
        const std::string query = first.empty() ? std::string() : first.front()->query;
        add("link-parameters", "Tracking parameters removed from links to another site (fbclid, gclid)",
            fSettings.removeTrackingParameters || fSettings.privateWindow, first.empty() ? -1 : !Contains(query, "fbclid") && !Contains(query, "gclid"),
            "the second site was asked for ?" + query);
    }
    // Referrers (#466).
    {
        const auto first = records('B', "first"), inner = records('B', "frame");
        std::string detail;
        bool path = false;
        for (const auto* list : {&first, &inner})
            for (const auto* record : *list) {
                const std::string referrer = header(record, "referer");
                path = path || Contains(referrer, "/" + fToken);
                detail += (detail.empty() ? "" : "; ") + record->path + ": " + (referrer.empty() ? "none" : referrer);
            }
        add("referrer", "Another site gets at most the origin as the referrer", true, first.empty() ? -1 : !path,
            path ? detail + " (the page's path leaked)" : detail);
    }
    // Third-party cookies (#141).
    {
        bool sent = false;
        std::string detail;
        for (const char* path : {"frame", "pixel.gif", "cors"})
            for (const auto* record : records('B', path)) {
                const std::string cookie = header(record, "cookie");
                if (Contains(cookie, "summit_pt")) sent = true;
                detail += std::string(detail.empty() ? "" : "; ") + path + ": " + (cookie.empty() ? "no cookie" : cookie);
            }
        const std::string script = text(frame.value("cookie", json()));
        if (Contains(script, "summit_pt")) sent = true;
        add("third-party-cookies", "Third parties neither send nor read their cookies", fSettings.preventCrossSiteTracking,
            frame.empty() ? -1 : !sent, detail + "; document.cookie in the frame: " + (script.empty() ? "empty" : script));
    }
    // Storage partitioning.
    {
        const std::string local = text(frame.value("local", json())), database = text(frame.value("database", json()));
        const std::string third = text(check.value("third", json()));
        const bool shared = local == "first" || database == "first" || third == "third";
        add("storage-partitioning", "Third parties get storage of their own (localStorage, IndexedDB) for each site", true,
            frame.empty() || check.empty() ? -1 : !shared,
            "the embedded second site saw localStorage " + (local.empty() ? "empty" : local) + ", IndexedDB "
            + (database.empty() ? "empty" : database) + "; its own page then saw the frame's value: " + (third.empty() ? "no" : "yes"));
    }
    // Cache partitioning (#327).
    {
        const bool ran = !report("third").empty();
        add("cache-partitioning", "Another site's cache is kept apart for each site", fSettings.partition, ran ? fCacheHits >= 2 : -1,
            std::to_string(fCacheHits) + (fCacheHits == 1 ? " request" : " requests") + " for a cacheable script loaded on both sites");
    }
    // Fingerprinting (#322, #323).
    const bool fingerprinting = fSettings.fingerprinting;
    const bool both = fpA.is_object() && !fpA.empty() && fpB.is_object() && !fpB.empty();
    add("fingerprint-canvas", "Canvas read-back differs between sites (noise)", fingerprinting,
        both ? fpA.value("canvas", "") != fpB.value("canvas", "") : -1, "first site " + text(fpA.value("canvas", json())) + ", second "
        + text(fpB.value("canvas", json())));
    add("fingerprint-audio", "Audio rendering differs between sites (noise)", fingerprinting,
        both ? fpA.value("audio", "") != fpB.value("audio", "") : -1, "first site " + text(fpA.value("audio", json())) + ", second "
        + text(fpB.value("audio", json())));
    {
        const std::string webgl = text(fpA.value("webgl", json()));
        add("fingerprint-webgl", "WebGL names a generic graphics card", fingerprinting,
            both ? Contains(webgl, "Apple GPU") || Contains(webgl, "WebKit WebGL") || webgl == "none" : -1, webgl);
    }
    {
        const json fonts = fpA.value("fonts", json::array());
        add("fingerprint-fonts", "Pages see only the shared font families", fingerprinting, both ? fonts.empty() : -1,
            fonts.empty() ? "no installed families beyond the shared ones" : "found " + fonts.dump());
    }
    add("fingerprint-cores", "Processor count is the common value (8)", fingerprinting, both ? fpA.value("cores", 0) == 8 : -1,
        text(fpA.value("cores", json())));
    // WebRTC (#339).
    {
        const json rtc = a.value("rtc", json::object());
        bool raw = false;
        for (const auto& address : rtc.value("addresses", json::array())) {
            const std::string name = text(address);
            if (!name.empty() && name.size() > 6 && name.compare(name.size() - 6, 6, ".local") != 0) raw = true;
        }
        add("webrtc", "WebRTC shows no local addresses (mDNS names)", fSettings.webrtcPolicy != "default",
            rtc.empty() ? -1 : !raw, rtc.value("available", false) ? "candidates " + rtc.value("addresses", json::array()).dump() : "no WebRTC");
    }
    // What a site sees (information).
    if (both) {
        std::string language;
        if (auto start = records('A', "start"); !start.empty()) language = header(start.front(), "accept-language");
        checks.push_back({{"id", "seen"}, {"name", "What a site sees"}, {"expected", false}, {"status", "info"},
            {"detail", "time zone " + text(fpA.value("timeZone", json())) + " (offset " + text(fpA.value("offset", json())) + "), languages "
                + text(fpA.value("languages", json())) + ", Accept-Language " + language + ", screen " + text(fpA.value("screen", json()))
                + ", platform " + text(fpA.value("platform", json())) + ", user agent " + text(fpA.value("userAgent", json()))}});
    }
    const json untested = {"HTTPS upgrades (needs a certificate Summit trusts for a test name)",
        "requests outside the proxy or Tor (needs a proxy fixture; Tor windows cannot reach the loopback test server)",
        "HSTS, Alt-Svc and HTTP/3 memory as supercookies", "state left after clearing data", "bounce tracking"};
    return {{"finished", fFinished}, {"settings", {{"private", fSettings.privateWindow}, {"gpc", fSettings.gpc},
        {"preventCrossSiteTracking", fSettings.preventCrossSiteTracking}, {"partition", fSettings.partition},
        {"removeTrackingParameters", fSettings.removeTrackingParameters}, {"fingerprinting", fSettings.fingerprinting},
        {"webrtcPolicy", fSettings.webrtcPolicy}}},
        {"checks", checks}, {"failures", failures}, {"untested", untested}};
}

std::string Run::ResultsPage() const
{
    const json results = ResultsLocked();
    std::string rows;
    for (const auto& check : results["checks"]) {
        const std::string status = check.value("status", "");
        const char* label = status == "protected" ? "Protected" : status == "exposed" ? "Exposed" : status == "off" ? "Off in your settings"
            : status == "info" ? "" : "Not run";
        const char* colour = status == "protected" ? "#1a7f37" : status == "exposed" ? "#c62828" : "#666";
        rows += "<tr><td>" + Escape(check.value("name", "")) + "<div class=d>" + Escape(check.value("detail", "")) + "</div></td><td style=\"color:"
            + colour + "\"><b>" + label + "</b></td></tr>";
    }
    std::string untested;
    for (const auto& item : results["untested"]) untested += "<li>" + Escape(item.get<std::string>()) + "</li>";
    const size_t failures = results["failures"].size();
    return "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Summit privacy test</title><style>"
        "body{font:15px sans-serif;margin:2em auto;max-width:52em;color:#222}table{border-collapse:collapse;width:100%}"
        "td{border-bottom:1px solid #ddd;padding:.5em;vertical-align:top}.d{color:#666;font-size:12px;word-break:break-all}</style></head><body>"
        "<h1>Privacy test</h1><p>" + std::string(failures ? std::to_string(failures) + (failures == 1 ? " protection" : " protections")
            + " that your settings turn on did not hold." : "Every protection your settings turn on held.")
        + " Summit tested itself against a test server of its own on this computer (" + Escape(SiteA()) + " and " + Escape(SiteB())
        + " as two sites); nothing was sent to another computer, and the test's cookies and storage were removed.</p><table>" + rows
        + "</table><h2>Not tested here</h2><ul>" + untested + "</ul>"
        // What the second site's frame stored in its partition goes too.
        "<iframe hidden src=\"" + SiteB() + "/" + fToken + "/cleanup\"></iframe></body></html>";
}

Service& Service::Shared()
{
    static Service service;
    return service;
}

std::shared_ptr<Run> Service::Current() const
{
    std::lock_guard lock(fLock);
    return fRun;
}

std::string Service::Start(const Settings& settings, std::string* error)
{
    std::random_device random;
    char token[33];
    for (int i = 0; i < 4; ++i) std::snprintf(token + i * 8, 9, "%08x", unsigned(random()));
    // The run is made once the port is known; requests before that find none.
    auto holder = std::make_shared<std::shared_ptr<Run>>();
    auto holderLock = std::make_shared<std::mutex>();
    mcp::HttpOptions options;
    options.address = "127.0.0.1";
    options.port = 0;
    options.handler = [holder, holderLock](const mcp::HttpRequest& request, bool& keepAlive) {
        std::shared_ptr<Run> run;
        {
            std::lock_guard lock(*holderLock);
            run = *holder;
        }
        if (!run) {
            keepAlive = false;
            return std::string("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        }
        return run->Respond(request, keepAlive);
    };
    auto server = std::make_unique<mcp::HttpServer>(nullptr, options);
    if (std::string failed = server->Start(); !failed.empty()) {
        if (error) *error = failed;
        return { };
    }
    auto run = std::make_shared<Run>(settings, token, server->BoundPort());
    {
        std::lock_guard lock(*holderLock);
        *holder = run;
    }
    {
        std::lock_guard lock(fLock);
        if (fServer) fServer->Stop();
        fServer = std::move(server);
        fRun = run;
    }
    std::thread([this, run] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
        while (std::chrono::steady_clock::now() < deadline && !run->Finished() && Current() == run)
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (run->Finished()) std::this_thread::sleep_for(std::chrono::minutes(1));
        StopIfStill(run);
    }).detach();
    return run->StartURL();
}

void Service::StopIfStill(const std::shared_ptr<Run>& run)
{
    std::lock_guard lock(fLock);
    if (fRun != run || !fServer) return;
    fServer->Stop();
    fServer.reset();
}
}
