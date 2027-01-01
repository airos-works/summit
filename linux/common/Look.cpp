// Summit for Linux: website colours (#643), Page Tweaks (#637) and media
// and call cards (#646); see Look.h.
#include "FileWork.h"
#include "common/Look.h"

#include "common/Browser.h"
#include "WorldScripts.h"
#include "core/ContentBlockerService.h"

#include <fstream>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace summit::desktop {

namespace {

constexpr const char* kTweaksWorld = "summit-page-tweaks";
constexpr const char* kLookWorld = "summit-look";
constexpr int64_t kAudibleDelay = 1000; // ms
constexpr guint kPollInterval = 1000; // ms
// Durations this long are live streams: no progress line.
constexpr double kLiveDuration = 900000;

// The page's background, for a page without theme-color: the body's, else
// the root's, as "r,g,b,a" (a 0 to 1).
constexpr const char* kBackgroundScript = R"JS((() => {
  for (const element of [document.body, document.documentElement]) {
    if (!element) continue;
    const match = getComputedStyle(element).backgroundColor.match(/[\d.]+/g);
    if (match && match.length >= 3 && (match.length < 4 || parseFloat(match[3]) > 0.5)) return match.slice(0, 4).join(',');
  }
  return '';
})())JS";

// As air/OS's media card script (src/ui/BrowserWindowMediaCards.cpp): the
// page's Media Session metadata, its playing media element, whether it has
// one video for Picture in Picture, and its artwork as a 64-pixel PNG once
// loaded (sent once).
constexpr const char* kMediaCardScript = R"JS((() => {
  const w = window, session = navigator.mediaSession, meta = session && session.metadata;
  const media = Array.from(document.querySelectorAll('video, audio'));
  const element = media.find(e => !e.paused && !e.muted) || media.find(e => !e.paused) || media.find(e => e.currentTime > 0) || null;
  const videos = media.filter(e => e.localName === 'video' && e.readyState > 0 && !e.hasAttribute('disablepictureinpicture'));
  let art = '';
  if (meta && meta.artwork && meta.artwork.length) {
    let best = null, bestSize = 0;
    for (const item of meta.artwork) {
      const size = parseInt(String(item.sizes || '').split(/[x ]/i)[0], 10) || 0;
      if (!best || (size <= 256 && size > bestSize)) { best = item; bestSize = size; }
    }
    try { art = best ? new URL(best.src, location.href).href : ''; } catch (e) { art = ''; }
    if (!/^https?:/.test(art)) art = '';
  }
  if (art !== w.__summitCardArtSource) {
    w.__summitCardArtSource = art; w.__summitCardArt = ''; w.__summitCardArtSent = false;
    if (art) {
      const image = new Image();
      image.crossOrigin = 'anonymous';
      image.onload = () => {
        try {
          const canvas = document.createElement('canvas');
          canvas.width = canvas.height = 64;
          const scale = Math.max(64 / image.naturalWidth, 64 / image.naturalHeight);
          const width = image.naturalWidth * scale, height = image.naturalHeight * scale;
          canvas.getContext('2d').drawImage(image, (64 - width) / 2, (64 - height) / 2, width, height);
          if (w.__summitCardArtSource === art) w.__summitCardArt = canvas.toDataURL('image/png');
        } catch (e) {}
      };
      image.src = art;
    }
  }
  const result = { title: meta ? String(meta.title || '') : '', artist: meta ? String(meta.artist || '') : '', session: !!meta,
    artSource: art, time: element ? element.currentTime : -1,
    duration: element && isFinite(element.duration) ? element.duration : -1,
    paused: element ? element.paused : true, video: videos.length === 1 };
  if (w.__summitCardArt && !w.__summitCardArtSent) { result.art = w.__summitCardArt; w.__summitCardArtSent = true; }
  return JSON.stringify(result);
})())JS";

// For a tab's card: no more than it shows, and nothing is loaded.
constexpr const char* kPlayingScript = R"JS((() => {
  const media = Array.from(document.querySelectorAll('video, audio'));
  const e = media.find(m => !m.paused && !m.muted) || media.find(m => !m.paused) || media.find(m => m.currentTime > 0);
  if (!e) return '{}';
  const length = isFinite(e.duration) ? e.duration : -1, parts = e.seekable;
  return JSON.stringify({ paused: e.paused, time: e.currentTime, duration: length,
    seekable: length > 0 && parts.length > 0 && parts.end(parts.length - 1) - parts.start(0) > 1 });
})())JS";

// Play, pause, previous and next: the page's Media Session handler where it
// has one (MediaSession.callActionHandler), else its media element.
std::string MediaActionScript(const std::string& action)
{
    return "(async action => { const s = navigator.mediaSession;"
           " const media = Array.from(document.querySelectorAll('video, audio'));"
           " const e = media.find(m => !m.paused) || media.find(m => m.currentTime > 0) || null;"
           " if (action === 'toggle') action = (e ? e.paused : !s || s.playbackState !== 'playing') ? 'play' : 'pause';"
           " try { if (s) { await s.callActionHandler({ action }); return; } } catch (x) {}"
           " if (e && action === 'play') e.play(); else if (e && action === 'pause') e.pause(); })('" + action + "')";
}

std::string Base64Png(const std::string& dataURL)
{
    static const std::string prefix = "data:image/png;base64,";
    if (dataURL.rfind(prefix, 0) != 0 || dataURL.size() > 200000)
        return { };
    gsize size = 0;
    guchar* bytes = g_base64_decode(dataURL.c_str() + prefix.size(), &size);
    std::string png(reinterpret_cast<const char*>(bytes), size);
    g_free(bytes);
    return png.size() > 8 && png.compare(1, 3, "PNG") == 0 ? png : std::string();
}

std::string Shortened(std::string text)
{
    if (text.size() > 300)
        text.resize(300);
    g_autofree char* valid = g_utf8_make_valid(text.c_str(), -1);
    return valid;
}

// Each page's user content manager remembers what it was given.
struct GivenContent {
    WebKitUserStyleSheet* sheet = nullptr;
    WebKitUserScript *own = nullptr, *page = nullptr;
    bool operator==(const GivenContent&) const = default;
};
using Given = std::map<std::string, GivenContent>;

template<typename Content>
void Release(Content& content)
{
    if (content.sheet)
        webkit_user_style_sheet_unref(content.sheet);
    for (auto* script : { content.own, content.page })
        if (script)
            webkit_user_script_unref(script);
}

} // namespace

Look::Look(Browser& browser)
    : fBrowser(browser)
{
}

Look::~Look()
{
    *fAlive = false;
    if (fWatchSource)
        g_source_remove(fWatchSource);
    if (fSoonSource)
        g_source_remove(fSoonSource);
    for (auto& [id, window] : fWindows) {
        if (window.wait)
            g_source_remove(window.wait);
        if (window.poll)
            g_source_remove(window.poll);
    }
    for (auto& [host, content] : fHosts)
        Release(content);
}

Tab* Look::findTab(uint64_t id) const
{
    for (const auto& window : fBrowser.windows())
        if (Tab* tab = window->find(id); tab && !tab->mirror())
            return tab;
    return nullptr;
}

Look::TabState& Look::state(const Tab& tab)
{
    return fTabs[tab.id()];
}

// ---------------------------------------------------------------- website colours

void Look::pageCreated(Tab& tab)
{
    if (!fHostsBuilt)
        rebuildHosts();
    // Not in Tor windows, as on air/OS: a site could tell from it that the
    // visit is this profile's.
    if (!tab.isTor())
        applyTweaks(tab.view());
    g_signal_connect(tab.view(), "notify::theme-color", G_CALLBACK(+[](WebKitWebView*, GParamSpec*, gpointer data) {
        auto& look = Browser::shared().look();
        if (Tab* tab = look.findTab(GPOINTER_TO_SIZE(data)))
            look.colorChanged(*tab);
    }), GSIZE_TO_POINTER(tab.id()));
    colorChanged(tab);
}

void Look::colorChanged(Tab& tab)
{
    if (!tab.view())
        return;
    WebKitColor color { };
    if (webkit_web_view_get_theme_color(tab.view(), &color) && color.alpha > 0) {
        auto byte = [](double value) { return static_cast<uint32_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255)); };
        setColor(tab, (byte(color.red) << 24) | (byte(color.green) << 16) | (byte(color.blue) << 8) | 0xff);
    } else if (!tab.loading()) {
        // None: the page's background, once it has loaded (until then the
        // last page's colour stays, so nothing flickers).
        readBackground(tab);
    }
}

void Look::readBackground(Tab& tab)
{
    if (!tab.view() || !fBrowser.profile().useWebsiteColors || tab.isPrivate()) {
        setColor(tab, std::nullopt);
        return;
    }
    struct Context {
        std::shared_ptr<bool> alive;
        uint64_t tab;
        std::string url;
    };
    webkit_web_view_evaluate_javascript(tab.view(), kBackgroundScript, -1, HeldWorld(kLookWorld), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (!*context->alive)
                return;
            auto& look = Browser::shared().look();
            Tab* tab = look.findTab(context->tab);
            if (!tab || tab->url() != context->url)
                return;
            // theme-color came meanwhile.
            WebKitColor theme { };
            if (tab->view() && webkit_web_view_get_theme_color(tab->view(), &theme) && theme.alpha > 0)
                return;
            g_autofree char* text = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            int red = 0, green = 0, blue = 0;
            if (text && std::sscanf(text, "%d,%d,%d", &red, &green, &blue) == 3)
                look.setColor(*tab, (uint32_t(std::clamp(red, 0, 255)) << 24) | (uint32_t(std::clamp(green, 0, 255)) << 16)
                    | (uint32_t(std::clamp(blue, 0, 255)) << 8) | 0xff);
            else
                look.setColor(*tab, std::nullopt);
        }, new Context { fAlive, tab.id(), tab.url() });
}

void Look::setColor(Tab& tab, std::optional<uint32_t> color)
{
    auto& current = state(tab).color;
    if (current == color)
        return;
    current = color;
    if (tab.window().selected() == &tab && fBrowser.profile().useWebsiteColors)
        if (auto* delegate = tab.window().delegate())
            delegate->websiteColorChanged();
}

std::optional<uint32_t> Look::websiteColor(const Window& window) const
{
    if (!fBrowser.profile().useWebsiteColors || window.isPrivate() || window.isTor() || !window.webApp().empty())
        return std::nullopt;
    const Tab* tab = window.selected();
    if (!tab || tab->offTheRecord())
        return std::nullopt;
    auto found = fTabs.find(tab->id());
    return found == fTabs.end() ? std::nullopt : found->second.color;
}

ExtensionTheme Look::withWebsiteColor(ExtensionTheme theme, std::optional<uint32_t> color)
{
    if (!color)
        return theme;
    // Black or white text, whichever contrasts more (WCAG luminance).
    auto linear = [](uint32_t channel) {
        const double value = channel / 255.0;
        return value <= 0.03928 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    const double luminance = 0.2126 * linear(*color >> 24) + 0.7152 * linear((*color >> 16) & 0xff) + 0.0722 * linear((*color >> 8) & 0xff);
    const uint32_t text = (luminance + 0.05) / 0.05 >= 1.05 / (luminance + 0.05) ? 0x000000ff : 0xffffffff;
    for (const char* key : { "toolbar", "tab_selected" })
        theme.colors[key] = *color;
    for (const char* key : { "toolbar_text", "icons", "tab_text" })
        theme.colors[key] = text;
    return theme;
}

// ---------------------------------------------------------------- Page Tweaks

void Look::settingsChanged()
{
    rebuildHosts();
    applyTweaksToAll();
    // Website colours turned on: each page's colour now.
    if (fBrowser.profile().useWebsiteColors && !fUsedWebsiteColors)
        for (const auto& window : fBrowser.windows())
            for (const auto& tab : window->tabs())
                if (tab->view() && !tab->isPrivate())
                    colorChanged(*tab);
    fUsedWebsiteColors = fBrowser.profile().useWebsiteColors;
    for (const auto& window : fBrowser.windows()) {
        for (const auto& tab : window->tabs())
            fBrowser.applyZoom(*tab);
        if (auto* delegate = window->delegate()) {
            delegate->websiteColorChanged();
            delegate->pageTweaksChanged();
        }
    }
}

void Look::rebuildHosts()
{
    fHostsBuilt = true;
    // The tweaks' sheets and scripts, made again where they changed.
    std::map<std::string, HostContent> wanted;
    for (const auto& [host, tweak] : fBrowser.profile().pageTweaks) {
        HostContent content;
        content.sheetSource = summit::PageTweakStyleSheet(tweak);
        content.scriptSources = summit::PageTweakScripts(tweak);
        const auto& [own, page] = content.scriptSources;
        if (content.sheetSource.empty() && own.empty() && page.empty())
            continue;
        if (auto old = fHosts.find(host); old != fHosts.end() && old->second.sheetSource == content.sheetSource
            && old->second.scriptSources.own == own && old->second.scriptSources.page == page) {
            content = old->second;
            old->second.sheet = nullptr;
            old->second.own = old->second.page = nullptr;
        } else {
            const std::string pattern = summit::PageTweakPatterns(host);
            const char* allow[] = { pattern.c_str(), nullptr };
            if (!content.sheetSource.empty())
                content.sheet = webkit_user_style_sheet_new(content.sheetSource.c_str(), WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
                    WEBKIT_USER_STYLE_LEVEL_USER, allow, nullptr);
            if (!own.empty())
                content.own = webkit_user_script_new_for_world(own.c_str(), WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
                    WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, kTweaksWorld, allow, nullptr);
            if (!page.empty())
                // Allow Copy changes the page's Event.prototype, which
                // another world does not share.
                content.page = webkit_user_script_new(page.c_str(), WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
                    WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, allow, nullptr);
        }
        wanted.emplace(host, std::move(content));
    }
    for (auto& [host, content] : fHosts)
        Release(content);
    fHosts = std::move(wanted);
}

void Look::applyTweaksToAll()
{
    for (const auto& window : fBrowser.windows()) {
        for (const auto& tab : window->tabs())
            if (tab->view() && !tab->isTor())
                applyTweaks(tab->view());
        if (Tab* preview = window->preview(); preview && preview->view() && !preview->isTor())
            applyTweaks(preview->view());
    }
}

void Look::applyTweaks(WebKitWebView* view)
{
    auto* manager = view ? webkit_web_view_get_user_content_manager(view) : nullptr;
    if (!manager)
        return;
    auto* given = static_cast<Given*>(g_object_get_data(G_OBJECT(manager), "summit-page-tweaks"));
    if (!given) {
        if (fHosts.empty())
            return;
        given = new Given;
        g_object_set_data_full(G_OBJECT(manager), "summit-page-tweaks", given, [](gpointer data) {
            auto* given = static_cast<Given*>(data);
            for (auto& [host, content] : *given)
                Release(content);
            delete given;
        });
    }
    for (auto it = given->begin(); it != given->end();) {
        auto wanted = fHosts.find(it->first);
        if (wanted != fHosts.end() && it->second == GivenContent { wanted->second.sheet, wanted->second.own, wanted->second.page }) {
            ++it;
            continue;
        }
        if (it->second.sheet)
            webkit_user_content_manager_remove_style_sheet(manager, it->second.sheet);
        for (auto* script : { it->second.own, it->second.page })
            if (script)
                webkit_user_content_manager_remove_script(manager, script);
        Release(it->second);
        it = given->erase(it);
    }
    for (const auto& [host, content] : fHosts) {
        if (given->contains(host))
            continue;
        if (content.sheet)
            webkit_user_content_manager_add_style_sheet(manager, webkit_user_style_sheet_ref(content.sheet));
        for (auto* script : { content.own, content.page })
            if (script)
                webkit_user_content_manager_add_script(manager, webkit_user_script_ref(script));
        given->emplace(host, GivenContent { content.sheet, content.own, content.page });
    }
}

summit::PageTweak Look::tweak(const std::string& host) const
{
    const auto& tweaks = fBrowser.profile().pageTweaks;
    auto found = tweaks.find(host);
    return found == tweaks.end() ? summit::PageTweak { } : found->second;
}

bool Look::changeTweak(Tab& tab, const std::function<void(summit::PageTweak&)>& change)
{
    const std::string host = summit::PageTweakHost(tab.url());
    return !host.empty() && !tab.unrecorded() && changeTweak(host, change);
}

void Look::changeTweakSoon(Tab& tab, int summit::PageTweak::*part, int value)
{
    const std::string host = summit::PageTweakHost(tab.url());
    if (host.empty() || tab.unrecorded())
        return;
    if (host != fSoonHost)
        flushTweaks();
    fSoonHost = host;
    std::erase_if(fSoon, [&](const auto& each) { return each.first == part; });
    fSoon.emplace_back(part, value);
    if (!fSoonSource)
        fSoonSource = g_timeout_add(100, +[](gpointer data) -> gboolean {
            auto* self = static_cast<Look*>(data);
            self->fSoonSource = 0;
            self->flushTweaks();
            return G_SOURCE_REMOVE;
        }, this);
}

void Look::flushTweaks()
{
    if (fSoonSource)
        g_source_remove(std::exchange(fSoonSource, 0));
    const auto soon = std::exchange(fSoon, { });
    if (soon.empty())
        return;
    changeTweak(fSoonHost, [&](summit::PageTweak& tweak) {
        for (const auto& [part, value] : soon)
            tweak.*part = value;
    });
}

void Look::exportTweak(Tab& tab)
{
    flushTweaks();
    const std::string host = summit::PageTweakHost(tab.url());
    const uint64_t window = tab.window().id();
    if (host.empty() || tab.unrecorded() || !tab.window().delegate())
        return;
    if (tweak(host).Empty()) {
        tab.window().delegate()->notice("There are no tweaks of " + host + " to export.");
        return;
    }
    tab.window().delegate()->chooseFile("Export Page Tweaks", true, host + ".summit-tweaks.json",
        [this, host, window, text = std::make_shared<std::string>(summit::WritePageTweakFile(host, tweak(host)))](const std::string& path) {
            if (path.empty())
                return;
            WorkOnFile(path, [path, text] { return WriteWholeFile(path, *text); }, [this, host, window, alive = std::weak_ptr(fAlive)](std::string error) {
                if (const auto here = alive.lock(); here && *here)
                    fBrowser.tell(window, error.empty() ? "Exported the page tweaks of " + host + "." : "Could not export the page tweaks: " + error);
            });
        });
}

void Look::importTweak(Tab& tab)
{
    const uint64_t window = tab.window().id();
    if (tab.unrecorded() || !tab.window().delegate())
        return;
    tab.window().delegate()->chooseFile("Import Page Tweaks", false, { }, [this, window](const std::string& path) {
        if (path.empty())
            return;
        auto read = std::make_shared<std::optional<summit::PageTweakFile>>();
        WorkOnFile(path, [path, read] {
            std::ifstream file(path, std::ios::binary);
            std::string text(summit::kMaximumPageTweakFile + 1, '\0');
            file.read(text.data(), static_cast<std::streamsize>(text.size()));
            text.resize(static_cast<size_t>(std::max<std::streamsize>(0, file.gcount())));
            *read = summit::ReadPageTweakFile(text);
            return std::string();
        }, [this, window, read, alive = std::weak_ptr(fAlive)](std::string) {
            const auto here = alive.lock();
            if (!here || !*here)
                return;
            if (!*read) {
                fBrowser.tell(window, "This file has no page tweaks that Summit can read.");
                return;
            }
            const auto& [host, imported] = **read;
            const auto before = tweak(host);
            if (!changeTweak(host, [&](summit::PageTweak& tweak) { tweak = imported; })) {
                fBrowser.tell(window, "Too many sites with tweaks.");
                return;
            }
            const std::string said = "Imported the page tweaks of " + host + (imported.script.empty() ? "" : "; their script is off until you apply it");
            for (const auto& each : fBrowser.windows())
                if (each->id() == window && each->delegate()) {
                    each->delegate()->offerUndo(said, [this, host = host, before] {
                        changeTweak(host, [&](summit::PageTweak& tweak) { tweak = before; });
                    });
                    return;
                }
        });
    });
}

void Look::resetTweak(Tab& tab)
{
    fSoon.clear();
    const std::string host = summit::PageTweakHost(tab.url());
    const auto before = tweak(host);
    if (before.Empty() || !changeTweak(tab, [](summit::PageTweak& tweak) { tweak = { }; }) || !tab.window().delegate())
        return;
    tab.window().delegate()->offerUndo("Reset the page tweaks of " + host, [this, host, before] {
        changeTweak(host, [&](summit::PageTweak& tweak) { tweak = before; });
    });
}

bool Look::changeTweak(const std::string& host, const std::function<void(summit::PageTweak&)>& change)
{
    auto& tweaks = fBrowser.profile().pageTweaks;
    summit::PageTweak changed = tweak(host);
    const summit::PageTweak before = changed;
    change(changed);
    changed = summit::SanitizedTweak(std::move(changed));
    if (changed == before)
        return true;
    if (changed.Empty())
        tweaks.erase(host);
    else if (tweaks.size() < summit::kMaximumPageTweaks || tweaks.contains(host))
        tweaks[host] = changed;
    else
        return false;
    fBrowser.saveSoon();
    settingsChanged();
    // A script runs as a page starts: the site's open pages get what was
    // turned on now (what was turned off leaves them at their next load).
    const auto now = summit::PageTweakScripts(changed), old = summit::PageTweakScripts(before);
    const std::string own = now.own == old.own ? std::string() : now.own, page = now.page == old.page ? std::string() : now.page;
    if (!own.empty() || !page.empty()) {
        for (const auto& window : fBrowser.windows())
            for (const auto& other : window->tabs()) {
                if (!other->view() || other->unrecorded() || other->crashed() || summit::PageTweakHost(other->url()) != host)
                    continue;
                if (!own.empty())
                    webkit_web_view_evaluate_javascript(other->view(), own.c_str(), own.size(), HeldWorld(kTweaksWorld), nullptr, nullptr, nullptr, nullptr);
                if (!page.empty())
                    webkit_web_view_evaluate_javascript(other->view(), page.c_str(), page.size(), nullptr, nullptr, nullptr, nullptr, nullptr);
            }
    }
    return true;
}

double Look::textFactor(const std::string& url) const
{
    const std::string host = summit::PageTweakHost(url);
    return host.empty() ? 1 : tweak(host).TextSize() / 100.0;
}

std::string Look::scriptError(const Tab& tab) const
{
    const auto found = fTabs.find(tab.id());
    return found != fTabs.end() && found->second.scriptURL == tab.url() ? found->second.scriptError : std::string();
}

void Look::saveSiteScript(Tab& tab, const std::string& host, const std::string& source, bool enabled, bool inPrivate)
{
    if (tab.unrecorded() || host.empty() || host != summit::PageTweakHost(tab.url())) return;
    if (summit::ValidTweakScript(source) && changeTweak(tab, [&](summit::PageTweak& tweak) {
        tweak.script = source;
        tweak.runScript = enabled;
        tweak.runInPrivate = inPrivate;
    })) {
        runSiteScript(tab);
        return;
    }
    auto& current = state(tab);
    current.scriptURL = tab.url();
    current.scriptError = summit::ValidTweakScript(source) ? "Too many sites with tweaks." : "A script can be at most 32 KB.";
    if (auto* delegate = tab.window().delegate()) delegate->pageTweaksChanged();
}

void Look::runSiteScript(Tab& tab)
{
    auto& current = state(tab);
    const auto request = ++current.scriptRequest;
    current.scriptURL = tab.url();
    current.scriptError.clear();
    const auto host = summit::PageTweakHost(tab.url());
    const auto program = summit::TweakProgram(tweak(host), host, tab.isPrivate(), tab.isTor() || tab.offTheRecord());
    if (!tab.view() || program.empty()) {
        if (auto* delegate = tab.window().delegate()) delegate->pageTweaksChanged();
        return;
    }
    EvaluateText(tab.view(), program, "summit-site-script",
        [alive = fAlive, id = tab.id(), request, this](std::optional<std::string> error) {
            if (!*alive) return;
            auto* tab = findTab(id);
            if (!tab || state(*tab).scriptRequest != request) return;
            state(*tab).scriptError = error.value_or("Could not run this script in an isolated world.");
            if (auto* delegate = tab->window().delegate()) delegate->pageTweaksChanged();
        });
}

void Look::toggleEditText(Tab& tab)
{
    if (!tab.view())
        return;
    struct Context {
        std::shared_ptr<bool> alive;
        uint64_t tab;
        std::string url;
    };
    webkit_web_view_evaluate_javascript(tab.view(), summit::kPageTweakEditTextScript, -1, HeldWorld(kTweaksWorld), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (!*context->alive)
                return;
            auto& look = Browser::shared().look();
            Tab* tab = look.findTab(context->tab);
            if (!tab)
                return;
            g_autofree char* text = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            auto& state = look.state(*tab);
            state.editing = text && std::string(text) == "on";
            state.editingURL = context->url;
            if (auto* delegate = tab->window().delegate())
                delegate->pageTweaksChanged();
        }, new Context { fAlive, tab.id(), tab.url() });
}

bool Look::editingText(const Tab& tab) const
{
    auto found = fTabs.find(tab.id());
    return found != fTabs.end() && found->second.editing && found->second.editingURL == tab.url();
}

std::vector<HiddenElementRow> Look::hiddenElements(const Tab& tab) const
{
    const std::string host = summit::PageTweakHost(tab.url());
    std::vector<HiddenElementRow> rows;
    if (host.empty())
        return rows;
    std::vector<int> counts;
    if (auto found = fTabs.find(tab.id()); found != fTabs.end() && found->second.countsURL == tab.url()) {
        const std::string& text = found->second.counts;
        for (size_t start = 0; !text.empty() && start <= text.size();) {
            size_t end = text.find(',', start);
            if (end == std::string::npos)
                end = text.size();
            counts.push_back(std::atoi(text.substr(start, end - start).c_str()));
            start = end + 1;
        }
    }
    for (const auto& rule : summit::HiddenElementRules(summit::ContentBlockerService::Shared().MyFilters(), host)) {
        HiddenElementRow row { rule.line, rule.selector };
        if (rows.size() < counts.size())
            row.count = counts[rows.size()];
        rows.push_back(std::move(row));
    }
    return rows;
}

void Look::countHiddenElements(Tab& tab)
{
    const std::string host = summit::PageTweakHost(tab.url());
    std::vector<std::string> selectors;
    for (const auto& rule : summit::HiddenElementRules(summit::ContentBlockerService::Shared().MyFilters(), host))
        selectors.push_back(rule.selector);
    if (selectors.empty() || !tab.view())
        return;
    struct Context {
        std::shared_ptr<bool> alive;
        uint64_t tab;
        std::string url;
    };
    const std::string script = summit::HiddenElementCountScript(selectors);
    webkit_web_view_evaluate_javascript(tab.view(), script.c_str(), script.size(), HeldWorld(kTweaksWorld), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (!*context->alive)
                return;
            auto& look = Browser::shared().look();
            Tab* tab = look.findTab(context->tab);
            if (!tab || tab->url() != context->url)
                return;
            g_autofree char* text = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            auto& state = look.state(*tab);
            state.counts = text && strlen(text) < 10000 ? text : "";
            state.countsURL = context->url;
            if (auto* delegate = tab->window().delegate())
                delegate->pageTweaksChanged();
        }, new Context { fAlive, tab.id(), tab.url() });
}

void Look::removeHiddenElement(Tab& tab, size_t line)
{
    const std::string host = summit::PageTweakHost(tab.url());
    if (host.empty() || tab.unrecorded())
        return;
    auto& blocker = summit::ContentBlockerService::Shared();
    const auto filters = blocker.MyFilters();
    bool found = false;
    for (const auto& rule : summit::HiddenElementRules(filters, host))
        found |= rule.line == line;
    if (!found)
        return;
    blocker.SetMyFilters(summit::RemoveFilterLine(filters, line));
    state(tab).countsURL.clear();
    countHiddenElements(tab);
    if (auto* delegate = tab.window().delegate())
        delegate->pageTweaksChanged();
}

// ---------------------------------------------------------------- media and call cards

void Look::tabChanged(Tab& tab, unsigned changes)
{
    if (changes & LoadingChanged) {
        // Loaded: a page without theme-color shows its background (the
        // last page's colour was kept while it loaded).
        if (!tab.loading() && tab.view() && fBrowser.profile().useWebsiteColors)
            colorChanged(tab);
    }
    if ((changes & LoadingChanged) && tab.loading())
        state(tab).plays = {};
    if (changes & AudioChanged) {
        auto& tabState = state(tab);
        if (tab.playingAudio()) {
            tabState.plays.any = true;
            tabState.plays.paused = false;
        }
        if (tab.playingAudio() && !tabState.wasPlaying) {
            tabState.audibleSince = g_get_monotonic_time() / 1000;
            tabState.audibleOrder = ++fAudibleOrder;
            auto& window = fWindows[tab.window().id()];
            if (window.dismissed == tab.id())
                window.dismissed = 0;
        }
        tabState.wasPlaying = tab.playingAudio();
    }
    if (changes & (AudioChanged | CaptureChanged | CrashedChanged | UnloadedChanged))
        notifyMedia(tab.window());
}

void Look::fullscreenChanged(Tab& tab, bool fullscreen)
{
    auto& window = fWindows[tab.window().id()];
    window.fullscreen = fullscreen ? tab.id() : (window.fullscreen == tab.id() ? 0 : window.fullscreen);
    notifyMedia(tab.window());
}

void Look::pictureInPictureChanged()
{
    for (const auto& window : fBrowser.windows())
        notifyMedia(*window);
}

void Look::notifyMedia(Window& window)
{
    if (auto* delegate = window.delegate())
        delegate->mediaCardsChanged();
}

std::vector<MediaCard> Look::mediaCards(const Window& window)
{
    // Tabs gone since.
    for (auto it = fTabs.begin(); it != fTabs.end();)
        it = findTab(it->first) ? std::next(it) : fTabs.erase(it);
    auto& windowState = fWindows[window.id()];
    const int64_t now = g_get_monotonic_time() / 1000;
    auto usable = [&](const Tab& tab) {
        return tab.view() && !tab.crashed() && fBrowser.mayShow(tab) && !window.onScreen(tab) && windowState.fullscreen != tab.id()
            && !fBrowser.pictureInPicture().showing(tab);
    };
    // The card's tab keeps it while it has media, paused or not; else the
    // tab that started playing last, a second ago or more.
    Tab* media = window.find(windowState.card);
    if (media) {
        const auto& mediaState = state(*media);
        if (!media->playingAudio() && mediaState.title.empty() && mediaState.duration < 0)
            media = nullptr;
    }
    int64_t wait = 0;
    for (const auto& tab : window.tabs()) {
        const auto& tabState = state(*tab);
        if (!tab->playingAudio() || tab->id() == windowState.dismissed || (media && tabState.audibleOrder <= state(*media).audibleOrder))
            continue;
        if (now - tabState.audibleSince < kAudibleDelay) {
            wait = std::max<int64_t>(wait, kAudibleDelay - (now - tabState.audibleSince));
            continue;
        }
        media = tab.get();
    }
    if (wait && !windowState.wait) {
        struct Context {
            std::shared_ptr<bool> alive;
            uint64_t window;
        };
        windowState.wait = g_timeout_add_full(G_PRIORITY_DEFAULT, static_cast<guint>(wait) + 50, [](gpointer data) -> gboolean {
            auto* context = static_cast<Context*>(data);
            if (!*context->alive)
                return G_SOURCE_REMOVE;
            auto& look = Browser::shared().look();
            look.fWindows[context->window].wait = 0;
            for (const auto& window : Browser::shared().windows())
                if (window->id() == context->window)
                    look.notifyMedia(*window);
            return G_SOURCE_REMOVE;
        }, new Context { fAlive, window.id() }, [](gpointer data) { delete static_cast<Context*>(data); });
    }
    const uint64_t before = windowState.card;
    windowState.card = media ? media->id() : 0;
    if (media && windowState.card != before) {
        auto& mediaState = state(*media);
        mediaState.time = mediaState.duration = -1;
        mediaState.paused = !media->playingAudio();
    }
    std::vector<MediaCard> cards;
    if (media && usable(*media)) {
        const auto& mediaState = state(*media);
        MediaCard card;
        card.tab = media->id();
        card.title = !mediaState.title.empty() ? mediaState.title : media->displayTitle();
        card.artist = !mediaState.title.empty() ? mediaState.artist : summit::AddressHost(media->url());
        card.artwork = mediaState.artwork;
        card.playing = media->playingAudio() && !mediaState.paused;
        card.muted = media->muted();
        card.session = mediaState.session;
        card.video = mediaState.video;
        if (mediaState.duration > 0 && mediaState.duration < kLiveDuration && mediaState.time >= 0)
            card.position = std::clamp(mediaState.time / mediaState.duration, 0.0, 1.0);
        cards.push_back(std::move(card));
    }
    // A call: the first tab not on screen that uses the camera or microphone.
    for (const auto& tab : window.tabs()) {
        const auto camera = tab->capture(Capture::Camera), microphone = tab->capture(Capture::Microphone);
        if (!usable(*tab) || (camera == WEBKIT_MEDIA_CAPTURE_STATE_NONE && microphone == WEBKIT_MEDIA_CAPTURE_STATE_NONE))
            continue;
        MediaCard card;
        card.tab = tab->id();
        card.call = true;
        card.title = "Call · " + summit::AddressHost(tab->url());
        card.camera = camera != WEBKIT_MEDIA_CAPTURE_STATE_NONE;
        card.cameraMuted = camera == WEBKIT_MEDIA_CAPTURE_STATE_MUTED;
        card.microphone = microphone != WEBKIT_MEDIA_CAPTURE_STATE_NONE;
        card.microphoneMuted = microphone == WEBKIT_MEDIA_CAPTURE_STATE_MUTED;
        cards.push_back(std::move(card));
        break;
    }
    // The page is read once a second while its card shows it playing, and
    // never otherwise.
    const bool polling = media && usable(*media) && media->playingAudio();
    if (polling && !windowState.poll) {
        struct Context {
            std::shared_ptr<bool> alive;
            uint64_t window;
        };
        windowState.poll = g_timeout_add_full(G_PRIORITY_DEFAULT, kPollInterval, [](gpointer data) -> gboolean {
            auto* context = static_cast<Context*>(data);
            if (!*context->alive)
                return G_SOURCE_REMOVE;
            auto& look = Browser::shared().look();
            look.poll(look.fWindows[context->window].card);
            return G_SOURCE_CONTINUE;
        }, new Context { fAlive, window.id() }, [](gpointer data) { delete static_cast<Context*>(data); });
        poll(windowState.card);
    } else if (!polling && windowState.poll) {
        g_source_remove(std::exchange(windowState.poll, 0));
    } else if (polling && windowState.card != before) {
        poll(windowState.card);
    }
    return cards;
}

void Look::poll(uint64_t id)
{
    Tab* tab = findTab(id);
    if (!tab || !tab->view())
        return;
    struct Context {
        std::shared_ptr<bool> alive;
        uint64_t tab;
    };
    webkit_web_view_evaluate_javascript(tab->view(), kMediaCardScript, -1, HeldWorld(kLookWorld), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (!*context->alive)
                return;
            g_autofree char* text = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            if (text)
                Browser::shared().look().pollResult(context->tab, text);
        }, new Context { fAlive, id });
}

void Look::pollResult(uint64_t id, const std::string& json)
{
    Tab* tab = findTab(id);
    if (!tab)
        return;
    const auto data = nlohmann::json::parse(json, nullptr, false);
    if (!data.is_object())
        return;
    auto& tabState = state(*tab);
    auto text = [&](const char* key) {
        const auto found = data.find(key);
        return Shortened(found != data.end() && found->is_string() ? found->get<std::string>() : std::string());
    };
    auto number = [&](const char* key) {
        const auto found = data.find(key);
        return found != data.end() && found->is_number() ? found->get<double>() : -1.0;
    };
    auto flag = [&](const char* key, bool fallback) {
        const auto found = data.find(key);
        return found != data.end() && found->is_boolean() ? found->get<bool>() : fallback;
    };
    const auto before = tabState;
    tabState.title = text("title");
    tabState.artist = text("artist");
    tabState.session = flag("session", false);
    tabState.video = flag("video", false);
    tabState.paused = flag("paused", true);
    tabState.time = number("time");
    tabState.duration = number("duration");
    if (const auto source = text("artSource"); source != tabState.artSource) {
        tabState.artSource = source;
        tabState.artwork.clear();
    }
    if (auto art = data.find("art"); art != data.end() && art->is_string())
        if (auto png = Base64Png(art->get<std::string>()); !png.empty())
            tabState.artwork = std::move(png);
    if (tabState.title != before.title || tabState.artist != before.artist || tabState.session != before.session
        || tabState.video != before.video || tabState.paused != before.paused || tabState.artwork != before.artwork
        || std::fabs(tabState.time - before.time) >= 0.5 || tabState.duration != before.duration)
        notifyMedia(tab->window());
}

// ---------------------------------------------------------------- what a tab plays, for its card

Look::Playing Look::playing(const Tab& tab) const
{
    const auto found = fTabs.find(tab.id());
    return found != fTabs.end() && tab.view() && !tab.crashed() ? found->second.plays : Playing {};
}

void Look::watch(uint64_t id)
{
    fWatched = id;
    if (!id) {
        if (fWatchSource)
            g_source_remove(std::exchange(fWatchSource, 0));
        return;
    }
    readPlaying();
    if (!fWatchSource)
        fWatchSource = g_timeout_add(kPollInterval, [](gpointer look) -> gboolean {
            static_cast<Look*>(look)->readPlaying();
            return G_SOURCE_CONTINUE;
        }, this);
}

void Look::readPlaying()
{
    Tab* tab = findTab(fWatched);
    if (!tab || !playing(*tab).any)
        return;
    struct Context {
        std::shared_ptr<bool> alive;
        uint64_t tab;
    };
    webkit_web_view_evaluate_javascript(tab->view(), kPlayingScript, -1, HeldWorld(kLookWorld), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (!*context->alive)
                return;
            auto& look = Browser::shared().look();
            Tab* tab = look.findTab(context->tab);
            g_autofree char* text = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            const auto read = nlohmann::json::parse(text ? text : "", nullptr, false);
            if (!tab || !read.is_object())
                return;
            const auto number = [&](const char* key) {
                const auto found = read.find(key);
                return found != read.end() && found->is_number() ? found->get<double>() : -1.0;
            };
            const auto flag = [&](const char* key) {
                const auto found = read.find(key);
                return found != read.end() && found->is_boolean() && found->get<bool>();
            };
            Playing now { read.contains("paused"), flag("paused"), flag("seekable"), number("time"), number("duration") };
            // (A stream's or a broken length has no place to go to.)
            if (now.duration <= 0 || now.duration >= kLiveDuration) {
                now.duration = -1;
                now.seekable = false;
            }
            auto& plays = look.state(*tab).plays;
            if (plays == now)
                return;
            plays = now;
            if (auto* delegate = tab->window().delegate())
                delegate->tabCardChanged(*tab);
        }, new Context { fAlive, tab->id() });
}

void Look::seek(Tab& tab, double seconds)
{
    auto& plays = state(tab).plays;
    if (!tab.view() || !plays.seekable || !std::isfinite(seconds))
        return;
    plays.time = std::clamp(seconds, 0.0, plays.duration);
    char number[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(number, sizeof number, "%.2f", plays.time);
    const std::string script = "(time => { const media = Array.from(document.querySelectorAll('video, audio'));"
        " const e = media.find(m => !m.paused && !m.muted) || media.find(m => !m.paused) || media.find(m => m.currentTime > 0);"
        " if (e) e.currentTime = time; })(" + std::string(number) + ")";
    webkit_web_view_evaluate_javascript(tab.view(), script.c_str(), script.size(), HeldWorld(kLookWorld), nullptr, nullptr, nullptr, nullptr);
}

void Look::mediaCommand(Tab& tab, const std::string& command)
{
    auto& windowState = fWindows[tab.window().id()];
    if (command == "show") {
        tab.window().select(tab);
        return;
    }
    if (command == "close") {
        windowState.dismissed = tab.id();
        windowState.card = 0;
    } else if ((command == "toggle" || command == "previous" || command == "next") && tab.view()) {
        const std::string script = MediaActionScript(command == "previous" ? "previoustrack" : command == "next" ? "nexttrack" : "toggle");
        webkit_web_view_evaluate_javascript(tab.view(), script.c_str(), script.size(), HeldWorld(kLookWorld), nullptr, nullptr, nullptr, nullptr);
        if (command == "toggle")
            state(tab).paused = !state(tab).paused;
        if (command == "toggle" && state(tab).plays.any)
            state(tab).plays.paused = !state(tab).plays.paused;
        // What the page did, a moment later.
        struct Context {
            std::shared_ptr<bool> alive;
            uint64_t tab;
        };
        g_timeout_add_full(G_PRIORITY_DEFAULT, 300, [](gpointer data) -> gboolean {
            auto* context = static_cast<Context*>(data);
            if (*context->alive) {
                Browser::shared().look().poll(context->tab);
                Browser::shared().look().readPlaying();
            }
            return G_SOURCE_REMOVE;
        }, new Context { fAlive, tab.id() }, [](gpointer data) { delete static_cast<Context*>(data); });
    } else if (command == "mute") {
        fBrowser.setMuted(tab, !tab.muted());
    } else if (command == "pip") {
        fBrowser.pictureInPicture().startLargest(tab);
    } else if (command == "microphone" || command == "camera") {
        const auto which = command == "camera" ? Capture::Camera : Capture::Microphone;
        const auto now = tab.capture(which);
        if (now != WEBKIT_MEDIA_CAPTURE_STATE_NONE)
            fBrowser.setCapture(tab, which, now == WEBKIT_MEDIA_CAPTURE_STATE_MUTED ? WEBKIT_MEDIA_CAPTURE_STATE_ACTIVE : WEBKIT_MEDIA_CAPTURE_STATE_MUTED);
    }
    notifyMedia(tab.window());
}

} // namespace summit::desktop
