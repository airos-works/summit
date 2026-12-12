// Summit for Linux: Block Element… (ElementPicker.h), after air/OS's
// src/ui/BrowserWindowElementPicker.cpp and BlockElementWindow.cpp.
#include "ElementPicker.h"

#include "Browser.h"
#include "Protections.h"
#include "core/ContentBlockerService.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace summit::desktop {

using json = nlohmann::json;

namespace {

constexpr const char* kWorld = "summit-picker";
constexpr const char* kHint = "Click the element to block. ↑ and ↓ choose a larger or smaller one; Esc cancels.";

// The host name a rule names ("www.example.com"): no user, port or brackets.
std::string RuleHost(const std::string& url)
{
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos)
        return {};
    std::string host = url.substr(scheme + 3, url.find_first_of("/?#", scheme + 3) - scheme - 3);
    if (const size_t at = host.rfind('@'); at != std::string::npos)
        host.erase(0, at + 1);
    if (!host.empty() && host.front() == '[')
        host = host.substr(1, host.find(']') - 1);
    else if (const size_t colon = host.find(':'); colon != std::string::npos)
        host.erase(colon);
    for (auto& character : host)
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return host;
}

std::string CurrentURL(const Tab& tab)
{
    const char* current = tab.view() ? webkit_web_view_get_uri(tab.view()) : nullptr;
    return current ? current : tab.url();
}

} // namespace

ElementPicker::ElementPicker(Browser& browser)
    : fBrowser(browser)
    , fAlive(std::make_shared<bool>(true))
{
}

ElementPicker::~ElementPicker()
{
    *fAlive = false;
    if (fTimer)
        g_source_remove(fTimer);
}

void ElementPicker::pageCreated(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    // A page opened by another shares its manager. The engine drops a named
    // world nothing refers to between evaluations, and the picker with it.
    if (!manager || g_object_get_data(G_OBJECT(manager), kWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kWorld, GINT_TO_POINTER(1));
    webkit_user_content_manager_register_script_message_handler(manager, "summitPickerWorld", kWorld);
}

Tab* ElementPicker::tab() const
{
    if (!fTab)
        return nullptr;
    for (const auto& window : fBrowser.windows())
        if (Tab* tab = window->find(fTab))
            return tab;
    return nullptr;
}

std::string ElementPicker::selector(const std::string& rule)
{
    const size_t separator = rule.find("##");
    if (separator == std::string::npos)
        return {};
    std::string selector = rule.substr(separator + 2);
    selector.erase(0, selector.find_first_not_of(" \t"));
    const size_t end = selector.find_last_not_of(" \t");
    selector.erase(end == std::string::npos ? 0 : end + 1);
    return selector;
}

std::string ElementPicker::problem(const std::string& rule)
{
    if (rule.find_first_not_of(" \t") == std::string::npos)
        return "Enter a rule.";
    const auto problems = summit::ContentBlockerService::Problems(rule);
    return problems.empty() ? std::string() : "Summit cannot apply this rule: " + problems.front().second;
}

std::string ElementPicker::idleNote()
{
    return summit::ContentBlockerService::Shared().CurrentLevel() == summit::contentblocker::Level::Off
        ? "Blocking is off (Preferences › Privacy): the rule applies once it is on."
        : "";
}

void ElementPicker::script(Tab& tab, const char* action, const std::string& source, std::function<void(const std::string&, bool)> done)
{
    struct Context {
        std::weak_ptr<bool> alive;
        ElementPicker* picker;
        uint64_t session;
        std::string action;
        std::function<void(const std::string&, bool)> done;
    };
    auto* context = new Context { fAlive, this, fSession, action, std::move(done) };
    webkit_web_view_evaluate_javascript(tab.view(), source.c_str(), source.size(), kWorld, nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, &error);
            auto alive = context->alive.lock();
            if (!alive || !*alive || context->picker->fSession != context->session || !context->done)
                return;
            std::string text;
            if (value && jsc_value_is_string(value)) {
                g_autofree char* string = jsc_value_to_string(value);
                text = string ? string : "";
            }
            context->done(text, !value || error);
        }, context);
}

void ElementPicker::start(Tab& tab, double x, double y)
{
    if (fTab)
        stop(true);
    static const std::string source(BuiltInResource("content-blocker/picker.js"));
    if (source.empty() || !tab.view() || tab.crashed())
        return;
    fTab = tab.id();
    fSession = ++fNextSession;
    fURL = CurrentURL(tab);
    fAsked = false;
    fWaiting = true;
    fTicks = 0;
    // The menu's point is in the view's pixels; the picker wants the page's
    // (CSS) pixels.
    const double zoom = std::max(0.1, tab.zoom());
    char point[64];
    std::snprintf(point, sizeof(point), "%.1f, %.1f", x / zoom, y / zoom);
    script(tab, "start", source + "\n;JSON.stringify(summitPicker.start(" + point + "))", [this](const std::string& text, bool failed) {
        fWaiting = false;
        const auto result = json::parse(text, nullptr, false);
        // start() answers true.
        if (failed || !(result.is_object() || (result.is_boolean() && result.get<bool>()))) {
            // The page would not run it (not HTML, an error page).
            if (Tab* tab = this->tab(); tab && tab->window().delegate())
                tab->window().delegate()->notice("Block Element does not work on this page.");
            stop(false);
        }
    });
    if (auto* delegate = tab.window().delegate())
        delegate->notice(kHint);
    fTimer = g_timeout_add(150, [](gpointer data) -> gboolean {
        auto* self = static_cast<ElementPicker*>(data);
        if (!self->fTab) {
            self->fTimer = 0;
            return G_SOURCE_REMOVE;
        }
        self->poll();
        return G_SOURCE_CONTINUE;
    }, this);
}

void ElementPicker::poll()
{
    Tab* tab = this->tab();
    // The page went away (another page, a closed tab, a crash).
    if (!tab || !tab->view() || tab->crashed() || CurrentURL(*tab) != fURL) {
        stop(false);
        return;
    }
    // Another tab was chosen while picking.
    if (tab->window().selected() != tab && !fAsked) {
        stop(true);
        return;
    }
    // Once asked, a slower look is enough: Escape in the page cancels.
    if (fWaiting || (fAsked && ++fTicks % 4))
        return;
    fWaiting = true;
    script(*tab, "state", "JSON.stringify(globalThis.summitPicker ? summitPicker.state() : {state: 'cancelled'})",
        [this](const std::string& text, bool failed) {
            fWaiting = false;
            const auto result = json::parse(text, nullptr, false);
            Tab* tab = this->tab();
            if (!tab)
                return;
            if (failed || !result.is_object() || result.value("state", "") == "cancelled") {
                stop(false);
                return;
            }
            if (result.value("state", "") != "picked" || fAsked)
                return;
            Request request;
            request.session = fSession;
            std::string url = fURL;
            if (auto found = result.find("url"); found != result.end() && found->is_string())
                url = found->get<std::string>();
            request.host = RuleHost(url);
            if (auto found = result.find("candidates"); found != result.end() && found->is_array())
                for (const auto& entry : *found)
                    if (entry.is_object() && entry.contains("selector") && entry["selector"].is_string())
                        request.candidates.emplace_back(entry["selector"].get<std::string>(),
                            entry.contains("count") && entry["count"].is_number_integer() ? entry["count"].get<int>() : 0);
            fAsked = true;
            if (auto* delegate = tab->window().delegate())
                delegate->showBlockElement(request);
            else
                stop(true);
        });
}

void ElementPicker::preview(uint64_t session, const std::string& selector, std::function<void(int)> done)
{
    Tab* tab = this->tab();
    if (session != fSession || !tab || !tab->view())
        return;
    script(*tab, "preview", "JSON.stringify(summitPicker.preview(" + json(selector).dump() + "))",
        [done](const std::string& text, bool failed) {
            const auto result = json::parse(text, nullptr, false);
            if (done)
                done(!failed && result.is_number_integer() ? result.get<int>() : -1);
        });
}

void ElementPicker::finish(uint64_t session, const std::string& given)
{
    if (session != fSession || !fTab)
        return;
    std::string rule = given;
    rule.erase(0, rule.find_first_not_of(" \t"));
    const size_t end = rule.find_last_not_of(" \t");
    rule.erase(end == std::string::npos ? 0 : end + 1);
    std::string keep;
    if (!rule.empty() && problem(rule).empty()) {
        summit::ContentBlockerService::Shared().AddMyFilter(rule);
        // The page keeps hiding what the rule hides when the rule is for its
        // site ("example.com##.ad" on www.example.com, or every site).
        const size_t separator = rule.find("##");
        const std::string host = RuleHost(fURL);
        if (separator != std::string::npos) {
            bool here = separator == 0;
            const std::string domains = rule.substr(0, separator);
            for (size_t start = 0; start < domains.size() && !here;) {
                const size_t stop = std::min(domains.find(',', start), domains.size());
                const std::string domain = domains.substr(start, stop - start);
                here = !domain.empty() && domain.front() != '~'
                    && (host == domain || (host.size() > domain.size() && host.ends_with("." + domain)));
                start = stop + 1;
            }
            if (here)
                keep = selector(rule);
        }
    }
    stop(true, keep);
}

void ElementPicker::stop(bool finishInPage, const std::string& keep)
{
    if (!fTab)
        return;
    Tab* tab = this->tab();
    if (finishInPage && tab && tab->view() && !tab->crashed() && CurrentURL(*tab) == fURL) {
        // A new rule hides its elements from the next page load on (once the
        // lists are converted again); until then the picker keeps them
        // hidden on this one.
        std::string source = "if (globalThis.summitPicker) { summitPicker.finish();";
        if (!keep.empty())
            source += " summitPicker.preview(" + json(keep).dump() + ");";
        source += " }";
        webkit_web_view_evaluate_javascript(tab->view(), source.c_str(), source.size(), kWorld, nullptr, nullptr, nullptr, nullptr);
    }
    const uint64_t session = fSession;
    const bool asked = fAsked;
    fTab = 0;
    fSession = 0;
    fAsked = false;
    fWaiting = false;
    if (fTimer) {
        g_source_remove(fTimer);
        fTimer = 0;
    }
    if (asked && tab && tab->window().delegate())
        tab->window().delegate()->closeBlockElement(session);
}

void ElementPicker::tabLoadStarted(Tab& tab)
{
    if (tab.id() == fTab)
        stop(false);
}

void ElementPicker::tabRemoved(Tab& tab)
{
    if (tab.id() == fTab)
        stop(false);
}

} // namespace summit::desktop
