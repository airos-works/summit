#include "WebApps.h"
#include "Browser.h"
#include "Downloads.h"
#include "MainThread.h"
#include "Menu.h"
#include "Preferences.h"
#include "Script.h"
#include "core/Favicon.h"
#include "core/OwnRequest.h"
#include "core/WebAppIcon.h"
#include "core/WebAppManifest.h"
#include <bcrypt.h>
#include <nlohmann/json.hpp>
#include <shlobj.h>
#include <propsys.h>
#include <propkey.h>
#include <shellapi.h>
#include <wincrypt.h>
#include <wrl/client.h>
#include <fstream>
#include <thread>

// Websites as apps (#947): WebApps.h, docs/windows.md.
namespace summit::win {
namespace {
using Microsoft::WRL::ComPtr;

constexpr wchar_t kUninstall[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SummitApp-";
constexpr int kIconSide = 256;
constexpr size_t kIconBytes = size_t(kIconSide) * kIconSide * 4;

// As the other platforms' (linux/common/WebApps.cpp).
constexpr const char* kPageScript = R"JS(
const link = document.querySelector('link[rel~="manifest"]');
let manifest = null, manifestURL = '';
if (link && link.href) {
  manifestURL = link.href;
  try {
    const response = await fetch(link.href, { credentials: link.crossOrigin === 'use-credentials' ? 'include' : 'same-origin', signal: AbortSignal.timeout(10000) });
    if (response.ok) manifest = await response.json();
  } catch { }
}
const icons = [...document.querySelectorAll('link[rel~="icon"], link[rel~="apple-touch-icon"]')]
  .map(icon => ({ src: icon.href, sizes: icon.sizes ? icon.sizes.value : '', type: icon.type || '' }));
const named = document.querySelector('meta[name="application-name"], meta[name="apple-mobile-web-app-title"]');
return JSON.stringify({ manifest, manifestURL, icons, title: document.title, appName: named ? named.content : '', url: location.href });
)JS";

// The page draws the icon, as it does the strip's (Icons.cpp): pictures are
// decoded in its own process, and the browser gets pixels. info: what the
// script above returned; data: a picture that the page may not fetch.
constexpr const char* kIconScript = R"JS(
const side = 256;
async function draw(blob) {
  if (!blob.size || blob.size > 4194304) return '';
  let image;
  try { image = await createImageBitmap(blob); }
  catch {
    image = new Image(side, side);
    const url = URL.createObjectURL(blob);
    image.src = url;
    try { await image.decode(); } catch { return ''; } finally { URL.revokeObjectURL(url); }
  }
  const width = image.naturalWidth || image.width || side, height = image.naturalHeight || image.height || side;
  const scale = side / Math.max(width, height);
  const canvas = new OffscreenCanvas(side, side), context = canvas.getContext('2d');
  context.imageSmoothingQuality = 'high';
  context.drawImage(image, (side - width * scale) / 2, (side - height * scale) / 2, width * scale, height * scale);
  const pixels = context.getImageData(0, 0, side, side).data;
  let any = false, text = '';
  for (let i = 3; i < pixels.length; i += 4) if (pixels[i]) { any = true; break; }
  if (!any) return '';
  for (let i = 0; i < pixels.length; i += 4096) text += String.fromCharCode(...pixels.subarray(i, i + 4096));
  return btoa(text);
}
if (data) {
  const text = atob(data);
  return await draw(new Blob([Uint8Array.from(text, c => c.charCodeAt(0))], /^\s*</.test(text) ? { type: 'image/svg+xml' } : {}));
}
const page = JSON.parse(info), wanted = [];
const add = (list, base, worse) => {
  for (const icon of Array.isArray(list) ? list : []) {
    if (!icon || typeof icon.src !== 'string' || !icon.src) continue;
    const purpose = String(icon.purpose || 'any');
    if (/monochrome/.test(purpose) && !/any/.test(purpose)) continue;
    const size = Math.max(0, ...String(icon.sizes || '').split(/\s+/).map(s => s === 'any' ? side : parseInt(s) || 0));
    let url;
    try { url = new URL(icon.src, base || location.href).href; } catch { continue; }
    // The smallest of at least 256 pixels, else the largest.
    let score = size >= side ? 10000 - Math.min(size, 5000) : size;
    if (/svg/.test(icon.type || '') || /\.svg(\?|$)/.test(url)) score = 9000;
    if (!/any/.test(purpose)) score /= 2;
    wanted.push({ url, score: score / worse });
  }
};
add(page.manifest && page.manifest.icons, page.manifestURL, 1);
add(page.icons, location.href, 1);
wanted.sort((a, b) => b.score - a.score);
wanted.push({ url: new URL('/favicon.ico', location.href).href });
for (const { url } of wanted.slice(0, 5)) {
  try {
    const reply = await fetch(url, { credentials: 'omit', signal: AbortSignal.timeout(8000) });
    if (!reply.ok) continue;
    const drawn = await draw(await reply.blob());
    if (drawn) return drawn;
  } catch { }
}
return '';
)JS";

bool validID(std::string_view id)
{
    return !id.empty() && id.size() <= 64 && std::ranges::all_of(id, [](unsigned char c) { return c < 128 && std::isalnum(c); });
}

std::wstring registryKey(const std::string& id) { return kUninstall + wide(id); }

std::wstring command(const wchar_t* option, const std::string& id)
{
    return L"\"" + launcher().wstring() + L"\" " + option + wide(id);
}

fs::path dataFolder()
{
    if (Application::shared) return Application::shared->path.parent_path();
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return {};
    fs::path path = fs::path(local) / L"Summit" SUMMIT_INSTANCE;
    CoTaskMemFree(local);
    return path;
}

fs::path iconFile(const std::string& id) { return dataFolder() / L"Apps" / (wide(id) + L".ico"); }

fs::path startMenu()
{
    PWSTR programs = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_CREATE, nullptr, &programs))) return {};
    fs::path path(programs);
    CoTaskMemFree(programs);
    return path;
}

std::optional<Image> pixelsFrom(const std::string& text)
{
    Image image { kIconSide, kIconSide, std::vector<uint8_t>(kIconBytes) };
    DWORD size = kIconBytes;
    if (text.empty() || text.size() > kIconBytes * 2
        || !CryptStringToBinaryA(text.data(), DWORD(text.size()), CRYPT_STRING_BASE64, image.rgba.data(), &size, nullptr, nullptr)
        || size != kIconBytes) return std::nullopt;
    return image;
}

// The site's small icon, or the letter that stands for it in the strip.
Image fallbackIcon(const std::string& url)
{
    Image image { kIconSide, kIconSide, std::vector<uint8_t>(kIconBytes) };
    const auto bitmap = pageIcon(url, kIconSide, false); // kept there
    if (!bitmap) return image;
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), kIconSide, -kIconSide, 1, 32, BI_RGB };
    auto dc = CreateCompatibleDC(nullptr);
    GetDIBits(dc, bitmap, 0, kIconSide, image.rgba.data(), &info, DIB_RGB_COLORS);
    DeleteDC(dc);
    for (size_t i = 0; i < kIconBytes; i += 4) {
        auto* at = &image.rgba[i];
        std::swap(at[0], at[2]);
        if (const unsigned alpha = at[3]) for (int c = 0; c < 3; ++c) at[c] = uint8_t(std::min(255u, at[c] * 255 / alpha));
    }
    return image;
}

template<typename T> void put(std::string& out, T value) { out.append(reinterpret_cast<const char*>(&value), sizeof(value)); }

// An .ico with the sizes that Windows shows at 100 to 400 %.
std::string icoFrom(const Image& image)
{
    constexpr int sides[] = { 256, 64, 48, 40, 32, 24, 20, 16 };
    std::string head, body;
    put<uint16_t>(head, 0);
    put<uint16_t>(head, 1);
    put<uint16_t>(head, uint16_t(std::size(sides)));
    const size_t start = 6 + 16 * std::size(sides);
    for (int side : sides) {
        const auto scaled = side == image.width ? image : ScaleImage(image, side);
        std::string picture;
        if (side == 256) picture = EncodePNG(scaled);
        else {
            put(picture, BITMAPINFOHEADER { sizeof(BITMAPINFOHEADER), side, side * 2, 1, 32, BI_RGB });
            for (int y = side - 1; y >= 0; --y)
                for (int x = 0; x < side; ++x) {
                    const auto* at = &scaled.rgba[size_t(y * side + x) * 4];
                    for (int c : { 2, 1, 0, 3 }) picture += char(at[c]);
                }
            picture.append(size_t((side + 31) / 32 * 4 * side), '\0');
        }
        put<uint8_t>(head, uint8_t(side == 256 ? 0 : side));
        put<uint8_t>(head, uint8_t(side == 256 ? 0 : side));
        put<uint16_t>(head, 0);
        put<uint16_t>(head, 1);
        put<uint16_t>(head, 32);
        put<uint32_t>(head, uint32_t(picture.size()));
        put<uint32_t>(head, uint32_t(start + body.size()));
        body += picture;
    }
    return head + body;
}

std::wstring identity(const std::string& id) { return L"airOS.Summit.App." + wide(id); }

bool setText(IPropertyStore& store, REFPROPERTYKEY key, const std::wstring& text)
{
    PROPVARIANT value {};
    value.vt = VT_LPWSTR;
    value.pwszVal = const_cast<wchar_t*>(text.c_str());
    return SUCCEEDED(store.SetValue(key, value));
}

bool writeShortcut(const WebApp& app)
{
    ComPtr<IShellLinkW> link;
    ComPtr<IPropertyStore> store;
    ComPtr<IPersistFile> file;
    const auto program = launcher();
    return SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))
        && SUCCEEDED(link->SetPath(program.c_str())) && SUCCEEDED(link->SetArguments((L"--app=" + wide(app.id)).c_str()))
        && SUCCEEDED(link->SetIconLocation(iconFile(app.id).c_str(), 0)) && SUCCEEDED(link->SetDescription(wide(DisplayText(AddressHost(app.startURL), 200)).c_str()))
        && SUCCEEDED(link.As(&store)) && setText(*store.Get(), PKEY_AppUserModel_ID, identity(app.id)) && SUCCEEDED(store->Commit())
        && SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(wide(app.launcher).c_str(), TRUE));
}

// Windows' Settings and Control Panel list it there.
bool writeEntry(const WebApp& app)
{
    const auto key = registryKey(app.id);
    const auto text = [&](const wchar_t* name, const std::wstring& value) {
        return !RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t)));
    };
    const DWORD one = 1;
    for (const wchar_t* name : { L"NoModify", L"NoRepair" }) RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_DWORD, &one, sizeof(one));
    // The uninstaller of Summit takes the shortcut with it.
    return text(L"DisplayName", wide(app.name)) && text(L"DisplayIcon", iconFile(app.id).wstring()) && text(L"Publisher", wide(DisplayText(AddressHost(app.startURL), 200)))
        && text(L"SummitShortcut", wide(app.launcher)) && text(L"UninstallString", command(L"--uninstall-app=", app.id));
}

// Only what Summit made for it.
void clean(const std::string& id, fs::path shortcut)
{
    const auto key = registryKey(id);
    wchar_t noted[4096];
    DWORD size = sizeof(noted);
    if (shortcut.empty() && !RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"SummitShortcut", RRF_RT_REG_SZ, nullptr, noted, &size)) shortcut = noted;
    std::error_code ignored;
    if (shortcut.extension() == L".lnk" && shortcut.parent_path() == startMenu() && fs::exists(shortcut, ignored)) {
        // Off the taskbar and the Start menu's pinned part too.
        ComPtr<IStartMenuPinnedList> pinned;
        ComPtr<IShellItem> item;
        if (SUCCEEDED(CoCreateInstance(CLSID_StartMenuPin, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pinned)))
            && SUCCEEDED(SHCreateItemFromParsingName(shortcut.c_str(), nullptr, IID_PPV_ARGS(&item)))) pinned->RemoveFromList(item.Get());
        fs::remove(shortcut, ignored);
    }
    fs::remove(iconFile(id), ignored);
    RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
}

std::string newID(const Profile& profile)
{
    std::string id;
    do {
        id.clear();
        BYTE bytes[12];
        if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG)) return {};
        for (auto byte : bytes) id += "0123456789abcdefghijklmnopqrstuvwxyz"[byte % 36];
    } while (profile.FindWebApp(id));
    return id;
}

fs::path freeShortcut(const std::string& name)
{
    const auto folder = startMenu();
    if (folder.empty()) return {};
    const auto stem = safeFileName(wide(LauncherName(name)));
    std::error_code ignored;
    auto path = folder / (stem + L".lnk");
    for (int number = 2; fs::exists(fs::symlink_status(path, ignored)) && number < 1000; ++number) path = folder / (stem + L" (" + std::to_wstring(number) + L").lnk");
    return path;
}

std::string download(const std::string& url, const std::string& page)
{
    std::string body;
    network::OwnRequest request(url);
    request.Protocols("http,https", network::RedirectProtocols(url), 5);
    request.OnlyIf([&page](const std::string& address, const std::string& connected) { return MayFetchForPage(page, address, connected); });
    request.Body([](char* data, size_t size, size_t count, void* target) -> size_t {
        auto& text = *static_cast<std::string*>(target);
        if (text.size() + size * count > (4u << 20)) return 0;
        text.append(data, size * count);
        return size * count;
    }, &body);
    request.TimeLimit(std::chrono::seconds(20));
    if (request.Perform() != CURLE_OK || request.Status() < 200 || request.Status() >= 300) body.clear();
    return body;
}

std::string base64(const std::string& bytes)
{
    DWORD size = 0;
    const auto* data = reinterpret_cast<const BYTE*>(bytes.data());
    constexpr DWORD kind = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringA(data, DWORD(bytes.size()), kind, nullptr, &size)) return {};
    std::string text(size, '\0');
    if (!CryptBinaryToStringA(data, DWORD(bytes.size()), kind, text.data(), &size)) return {};
    text.resize(size);
    return text;
}
}

void WebApps::install(Tab& tab)
{
    const auto& url = tab.record.url;
    if (tab.window.privateMode || !tab.window.webApp.empty() || !tab.page || tab.failed || !(url.starts_with("https://") || url.starts_with("http://")))
        return tab.window.showToast(L"This page can’t be installed as an app.");
    callPage(tab, kPageScript, {}, [](Tab& tab, std::optional<std::string> info) {
        if (Application::shared && Application::shared->webApps) Application::shared->webApps->plan(tab, info.value_or(""));
    });
}

void WebApps::plan(Tab& tab, const std::string& pageInfo)
{
    const auto plan = PlanWebApp(pageInfo);
    if (plan.name.empty() || plan.startURL.empty()) return tab.window.showToast(L"This page can’t be installed as an app.");
    WebApp made;
    made.name = DisplayText(plan.name, 100);
    made.startURL = plan.startURL;
    made.scope = plan.scope;
    // Not a question inside the engine's answer.
    onMain([id = tab.id, pageInfo, made, icon = plan.iconURL] {
        auto* tab = tabWithID(id);
        if (!tab || !askQuestion(tab->window.hwnd, L"Install “" + wide(made.name) + L"” as an app?",
                L"It opens in a window of its own and is in the Start menu with its own icon. It keeps your sign-ins.\n\n" + wide(DisplayText(made.startURL, 300)), L"Install")) return;
        tab = tabWithID(id);
        if (tab && Application::shared && Application::shared->webApps) Application::shared->webApps->drawIcon(*tab, pageInfo, made, icon);
    });
}

void WebApps::drawIcon(Tab& tab, const std::string& pageInfo, WebApp made, const std::string& iconURL)
{
    callPage(tab, kIconScript, { { L"info", pageInfo }, { L"data", "" } }, [made, iconURL](Tab& tab, std::optional<std::string> drawn) {
        if (auto image = pixelsFrom(drawn.value_or(""))) return Application::shared->webApps->finish(tab.id, made, *image);
        if (iconURL.empty()) return Application::shared->webApps->finish(tab.id, made, fallbackIcon(made.startURL));
        // The page may not fetch it from another site.
        std::thread([made, iconURL, id = tab.id] {
            auto data = base64(download(iconURL, made.startURL));
            onMain([made, id, data = std::move(data)] {
                if (!Application::shared || !Application::shared->webApps) return;
                auto* tab = tabWithID(id);
                if (!tab || data.empty()) return Application::shared->webApps->finish(id, made, fallbackIcon(made.startURL));
                callPage(*tab, kIconScript, { { L"info", "" }, { L"data", data } }, [made](Tab& tab, std::optional<std::string> drawn) {
                    auto image = pixelsFrom(drawn.value_or(""));
                    Application::shared->webApps->finish(tab.id, made, image ? *image : fallbackIcon(made.startURL));
                });
            });
        }).detach();
    });
}

void WebApps::finish(int64_t from, WebApp made, const Image& icon)
{
    auto* tab = tabWithID(from);
    const auto say = [&](const std::wstring& text) { if (tab) tab->window.showToast(text); };
    made.id = newID(fApp.profile);
    const auto shortcut = freeShortcut(made.name);
    if (made.id.empty() || shortcut.empty() || !fApp.writable) return say(L"The app can’t be installed now.");
    made.launcher = utf8(shortcut.wstring());
    const auto picture = iconFile(made.id);
    std::error_code ignored;
    fs::create_directories(picture.parent_path(), ignored);
    {
        const auto bytes = icoFrom(icon);
        std::ofstream file(picture, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), std::streamsize(bytes.size()));
    }
    if (!writeShortcut(made) || !writeEntry(made)) {
        clean(made.id, shortcut);
        return say(L"The app can’t be added to the Start menu.");
    }
    fApp.profile.webApps.push_back(made);
    fApp.save();
    refreshPreferences();
    say(L"Installed " + wide(made.name) + L". It is in the Start menu.");
    onMain([id = made.id] { if (Application::shared && Application::shared->webApps) Application::shared->webApps->open(id); });
}

bool WebApps::remove(const std::string& id)
{
    auto& apps = fApp.profile.webApps;
    const auto found = std::ranges::find(apps, id, &WebApp::id);
    if (!validID(id)) return false;
    // The profile was replaced or restored since: what Windows has of it goes.
    if (found == apps.end()) {
        clean(id, {});
        return true;
    }
    const auto launcherFile = fs::path(wide(found->launcher));
    apps.erase(found);
    fApp.save();
    clean(id, launcherFile);
    std::vector<HWND> open;
    for (const auto& window : fApp.windows) if (window->webApp == id && !window->closing) open.push_back(window->hwnd);
    for (auto window : open) PostMessageW(window, WM_CLOSE, 0, 0);
    refreshPreferences();
    return true;
}

Window* WebApps::open(const std::string& id)
{
    const auto* app = fApp.profile.FindWebApp(id);
    if (!app) return nullptr;
    for (const auto& window : fApp.windows)
        if (window->webApp == id && !window->closing) {
            if (IsIconic(window->hwnd)) ShowWindow(window->hwnd, SW_RESTORE);
            SetForegroundWindow(window->hwnd);
            return window.get();
        }
    // Summit was removed and installed again since.
    std::error_code ignored;
    if (const auto shortcut = fs::path(wide(app->launcher)); shortcut.parent_path() == startMenu() && !fs::exists(shortcut, ignored)
        && RegGetValueW(HKEY_CURRENT_USER, registryKey(id).c_str(), L"DisplayName", RRF_RT_REG_SZ, nullptr, nullptr, nullptr)) {
        writeShortcut(*app);
        writeEntry(*app);
    }
    WindowSession session;
    session.tabs.push_back({ app->startURL });
    const auto kept = *app;
    auto* window = fApp.open(false, &session, false, true, &kept);
    if (window) SetForegroundWindow(window->hwnd);
    return window;
}

void WebApps::dress(Window& window) const
{
    ComPtr<IPropertyStore> store;
    const auto icon = iconFile(window.webApp);
    if (SUCCEEDED(SHGetPropertyStoreForWindow(window.hwnd, IID_PPV_ARGS(&store)))) {
        // Pinned from its window, it starts as from the Start menu.
        setText(*store.Get(), PKEY_AppUserModel_RelaunchCommand, command(L"--app=", window.webApp));
        setText(*store.Get(), PKEY_AppUserModel_RelaunchDisplayNameResource, wide(window.webAppName));
        setText(*store.Get(), PKEY_AppUserModel_RelaunchIconResource, icon.wstring() + L",0");
        setText(*store.Get(), PKEY_AppUserModel_ID, identity(window.webApp));
    }
    for (const auto [which, metric] : { std::pair(ICON_BIG, SM_CXICON), std::pair(ICON_SMALL, SM_CXSMICON) }) {
        const int side = GetSystemMetricsForDpi(metric, window.dpi);
        if (auto loaded = LoadImageW(nullptr, icon.c_str(), IMAGE_ICON, side, side, LR_LOADFROMFILE)) {
            auto& kept = which == ICON_BIG ? window.appIcon : window.appSmallIcon;
            if (kept) DestroyIcon(kept);
            kept = static_cast<HICON>(loaded);
            SendMessageW(window.hwnd, WM_SETICON, WPARAM(which), reinterpret_cast<LPARAM>(loaded));
        }
    }
}

int WebApps::removeAlone(const std::wstring& given)
{
    const auto id = utf8(given);
    if (!validID(id)) return 1;
    const auto path = dataFolder() / L"Profile.json";
    fs::path shortcut;
    std::error_code ignored;
    if (fs::exists(path, ignored)) {
        auto loaded = Profile::LoadOrRestore(path);
        auto& apps = loaded.profile.webApps;
        if (const auto found = std::ranges::find(apps, id, &WebApp::id); found != apps.end()) {
            std::string error;
            shortcut = wide(found->launcher);
            apps.erase(found);
            if (!loaded.writable || !loaded.profile.Save(path, error)) return 1;
        }
    }
    const bool started = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    clean(id, shortcut);
    if (started) CoUninitialize();
    return 0;
}

// The site of a page outside the app; empty inside it.
std::wstring Window::appOutside() const
{
    if (webApp.empty() || !tab() || tab()->record.url.empty() || InWebAppScope(webAppScope, tab()->record.url)) return {};
    return wide(DisplayText(AddressHost(tab()->record.url), 200));
}

// A clicked link to a page outside the app opens in a browser window.
bool Window::leavesApp(const std::string& url)
{
    if (webApp.empty() || InWebAppScope(webAppScope, url)) return false;
    onMain([url] {
        auto* app = Application::shared;
        auto* window = app ? app->outsideWindow() : nullptr;
        if (!window) return;
        app->openOutside(*window, url);
        if (IsIconic(window->hwnd)) ShowWindow(window->hwnd, SW_RESTORE);
        SetForegroundWindow(window->hwnd);
    });
    return true;
}
}
