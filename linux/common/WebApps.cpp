// Summit for Linux: websites installed as apps (#75). See WebApps.h.
#include "WebApps.h"

#include "Browser.h"
#include "core/Favicon.h"
#include "core/NetworkSettings.h"
#include "core/WebAppManifest.h"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unistd.h>

namespace summit::desktop {

namespace {

// What Install as App… needs of the page (an async function's body): its
// manifest, icons and title. As air/OS's.
const char* kPageScript = R"js(
const link = document.querySelector('link[rel~="manifest"]');
let manifest = null, manifestURL = '';
if (link && link.href) {
  manifestURL = link.href;
  try {
    const response = await fetch(link.href, { credentials: link.crossOrigin === 'use-credentials' ? 'include' : 'same-origin' });
    if (response.ok) manifest = await response.json();
  } catch (error) { }
}
const icons = [...document.querySelectorAll('link[rel~="icon"], link[rel~="apple-touch-icon"]')]
  .map((icon) => ({ src: icon.href, sizes: icon.sizes ? icon.sizes.value : '', type: icon.type || '' }));
const named = document.querySelector('meta[name="application-name"], meta[name="apple-mobile-web-app-title"]');
return JSON.stringify({ manifest, manifestURL, icons, title: document.title, appName: named ? named.content : '', url: location.href });
)js";

size_t Collect(char* data, size_t size, size_t count, void* target)
{
    auto* body = static_cast<std::string*>(target);
    if (body->size() + size * count > (4u << 20))
        return 0;
    body->append(data, size * count);
    return size * count;
}

std::string Download(const std::string& url)
{
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    std::string body;
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl)
        return body;
    auto* handle = curl.get();
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    summit::network::ApplyToCurl(handle, url);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, summit::network::kBackgroundUserAgent);
    curl_easy_setopt(handle, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    for (const char* bundle : { "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem",
             "/etc/ssl/cert.pem" }) {
        if (access(bundle, R_OK) == 0) {
            curl_easy_setopt(handle, CURLOPT_CAINFO, bundle);
            break;
        }
    }
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, Collect);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &body);
    long status = 0;
    if (curl_easy_perform(handle) != CURLE_OK || curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK
        || status < 200 || status >= 300)
        body.clear();
    return body;
}

std::filesystem::path ApplicationsFolder()
{
    return std::filesystem::path(g_get_user_data_dir()) / "applications";
}

// A desktop entry's value: one line, its backslashes escaped.
std::string EntryValue(const std::string& text)
{
    std::string value;
    for (char c : text) {
        if (c == '\n' || c == '\r' || c == '\t')
            value += ' ';
        else if (c == '\\')
            value += "\\\\";
        else
            value += c;
    }
    return value;
}

// The command that starts this Summit: the launcher beside it (which picks
// the desktop's interface), else this program.
std::string SummitCommand()
{
    std::error_code error;
    auto self = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error)
        return "summit";
    auto launcher = self.parent_path() / "summit";
    if (access(launcher.c_str(), X_OK) == 0)
        return launcher.string();
    return self.string();
}

bool ValidId(const std::string& id)
{
    return !id.empty() && id.size() <= 64
        && std::all_of(id.begin(), id.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)); });
}

} // namespace

WebApps::WebApps(Browser& browser)
    : fBrowser(browser)
    , fAlive(std::make_shared<bool>(true))
{
}

WebApps::~WebApps()
{
    *fAlive = false;
}

const std::vector<summit::WebApp>& WebApps::apps() const
{
    return fBrowser.profile().webApps;
}

std::string WebApps::desktopFile(const std::string& id)
{
    return (ApplicationsFolder() / ("works.airos.Summit.app-" + id + ".desktop")).string();
}

void WebApps::install(Tab& tab)
{
    auto* delegate = tab.window().delegate();
    const std::string url = tab.url();
    if (!delegate || !tab.view())
        return;
    if (tab.unrecorded() || !tab.window().webApp().empty()
        || !(g_str_has_prefix(url.c_str(), "https://") || g_str_has_prefix(url.c_str(), "http://"))) {
        delegate->notice("This page cannot be installed as an app.");
        return;
    }
    struct Context {
        WebApps* apps;
        std::weak_ptr<bool> alive;
        uint64_t windowId;
    };
    auto* context = new Context { this, fAlive, tab.window().id() };
    webkit_web_view_call_async_javascript_function(tab.view(), kPageScript, -1, nullptr, "summit-web-app", nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object), result, &error);
            auto alive = context->alive.lock();
            if (!alive || !*alive)
                return;
            std::string info;
            if (value && jsc_value_is_string(value)) {
                g_autofree char* text = jsc_value_to_string(value);
                info = text ? text : "";
            }
            context->apps->installPlan(context->windowId, info, error ? error->message : "");
        }, context);
}

void WebApps::installPlan(uint64_t windowId, const std::string& pageInfo, const std::string& scriptError)
{
    Window* window = nullptr;
    for (auto& candidate : fBrowser.windows())
        if (candidate->id() == windowId)
            window = candidate.get();
    if (!window || !window->delegate())
        return;
    const auto plan = pageInfo.empty() ? summit::WebAppPlan() : summit::PlanWebApp(pageInfo);
    if (plan.name.empty() || plan.startURL.empty()) {
        window->delegate()->notice(std::string("This page cannot be installed as an app")
            + (scriptError.empty() ? std::string(".") : ": " + scriptError));
        return;
    }
    std::weak_ptr<bool> alive = fAlive;
    // (No check box: a question whose answer is the suggested one.)
    window->delegate()->confirmWithOption("Install “" + plan.name + "” as an app?",
        "It opens in a window of its own, with its own icon among your applications, and keeps your sign-ins.\n\n" + plan.startURL,
        "Install", std::string(), [this, alive, plan, windowId](bool accepted, bool) {
            auto still = alive.lock();
            if (!accepted || !still || !*still)
                return;
            summit::WebApp app;
            app.name = plan.name;
            app.startURL = plan.startURL;
            app.scope = plan.scope;
            // An identifier no other app has.
            do {
                app.id.clear();
                static constexpr char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
                for (int i = 0; i < 12; ++i)
                    app.id += digits[g_random_int_range(0, 36)];
            } while (fBrowser.profile().FindWebApp(app.id));
            app.launcher = desktopFile(app.id);
            const auto iconFolder = fBrowser.dataDirectory() / "Apps";
            std::error_code ignored;
            std::filesystem::create_directories(iconFolder, ignored);
            const std::string iconBase = (iconFolder / app.id).string();
            // The icon is downloaded on a thread of its own; the rest is the
            // main thread's.
            std::thread([this, alive, app, iconURL = plan.iconURL, iconBase, windowId] {
                struct Done {
                    WebApps* apps;
                    std::weak_ptr<bool> alive;
                    summit::WebApp app;
                    std::string icon;
                    uint64_t windowId;
                };
                auto* done = new Done { this, alive, app, iconURL.empty() ? std::string() : saveIcon(iconURL, iconBase), windowId };
                g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
                    auto* done = static_cast<Done*>(data);
                    auto still = done->alive.lock();
                    if (!still || !*still)
                        return G_SOURCE_REMOVE;
                    auto& browser = done->apps->fBrowser;
                    std::string error;
                    Window* window = nullptr;
                    for (auto& candidate : browser.windows())
                        if (candidate->id() == done->windowId)
                            window = candidate.get();
                    if (!done->apps->writeDesktopEntry(done->app, done->icon, error)) {
                        if (window && window->delegate())
                            window->delegate()->notice(error);
                        return G_SOURCE_REMOVE;
                    }
                    browser.profile().webApps.push_back(done->app);
                    browser.saveProfile();
                    if (window && window->delegate())
                        window->delegate()->notice("Installed " + done->app.name + ": it is among your applications.");
                    if (browser.openWebAppWindow)
                        browser.openWebAppWindow(done->app.id);
                    return G_SOURCE_REMOVE;
                }, done, [](gpointer data) { delete static_cast<Done*>(data); });
            }).detach();
        });
}

std::string WebApps::saveIcon(const std::string& iconURL, const std::string& base)
{
    const std::string data = Download(iconURL);
    if (data.empty())
        return {};
    auto write = [](const std::string& path, std::string_view bytes) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), bytes.size());
        return file.good() ? path : std::string();
    };
    static const char pngMagic[] = "\x89PNG\r\n\x1a\n";
    // Desktops draw PNG and SVG themselves; an .ico's best picture becomes a PNG.
    if (data.compare(0, 8, pngMagic, 8) == 0)
        return write(base + ".png", data);
    if (summit::IsSvg(data))
        return write(base + ".svg", data);
    if (summit::IsIco(data)) {
        auto entry = summit::SelectIcoEntry(data, 256);
        if (entry.kind == summit::IcoEntryKind::PNG)
            return write(base + ".png", entry.bytes);
        summit::Image image;
        if (entry.kind == summit::IcoEntryKind::DIB && summit::DecodeDIB(entry.bytes, image))
            return write(base + ".png", summit::EncodePNG(image));
    }
    return {};
}

bool WebApps::writeDesktopEntry(const summit::WebApp& app, const std::string& icon, std::string& error) const
{
    std::error_code ignored;
    std::filesystem::create_directories(ApplicationsFolder(), ignored);
    std::string text = "[Desktop Entry]\nType=Application\nVersion=1.0\n";
    text += "Name=" + EntryValue(app.name) + "\n";
    text += "Comment=" + EntryValue(app.startURL) + "\n";
    text += "Exec=" + SummitCommand() + " --app=" + app.id + "\n";
    text += "Icon=" + (icon.empty() ? std::string("works.airos.Summit") : EntryValue(icon)) + "\n";
    text += "Categories=Network;WebBrowser;\nStartupNotify=true\n";
    text += "X-Summit-App=" + app.id + "\n";
    g_autoptr(GError) failure = nullptr;
    if (!g_file_set_contents(app.launcher.c_str(), text.data(), text.size(), &failure)) {
        error = "Could not write " + app.launcher + ".";
        return false;
    }
    return true;
}

bool WebApps::remove(const std::string& id)
{
    auto& apps = fBrowser.profile().webApps;
    auto found = std::find_if(apps.begin(), apps.end(), [&](const summit::WebApp& app) { return app.id == id; });
    if (found == apps.end() || !ValidId(id))
        return false;
    std::error_code ignored;
    // Only the files Summit made for it.
    if (found->launcher == desktopFile(id))
        std::filesystem::remove(found->launcher, ignored);
    for (const char* extension : { ".png", ".svg" })
        std::filesystem::remove(fBrowser.dataDirectory() / "Apps" / (id + extension), ignored);
    apps.erase(found);
    fBrowser.saveProfile();
    return true;
}

} // namespace summit::desktop
