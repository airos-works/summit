// Summit for Linux: WebExtensions (see Extensions.h). A port of the Android
// app's Extensions.kt and SummitExtensionsJni.cpp: the same requests to the
// engine, the same catalog, the same answers to browser commands, with
// several windows instead of one.
#include "common/Extensions.h"
#include "AutoFill.h"
#include "OtherPrograms.h"
#include "RecentFiles.h"
#include "ScriptCache.h"

#include "common/Browser.h"
#include "WorldScripts.h"
#include "core/Address.h"
#include "core/BlockingRules.h"
#include "core/ExtensionBlocklist.h"
#include "core/LogText.h"
#include "core/OwnConnections.h"
#include "core/PrivacyStats.h"
#include "core/ExtensionBrowserData.h"
#include "core/ExtensionIdentity.h"
#include <fstream>
#include "core/ExtensionManagement.h"
#include "core/ExtensionPackage.h"
#include "core/ExtensionPrivacy.h"
#include "core/ExtensionStore.h"
#include "core/ExtensionStoreDownload.h"
#include "core/ExtensionUpdate.h"
#include "core/ExtensionUpdateCheck.h"
#include "core/UpdateCheck.h"
#include "core/NetworkSettings.h"
#include "core/ReaderScripts.h"
#include "core/StoreOffer.h"
#include "core/TabSelection.h"

#include <dlfcn.h>
#include <gio/gio.h>
#include <link.h>
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>
#include <thread>

// The engine's extension entry points (UIProcess/Extensions/wpe/SummitExtensionsWPE.cpp),
// exported with the rest of webkit_* but without a public header.
extern "C" {
typedef void (*WebKitSummitExtensionsSink)(const char* json, void* userData);
void webkit_summit_extensions_initialize(WebKitNetworkSession*, const char* storageDirectory, WebKitSummitExtensionsSink, void* userData);
guint64 webkit_summit_extensions_page_identifier(WebKitWebView*);
char* webkit_summit_extensions_request(const char* json);
void webkit_summit_extensions_attach_private_session(WebKitNetworkSession*);
void webkit_summit_extensions_attach_container_session(WebKitNetworkSession*, gboolean attach);
typedef WebKitNetworkSession* (*WebKitSummitContainerSessionFactory)(guint32 container, void* userData);
void webkit_summit_extensions_set_containers(const char* directory, WebKitSummitContainerSessionFactory, void* userData);
}

namespace summit::desktop {

namespace {

using json = nlohmann::json;
namespace fs = std::filesystem;

// Event targets (SummitExtensionsWPE.cpp, ExtensionActionPopupWPE.h).
constexpr std::string_view kBrowserTarget = "1";
constexpr std::string_view kActionTarget = "2";
constexpr std::string_view kReplyTarget = "3";
constexpr std::string_view kDownloadsTarget = "4";
constexpr std::string_view kPermissionTarget = "5"; // WebKitExtensionPermission.h

constexpr uint32_t FourCC(const char (&code)[5])
{
    return uint32_t(uint8_t(code[0])) << 24 | uint32_t(uint8_t(code[1])) << 16 | uint32_t(uint8_t(code[2])) << 8 | uint8_t(code[3]);
}
constexpr uint32_t kPopupShow = FourCC("wxps");
constexpr uint32_t kPopupClose = FourCC("wxpc");
constexpr uint32_t kNotification = FourCC("wxno");
constexpr uint32_t kContextMenuRefresh = FourCC("wxcm");
constexpr uint32_t kDownloadOpen = FourCC("wxdo");
constexpr uint32_t kDownloadCancel = FourCC("wxdc");
constexpr uint32_t kPermissionRequested = FourCC("wepr");
constexpr uint32_t kPermissionCancelled = FourCC("wepc");
constexpr uint32_t kProxyChanged = FourCC("wxpx");
constexpr uint32_t kPrivacyChanged = FourCC("wxpv");
constexpr uint32_t kContainersChanged = FourCC("wxct");
// UIProcess/API/haiku/WebKitContext.h.
constexpr uint32_t kBrowserCommand = FourCC("wbcm");
constexpr uint32_t kExternalNavigationRequested = 2003138670;
constexpr uint32_t kDownloadFinished = 2003068526;
constexpr int64_t kDownloadSucceeded = 0;
namespace command {
enum : int {
    OpenTab = 1, CloseTabs, ActivateTab, NavigateTab, ReloadTab, GoBack, GoForward, OpenWindow, CloseWindow,
    FocusWindow, SetWindowState, MoveTab, SetZoom, SetPinned, SetWindowFrame, History, Bookmarks, Search,
    BrowsingData, Sessions, DiscardTab, SetReader, DetectLanguage, Sidebar, DownloadsUI, DevTools, TabGroups, Favicon,
    Management, Tabs, ExtensionUI, Namespace
};
}
static_assert(kBrowserCommand == 2002936685);

// The engine holds at most 8 packages being prepared or prepared and answers
// more with an error: installed extensions load a few at a time.
constexpr int kStartupLoadsAtOnce = 4;

Extensions* sInstance;

// BMessage fields arrive as lists of values (NativeBrowserCommand::toJSON).
const json* First(const json& object, const char* name)
{
    if (!object.is_object())
        return nullptr;
    auto it = object.find(name);
    if (it == object.end())
        return nullptr;
    if (it->is_array())
        return it->empty() ? nullptr : &it->front();
    return &*it;
}

std::string Text(const json& object, const char* name)
{
    const json* value = First(object, name);
    if (!value || value->is_null())
        return { };
    if (value->is_string())
        return value->get<std::string>();
    if (value->is_number_float()) {
        double number = value->get<double>();
        if (std::floor(number) == number && std::fabs(number) < 9e15)
            return std::to_string(static_cast<int64_t>(number));
    }
    return value->dump();
}

int64_t Integer(const json& object, const char* name, int64_t fallback = 0)
{
    const json* value = First(object, name);
    if (!value)
        return fallback;
    if (value->is_number())
        return value->is_number_float() ? static_cast<int64_t>(value->get<double>()) : value->get<int64_t>();
    if (value->is_string()) {
        auto text = value->get<std::string>();
        int64_t number = 0;
        if (std::from_chars(text.data(), text.data() + text.size(), number).ec == std::errc())
            return number;
    }
    return fallback;
}

uint64_t Unsigned(const json& object, const char* name)
{
    auto text = Text(object, name);
    uint64_t number = 0;
    if (std::from_chars(text.data(), text.data() + text.size(), number).ec == std::errc())
        return number;
    return 0;
}

uint64_t ParseUnsigned(const std::string& text)
{
    uint64_t number = 0;
    std::from_chars(text.data(), text.data() + text.size(), number);
    return number;
}

bool Bool(const json& object, const char* name, bool fallback = false)
{
    const json* value = First(object, name);
    return value && value->is_boolean() ? value->get<bool>() : fallback;
}

double Double(const json& object, const char* name, double fallback)
{
    const json* value = First(object, name);
    return value && value->is_number() ? value->get<double>() : fallback;
}

std::vector<std::string> Strings(const json& object, const char* name)
{
    std::vector<std::string> list;
    auto it = object.is_object() ? object.find(name) : object.end();
    if (it == object.end())
        return list;
    auto add = [&](const json& value) {
        if (value.is_string())
            list.push_back(value.get<std::string>());
    };
    if (it->is_array()) {
        for (auto& value : *it)
            add(value);
    } else
        add(*it);
    return list;
}

// Repeated BMessages (AddMessage): their fields.
std::vector<json> Messages(const json& object, const char* name)
{
    std::vector<json> list;
    auto it = object.is_object() ? object.find(name) : object.end();
    if (it == object.end() || !it->is_array())
        return list;
    for (auto& value : *it) {
        if (value.is_object() && value.contains("fields") && value["fields"].is_object())
            list.push_back(value["fields"]);
    }
    return list;
}

int Error(const json& object)
{
    return static_cast<int>(Integer(object, "error"));
}

std::string Describe(const json& reply)
{
    auto description = Text(reply, "description");
    return description.empty() ? "error " + std::to_string(Error(reply)) : description;
}

std::string OptionString(const json& object, const char* name)
{
    auto it = object.find(name);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::vector<uint8_t> Base64(const std::string& text)
{
    if (text.empty())
        return { };
    gsize size = 0;
    guchar* data = g_base64_decode(text.c_str(), &size);
    std::vector<uint8_t> bytes(data, data + size);
    g_free(data);
    return bytes;
}

// Runs function on the main loop (from a worker thread).
void OnMainLoop(std::function<void()> function)
{
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        (*static_cast<std::function<void()>*>(data))();
        return G_SOURCE_REMOVE;
    }, new std::function<void()>(std::move(function)), [](gpointer data) { delete static_cast<std::function<void()>*>(data); });
}

// A tab's icon (premultiplied BGRA) as a PNG data: URL, for Chrome's favicon permission.
std::string PngDataUrl(const Icon& icon)
{
    if (icon.empty() || icon.width <= 0 || icon.height <= 0)
        return { };
    std::string raw;
    raw.reserve(static_cast<size_t>(icon.width * 4 + 1) * icon.height);
    for (int y = 0; y < icon.height; ++y) {
        raw.push_back(0);
        const uint8_t* row = icon.pixels.data() + static_cast<size_t>(y) * icon.stride;
        for (int x = 0; x < icon.width; ++x) {
            unsigned b = row[x * 4], g = row[x * 4 + 1], r = row[x * 4 + 2], a = row[x * 4 + 3];
            if (a && a < 255) {
                r = std::min(255u, r * 255 / a);
                g = std::min(255u, g * 255 / a);
                b = std::min(255u, b * 255 / a);
            }
            raw += { char(r), char(g), char(b), char(a) };
        }
    }
    uLongf size = compressBound(raw.size());
    std::string compressed(size, '\0');
    if (compress2(reinterpret_cast<Bytef*>(compressed.data()), &size, reinterpret_cast<const Bytef*>(raw.data()), raw.size(), 9) != Z_OK)
        return { };
    compressed.resize(size);
    std::string png = "\x89PNG\r\n\x1a\n";
    auto bigEndian = [](std::string& out, uint32_t value) {
        out += { char(value >> 24), char(value >> 16), char(value >> 8), char(value) };
    };
    auto chunk = [&](const char* type, const std::string& data) {
        bigEndian(png, data.size());
        std::string body = std::string(type, 4) + data;
        png += body;
        bigEndian(png, crc32(0, reinterpret_cast<const Bytef*>(body.data()), body.size()));
    };
    std::string header;
    bigEndian(header, icon.width);
    bigEndian(header, icon.height);
    header += { char(8), char(6), char(0), char(0), char(0) };
    chunk("IHDR", header);
    chunk("IDAT", compressed);
    chunk("IEND", { });
    gchar* encoded = g_base64_encode(reinterpret_cast<const guchar*>(png.data()), png.size());
    std::string url = std::string("data:image/png;base64,") + encoded;
    g_free(encoded);
    return url;
}

// chrome.history and chrome.bookmarks change the browser's own profile.
class DesktopProfileStore final : public summit::ProfileStore {
public:
    explicit DesktopProfileStore(Browser& browser) : fBrowser(browser) { }
    void Read(const std::function<void(const summit::Profile&)>& function) const override { function(fBrowser.profile()); }
    void Change(Kind kind, const std::function<bool(summit::Profile&)>& function) override
    {
        const auto pages = fBrowser.profile().history.size();
        if (!function(fBrowser.profile()))
            return;
        fBrowser.saveSoon();
        if (kind == Kind::History && fBrowser.profile().history.size() < pages)
            fBrowser.clearSiteIcons();
        if (kind == Kind::Bookmarks)
            fBrowser.bookmarksEdited(true);
        else if (kind == Kind::History)
            fBrowser.updateFamiliarHosts();
    }
    void ClearHistory() override
    {
        // As the browser's own clearing: also from the profile's backup copies.
        auto removal = Browser::historyRemoval(0);
        removal(fBrowser.profile());
        fBrowser.clearOwnHistories(0, INT64_MAX);
        fBrowser.clearTabLists();
        fBrowser.dropTabChanges();
        fBrowser.sinceLastVisit().forgetAll();
        fBrowser.updateFamiliarHosts();
        fBrowser.clearSiteIcons();
        fBrowser.clearBounces(0, { });
        fBrowser.saveAndScrub(removal, 0);
    }

private:
    Browser& fBrowser;
};

} // namespace

struct Extensions::BookmarkReporter {
    summit::BookmarkChangeReporter reporter;
};

std::string ExtensionTheme::rule(Syntax syntax, const std::string& selector, const char* background, const char* foreground) const
{
    std::string declarations;
    auto append = [&](const char* property, const char* name) {
        if (!name)
            return;
        auto it = colors.find(name);
        if (it == colors.end())
            return;
        uint32_t rgba = it->second;
        // Qt stylesheets use #AARRGGBB and GTK CSS uses #RRGGBBAA.
        uint32_t value = syntax == Syntax::Qt ? (rgba >> 8) | (rgba << 24) : rgba;
        char hex[9];
        g_snprintf(hex, sizeof(hex), "%08x", value);
        declarations += std::string(property) + ": #" + hex + ";";
    };
    append("background-color", background);
    append("color", foreground);
    return declarations.empty() ? std::string() : selector + " {" + declarations + "}\n";
}

Extensions::Extensions(Browser& browser)
    : fBrowser(browser)
    , fBookmarkReporter(std::make_unique<BookmarkReporter>())
{
}

Extensions::~Extensions()
{
    *fAlive = false;
    *fStoreCancelled = true;
    if (sInstance == this)
        sInstance = nullptr;
    if (fSyncSource)
        g_source_remove(fSyncSource);
    if (fAnnounceSource)
        g_source_remove(fAnnounceSource);
    if (fBlocklistSource)
        g_source_remove(fBlocklistSource);
    if (fUpdateSource)
        g_source_remove(fUpdateSource);
    if (fRulesSource)
        g_source_remove(fRulesSource);
    if (fRulesLastTurn)
        g_source_remove(fRulesLastTurn);
    if (fNameSource)
        g_source_remove(fNameSource);
    if (fChangeSource)
        g_source_remove(fChangeSource);
    if (fBus) {
        for (guint id : fBusSignals)
            g_dbus_connection_signal_unsubscribe(fBus, id);
        g_object_unref(fBus);
    }
    if (fPopup && fPopup->view)
        g_object_unref(fPopup->view);
}

// The engine keeps an extension's compiled blocking rules between starts: a
// list, and a description of it beside it (#1072).
static bool HasKeptRules(const fs::path& storage)
{
    std::error_code error;
    for (fs::directory_iterator entry(storage, error), end; !error && entry != end; entry.increment(error)) {
        const auto name = entry->path().filename().string();
        if (name.starts_with("DeclarativeNetRequestContentRuleList.data.") && name.ends_with(".json"))
            return true;
    }
    return false;
}

// The build ID of the engine's library: another one with every engine, while
// SUMMIT_VERSION is the same in all packages. Empty without one.
static std::string EngineBuild()
{
    struct Search {
        ElfW(Addr) within;
        std::string build;
    } search { reinterpret_cast<ElfW(Addr)>(&webkit_get_major_version), { } };
    // The address of a function here can be the program's own (its entry in
    // the procedure linkage table): the dynamic linker knows the library's.
    if (void* function = dlsym(RTLD_DEFAULT, "webkit_get_major_version"))
        search.within = reinterpret_cast<ElfW(Addr)>(function);
    dl_iterate_phdr([](dl_phdr_info* library, size_t, void* data) {
        auto& search = *static_cast<Search*>(data);
        const auto* begin = library->dlpi_phdr;
        const auto* end = begin + library->dlpi_phnum;
        const bool found = std::any_of(begin, end, [&](const auto& part) {
            const auto start = library->dlpi_addr + part.p_vaddr;
            return part.p_type == PT_LOAD && search.within >= start && search.within - start < part.p_memsz;
        });
        if (!found)
            return 0;
        const auto padded = [](size_t size) { return (size + 3) & ~size_t(3); };
        for (const auto* part = begin; part != end; ++part) {
            if (part->p_type != PT_NOTE)
                continue;
            const auto* note = reinterpret_cast<const unsigned char*>(library->dlpi_addr + part->p_vaddr);
            for (size_t left = part->p_memsz; left >= sizeof(ElfW(Nhdr));) {
                ElfW(Nhdr) header;
                std::memcpy(&header, note, sizeof(header));
                const size_t size = sizeof(header) + padded(header.n_namesz) + padded(header.n_descsz);
                if (size > left)
                    break;
                const auto* name = note + sizeof(header);
                if (header.n_type == NT_GNU_BUILD_ID && header.n_namesz == 4 && !std::memcmp(name, "GNU", 4)) {
                    for (size_t i = 0; i < header.n_descsz; ++i) {
                        char digits[3];
                        g_snprintf(digits, sizeof(digits), "%02x", name[4 + i]);
                        search.build += digits;
                    }
                    return 1;
                }
                note += size;
                left -= size;
            }
        }
        return 1;
    }, &search);
    return search.build;
}

void Extensions::checkPendingRules()
{
    const gint64 now = g_get_monotonic_time();
    std::erase_if(fRulesPending, [&](auto& rules) {
        auto* extension = findInstalled(rules.first);
        // Gone, turned off or not loadable.
        if (!extension || !extension->entry.enabled || !extension->error.empty())
            return true;
        if (rules.second.loaded)
            rules.second.waited = rules.second.clock.Look(now / 1000);
        const json answer = call({ { "op", "rulesInForce" }, { "extension", rules.first } });
        if (answer.contains("rulesCompiling"))
            rules.second.compiling = answer.value("rulesCompiling", false);
        noteBlockingFault(*extension, answer);
        if (answer.value("rulesInForce", false) && answer.value("rulesChanging", false))
            fRulesFollowed.insert(rules.first);
        // An older engine does not know the question.
        if (answer.contains("rulesFailed") || answer.contains("error"))
            return true;
        const bool work = answer.value("rulesInForce", false);
        if (work && rules.second.loaded && now - rules.second.loaded >= 1000000)
            std::fprintf(stderr, "Summit: an extension's blocking rules work %lld ms after it loaded\n", static_cast<long long>((now - rules.second.loaded) / 1000));
        return work;
    });
}

void Extensions::followRules()
{
    std::erase_if(fRulesFollowed, [&](const std::string& identifier) {
        auto* extension = findInstalled(identifier);
        if (!extension || !extension->entry.enabled || !extension->error.empty())
            return true;
        const json answer = call({ { "op", "rulesInForce" }, { "extension", identifier } });
        noteBlockingFault(*extension, answer);
        return !answer.value("rulesChanging", false);
    });
}

bool Extensions::blockingRulesPending(bool inPrivate)
{
    checkPendingRules();
    return std::any_of(fRulesPending.begin(), fRulesPending.end(), [&](const auto& rules) {
        return !inPrivate || findInstalled(rules.first)->entry.allowPrivateBrowsing;
    });
}

bool Extensions::pagesWaitForRules(bool inPrivate)
{
    checkPendingRules();
    bool wait = false;
    const gint64 now = g_get_monotonic_time();
    for (auto& [identifier, rules] : fRulesPending) {
        if (!rules.pagesWait)
            continue;
        const auto progress = rules.progress(now);
        if (summit::PagesWaitForRules(progress)) {
            wait = wait || !inPrivate || findInstalled(identifier)->entry.allowPrivateBrowsing;
            continue;
        }
        // That can take minutes (#1072).
        if (rules.compiling.value_or(false)) {
            rules.pagesWait = false;
            std::fprintf(stderr, "Summit: an extension's blocking rules are being compiled; pages load without them\n");
            continue;
        }
        // Its rules may work already, with the news still behind other work: that
        // is done first, for a second at most, and then the engine asked again.
        if (!rules.lastTurn) {
            rules.lastTurn = now;
            if (!fRulesLastTurn)
                fRulesLastTurn = g_idle_add_full(G_PRIORITY_LOW, [](gpointer data) -> gboolean {
                    static_cast<Extensions*>(data)->fRulesLastTurn = 0;
                    return G_SOURCE_REMOVE;
                }, this, nullptr);
        }
        if (fRulesLastTurn && now - rules.lastTurn < 1000000) {
            wait = wait || !inPrivate || findInstalled(identifier)->entry.allowPrivateBrowsing;
            continue;
        }
        rules.pagesWait = false;
        if (rules.loaded)
            std::fprintf(stderr, "Summit: an extension's blocking rules are not ready %lld ms after it loaded; pages load without them\n", static_cast<long long>((now - rules.loaded) / 1000));
        else
            std::fprintf(stderr, "Summit: an extension's blocking rules are not ready, it has not loaded in %lld ms; pages load without them\n", static_cast<long long>(progress.sinceStartMs));
    }
    return wait;
}

// The windows say so as long as an extension that blocks does not block yet:
// without a list from the last run, compiling one can take minutes (#1213).
void Extensions::expectRules(const std::string& identifier, bool beforeLoad)
{
    const gint64 now = g_get_monotonic_time();
    auto& rules = fRulesPending.try_emplace(identifier).first->second;
    if (!rules.since) {
        rules.since = now;
        rules.pagesWait = beforeLoad;
    }
    if (!beforeLoad && !rules.loaded) {
        rules.loaded = now;
        rules.clock = summit::RulesClock(now / 1000);
    }
    if (!fRulesSource) {
        fRulesSource = g_timeout_add(500, [](gpointer data) -> gboolean {
            auto& self = *static_cast<Extensions*>(data);
            self.followRules();
            self.checkPendingRules();
            self.updateRulesNotice();
            if (!self.fRulesPending.empty() || !self.fRulesFollowed.empty())
                return G_SOURCE_CONTINUE;
            self.fRulesSource = 0;
            return G_SOURCE_REMOVE;
        }, this);
    }
}

std::string Extensions::blockingChangeText(bool inPrivate)
{
    std::vector<std::string> names;
    bool changing = false;
    for (const auto& extension : fInstalled) {
        if (!extension.entry.enabled || !extension.error.empty() || !summit::MayHaveBlockingRules(extension.entry.permissions))
            continue;
        // An older engine does not say.
        const json answer = call({ { "op", "rulesInForce" }, { "extension", extension.identifier } });
        noteBlockingFault(extension, answer);
        if (!answer.value("rulesChanging", false))
            continue;
        changing = true;
        if (!inPrivate || extension.entry.allowPrivateBrowsing)
            names.push_back(extension.name);
    }
    if (changing && !fChangeSource) {
        fChangeSource = g_timeout_add_seconds(1, [](gpointer data) -> gboolean {
            auto& self = *static_cast<Extensions*>(data);
            // An open panel asks again, which starts the next wait.
            self.fChangeSource = 0;
            for (auto& window : self.fBrowser.windows()) {
                if (window->delegate())
                    window->delegate()->blockingChange();
            }
            return G_SOURCE_REMOVE;
        }, this);
    }
    auto text = summit::BlockingChangeText(names);
    // Also when its notice was closed.
    if (const auto fault = summit::BlockingFaultText(blockingFaults(inPrivate, true)); !fault.empty())
        text += (text.empty() ? "" : "\n") + fault;
    return text;
}

bool Extensions::noteBlockingFault(const Installed& extension, const json& answer)
{
    const auto fault = summit::ParseRulesFault(answer.value("rulesFailed", ""));
    auto known = fBlockingFaults.find(extension.identifier);
    if (fault == summit::RulesFault::None) {
        if (known == fBlockingFaults.end())
            return false;
        fBlockingFaults.erase(known);
        fDismissedFaults.erase(extension.identifier);
        return true;
    }
    const summit::BlockingFault now { extension.name, fault, answer.value("earlierRulesApply", false) };
    if (known != fBlockingFaults.end() && known->second == now)
        return false;
    fBlockingFaults[extension.identifier] = now;
    g_warning("Summit: extension %s: blocking rules not in force%s: %s (%s)", log::Plain(extension.name),
        now.earlierRulesApply ? ", earlier ones are" : "", log::Plain(answer.value("rulesFailed", "")), log::Private(answer.value("rulesFailedText", "")));
    return true;
}

std::vector<summit::BlockingFault> Extensions::blockingFaults(bool inPrivate, bool dismissed) const
{
    std::vector<summit::BlockingFault> faults;
    for (const auto& extension : fInstalled) {
        const auto fault = fBlockingFaults.find(extension.identifier);
        if (fault == fBlockingFaults.end() || !extension.entry.enabled || !extension.error.empty() || (inPrivate && !extension.entry.allowPrivateBrowsing))
            continue;
        const auto closed = fDismissedFaults.find(extension.identifier);
        if (dismissed || closed == fDismissedFaults.end() || closed->second != fault->second)
            faults.push_back(fault->second);
    }
    return faults;
}

std::string Extensions::blockingFaultReason(const std::string& identifier) const
{
    const auto fault = fBlockingFaults.find(identifier);
    return fault == fBlockingFaults.end() ? std::string() : summit::BlockingFaultReason(fault->second);
}

void Extensions::dismissBlockingFaults()
{
    fDismissedFaults = fBlockingFaults;
    updateRulesNotice();
}

void Extensions::lookForBlockingFaults()
{
    const auto now = g_get_monotonic_time();
    if (!fReady || (fFaultsLooked && now - fFaultsLooked < 5 * G_USEC_PER_SEC))
        return;
    fFaultsLooked = now;
    bool changed = false;
    for (const auto& extension : fInstalled) {
        if (extension.entry.enabled && extension.loaded && extension.error.empty() && summit::MayHaveBlockingRules(extension.entry.permissions))
            changed |= noteBlockingFault(extension, call({ { "op", "rulesInForce" }, { "extension", extension.identifier } }));
    }
    if (changed)
        updateRulesNotice();
}

void Extensions::updateRulesNotice()
{
    // Their rows in an open list say it, too.
    if (fBlockingFaults != fShownFaults) {
        fShownFaults = fBlockingFaults;
        for (auto& window : fBrowser.windows()) {
            if (window->delegate())
                window->delegate()->extensionsChanged();
        }
    }
    // The windows name those of the first kind that there is.
    struct Names { std::vector<std::string> all, inPrivate; };
    std::map<summit::BlockingDelay, Names> delayed;
    const gint64 now = g_get_monotonic_time();
    for (const auto& [identifier, rules] : fRulesPending) {
        auto* extension = findInstalled(identifier);
        // Not while pages wait for a kept list; an older engine does not say
        // which it is, and then the notice comes as before.
        if (!extension || now - rules.since < summit::kBlockingNoticeAfterMs * 1000
            || (rules.pagesWait && rules.compiling && !*rules.compiling))
            continue;
        auto& names = delayed[summit::BlockingDelayOf(rules.progress(now))];
        names.all.push_back(extension->name);
        if (extension->entry.allowPrivateBrowsing)
            names.inPrivate.push_back(extension->name);
    }
    for (auto& window : fBrowser.windows()) {
        if (!window->delegate())
            continue;
        if (const auto fault = window->isTor() ? std::string() : summit::BlockingFaultText(blockingFaults(window->isPrivate(), false)); !fault.empty()) {
            window->delegate()->blockingNotice(fault, true);
            continue;
        }
        std::string text;
        if (!window->isTor()) {
            for (const auto& [delay, names] : delayed) {
                text = summit::BlockingSoonText(window->isPrivate() ? names.inPrivate : names.all, delay);
                if (!text.empty())
                    break;
            }
        }
        window->delegate()->blockingNotice(text, false);
    }
}

void Extensions::start(WebKitNetworkSession* session, const fs::path& storage, const fs::path& catalog)
{
    if (fReady || !session)
        return;
    std::error_code ignored;
    fs::create_directories(storage, ignored);
    fs::create_directories(catalog, ignored);
    fCatalog = std::make_unique<summit::ExtensionCatalog>(catalog);
    fRoot = catalog.parent_path();
    fTemporary = fBrowser.cacheDirectory() / "extension-downloads";
    sInstance = this;
    webkit_summit_extensions_initialize(session, storage.c_str(), &Extensions::sink, this);
    fReady = true;
    call({ { "op", "askPermissions" } }); // an older engine does not know it
    // Rules this engine refused are not tried again at each start (#1276).
    if (const auto build = EngineBuild(); !build.empty())
        call({ { "op", "rulesVersion" }, { "version", build } });
    updateWebRTCPolicy();
    // Compatibility mode's sites (#628): no extension runs there.
    for (const auto& site : fBrowser.profile().CompatibilitySites())
        setExtensionsOffForSite(site, true);
    // Firefox's contextualIdentities and containers' cookieStoreIds (#528):
    // the engine keeps the list (<data>/containers/containers.json, which
    // the browser reads too); the containers' sessions are the browser's.
    if (!fBrowser.containers().empty() || fs::exists(fBrowser.dataDirectory() / "containers" / "containers.json")) {
        webkit_summit_extensions_set_containers((fBrowser.dataDirectory() / "containers").c_str(), [](guint32 container, void* data) -> WebKitNetworkSession* {
            auto& browser = static_cast<Extensions*>(data)->fBrowser;
            // One an extension made a moment ago: its notice may still be on its way.
            if (!browser.findContainer(container))
                browser.containersChanged("created", container);
            return browser.findContainer(container) ? browser.session(false, false, container) : nullptr;
        }, this);
    }
    if (fPrivateSession)
        privateSessionCreated(fPrivateSession);

    // The secret the store card's links carry (hex, as ParseStoreOfferLink wants).
    std::random_device random;
    static constexpr char kHex[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i)
        fStoreOfferToken += kHex[random() & 15];

    fBus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    watchScreenLock();
    if (fBus) {
        // Extensions' notifications (org.freedesktop.Notifications): a click
        // on one or on its buttons.
        fBusSignals.push_back(g_dbus_connection_signal_subscribe(fBus, nullptr, "org.freedesktop.Notifications", "ActionInvoked",
            "/org/freedesktop/Notifications", nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, gpointer self) {
                if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(us)")))
                    return;
                guint32 id = 0;
                const char* action = nullptr;
                g_variant_get(parameters, "(u&s)", &id, &action);
                static_cast<Extensions*>(self)->notificationAction(id, action ? action : "");
            }, this, nullptr));
        fBusSignals.push_back(g_dbus_connection_signal_subscribe(fBus, nullptr, "org.freedesktop.Notifications", "NotificationClosed",
            "/org/freedesktop/Notifications", nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, gpointer self) {
                if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(uu)")))
                    return;
                guint32 id = 0, reason = 0;
                g_variant_get(parameters, "(uu)", &id, &reason);
                static_cast<Extensions*>(self)->notificationClosed(id, reason);
            }, this, nullptr));
    }

    reloadCatalog();
    // Listed as malicious (#447, the copy fetched earlier): turned off
    // before anything loads; the list is fetched again daily.
    enforceBlocks();
    fBlocklistSource = g_timeout_add_seconds(6 * 3600, +[](gpointer self) -> gboolean {
        static_cast<Extensions*>(self)->checkBlocklist();
        return G_SOURCE_CONTINUE;
    }, this);
    g_timeout_add_seconds_once(summit::UpdateCheckDelaySeconds(true), [](gpointer) {
        if (sInstance)
            sInstance->checkBlocklist();
    }, nullptr);
    // Spread store contacts over the first hour, then respect the daily stamp.
    fUpdateSource = g_timeout_add_seconds(summit::UpdateCheckDelaySeconds(false), +[](gpointer self) -> gboolean {
        static_cast<Extensions*>(self)->updateRound(false);
        return G_SOURCE_CONTINUE;
    }, this);
    g_timeout_add_seconds_once(summit::UpdateCheckDelaySeconds(true), [](gpointer) {
        if (sInstance)
            sInstance->updateRound(false);
    }, nullptr);
    // The bookmarks as they are now; their later changes are reported.
    fBookmarkReporter->reporter.Changes(fBrowser.profile().bookmarks);
    for (auto& extension : fInstalled) {
        if (extension.entry.enabled && fSafeModeOff)
            extension.error = "Off in Safe Mode";
        else if (extension.entry.enabled) {
            fStartupQueue.push_back(extension.identifier);
            // Installed before Summit noted permissions: by the list of the last run.
            if (summit::MayHaveBlockingRules(extension.entry.permissions) || HasKeptRules(storage / extension.identifier))
                expectRules(extension.identifier, true);
        } else
            extension.error = "Turned off";
    }
    if (fSafeModeOff)
        g_message("Summit: Safe Mode: extensions are not loaded");
    // Those that block first: pages wait for them.
    std::stable_partition(fStartupQueue.begin(), fStartupQueue.end(), [&](const auto& identifier) { return fRulesPending.contains(identifier); });
    nameTabsAtStartup();
    loadNextAtStartup();
    // Tests: SUMMIT_TEST_INSTALL names a package (.zip, .crx, .xpi) added at
    // startup without the approval dialog (SUMMIT_TEST_INSTALL_PRIVATE=1: and
    // allowed in private windows; SUMMIT_TEST_SITE_ACCESS: its site access
    // then, "click", "all", a site, or setHostAccess JSON). For automated runs only.
    if (const char* package = g_getenv("SUMMIT_TEST_INSTALL"); package && *package) {
        g_message("Summit: test install of %s", log::Private(package));
        installWithoutReview(package, g_getenv("SUMMIT_TEST_INSTALL_PRIVATE"));
    }
}

void Extensions::installWithoutReview(const fs::path& package, bool privateWindows)
{
    if (fPending || fStaged) {
        setStatus("Finish adding the other extension first");
        return;
    }
    fTestInstall = true;
    fTestInstallPrivate = privateWindows;
    install(package, nullptr);
    // Refused at once (unreadable, extensions not available).
    if (!fPending && !fStaged)
        fTestInstall = false;
}

void Extensions::sink(const char* text, void*)
{
    if (!sInstance || !text)
        return;
    json event = json::parse(text, nullptr, false);
    if (!event.is_object())
        return;
    // An exception would otherwise end in the engine's main loop callback.
    try {
        sInstance->onEvent(event);
    } catch (const std::exception& exception) {
        g_warning("Summit: extension event %.200s: %s", log::Private(text), log::Private(exception.what()));
    }
}

json Extensions::call(json request, Reply reply)
{
    if (!fReady)
        return json::object();
    if (reply) {
        uint64_t id = fNextRequest++;
        fReplies[id] = std::move(reply);
        request["id"] = std::to_string(id);
    }
    char* answer = webkit_summit_extensions_request(request.dump().c_str());
    // SUMMIT_EXTENSIONS_DEBUG: the requests too, and what they answered.
    static const bool debug = g_getenv("SUMMIT_EXTENSIONS_DEBUG");
    if (debug)
        g_message("Summit: request: %.400s -> %.200s", log::Private(request.dump()), log::Private(answer));
    json result = json::parse(answer ? answer : "{}", nullptr, false);
    g_free(answer);
    return result.is_object() ? result : json::object();
}

void Extensions::Installed::setBaseURL(std::string url)
{
    baseURL = std::move(url);
    searchProvider = loaded ? summit::ReadExtensionSearchProvider(path, baseURL, identifier) : std::nullopt;
}

void Extensions::reloadCatalog()
{
    std::vector<summit::InstalledExtension> entries;
    std::string error;
    if (fCatalog)
        fCatalog->Load(entries, error);
    std::vector<Installed> list;
    for (auto& entry : entries) {
        Installed extension;
        if (auto* previous = findInstalled(entry.identifier))
            extension = *previous;
        extension.identifier = entry.identifier;
        extension.name = entry.name;
        extension.version = entry.version;
        extension.path = fCatalog->PackagePath(entry).string();
        extension.entry = entry;
        list.push_back(std::move(extension));
    }
    fInstalled = std::move(list);
    notifyChanged();
}

Extensions::Installed* Extensions::findInstalled(const std::string& identifier)
{
    auto it = std::find_if(fInstalled.begin(), fInstalled.end(), [&](auto& extension) { return extension.identifier == identifier; });
    return it != fInstalled.end() ? &*it : nullptr;
}

void Extensions::setStatus(const std::string& status)
{
    fStatus = status;
    if (!status.empty())
        g_message("Summit: %s", log::Private(status));
    for (auto& window : fBrowser.windows()) {
        if (window->delegate())
            window->delegate()->extensionStatus(status);
    }
}

void Extensions::notifyChanged()
{
    std::vector<summit::SearchEngine> providers;
    for (const auto& extension : fInstalled) {
        if (extension.loaded && extension.searchProvider)
            providers.push_back(*extension.searchProvider);
    }
    summit::SetExtensionSearchEngines(std::move(providers));
    refreshCommands();
    pruneSidebars();
    restoreSidebars();
    for (auto& window : fBrowser.windows()) {
        if (window->delegate())
            window->delegate()->extensionsChanged();
    }
}

std::string Extensions::replyProblem(const json& reply) { return Error(reply) ? Describe(reply) : std::string(); }

void Extensions::refreshCommands(std::function<void()> done)
{
    if (!fReady)
        return;
    call({ { "op", "commands" } }, [this, done = std::move(done)](const json& reply) {
        std::vector<summit::ExtensionCommandBinding> list;
        for (auto& item : Messages(reply, "command")) {
            summit::ExtensionCommandBinding binding;
            binding.extension = Text(item, "extension_identifier");
            binding.extensionName = Text(item, "extension_name");
            binding.command = Text(item, "name");
            binding.description = Text(item, "description");
            binding.shortcut = Text(item, "shortcut");
            binding.suggested = Text(item, "suggested_shortcut");
            list.push_back(std::move(binding));
        }
        summit::ResolveExtensionShortcuts(list, [this](const auto& keys) { return keysUsedBy(keys); });
        fCommands = std::move(list);
        if (done)
            done();
    });
}

bool Extensions::hasShortcut(const summit::ExtensionShortcutKeys& keys) const
{
    return fReady && summit::FindExtensionShortcut(fCommands, keys);
}

bool Extensions::handleShortcut(const summit::ExtensionShortcutKeys& keys, Window& window)
{
    // Ctrl+Shift+U makes a new Tor connection there (#1045).
    const auto* binding = window.isTor() ? nullptr : summit::FindExtensionShortcut(fCommands, keys);
    if (!binding || !fReady)
        return false;
    performCommand(binding->extension, binding->command, window);
    return true;
}

// ---------------------------------------------------------------- installing

void Extensions::install(const fs::path& package, Window* from)
{
    if (!fReady) {
        setStatus("Extensions are not available in this build");
        return;
    }
    if (fPending || fStaged) {
        setStatus("Finish adding the other extension first");
        return;
    }
    fApprovalWindow = from ? from->id() : 0;
    std::string error;
    fStaged = fCatalog->Stage(package, error);
    if (!fStaged) {
        setStatus("Could not read the package: " + error);
        return;
    }
    std::vector<summit::InstalledExtension> entries;
    fCatalog->Load(entries, error);
    // As air/OS's installer: the package is named by its staging directory
    // and installs after the others.
    json staged = { { "staged", fStaged->Path().string() }, { "package", fStaged->Path().parent_path().filename().string() },
        { "order", summit::ExtensionCatalog::NextInstallationOrder(entries) } };
    setStatus("Checking " + package.filename().string() + "…");
    prepareStaged(staged);
}

void Extensions::installFromStore(const std::string& pageUrl, Window* from)
{
    if (!fReady)
        return;
    if (fPending || fStaged) {
        setStatus("Finish adding the other extension first");
        return;
    }
    auto item = summit::ParseExtensionStoreURL(pageUrl);
    if (!item) {
        setStatus("Not an extension's store page");
        return;
    }
    fApprovalWindow = from ? from->id() : 0;
    setStatus("Downloading the extension…");
    *fStoreCancelled = false;
    std::weak_ptr<bool> alive = fAlive;
    auto cancelled = fStoreCancelled;
    auto* catalog = fCatalog.get();
    auto temporary = fTemporary;
    std::thread([this, alive, cancelled, catalog, temporary, item = *item] {
        std::error_code ignored;
        fs::create_directories(temporary, ignored);
        std::string expectedIdentity, error;
        std::shared_ptr<summit::StagedExtensionPackage> staged = summit::DownloadStoreExtension(item, temporary, *catalog, *cancelled,
            expectedIdentity, error);
        OnMainLoop([this, alive, staged, expectedIdentity, error, item] {
            if (alive.expired())
                return;
            if (!staged) {
                setStatus(error.empty() ? "The extension could not be downloaded." : error);
                return;
            }
            if (fStaged || fPending) {
                setStatus("Finish adding the other extension first");
                return;
            }
            fStaged = staged;
            std::vector<summit::InstalledExtension> entries;
            std::string ignored;
            fCatalog->Load(entries, ignored);
            json result = { { "staged", fStaged->Path().string() }, { "package", fStaged->Path().parent_path().filename().string() },
                { "order", summit::ExtensionCatalog::NextInstallationOrder(entries) }, { "expectedIdentity", expectedIdentity },
                { "store", item.store == summit::ExtensionStoreItem::Store::Chrome ? "Chrome Web Store" : "Firefox Add-ons" } };
            setStatus("Checking the extension…");
            prepareStaged(result);
        });
    }).detach();
}

// A staged package checked by the engine and offered for approval. A store's
// package must be the item its page shows, and a Chrome Web Store package must
// carry a valid CRX3 signature, as air/OS's ExtensionInstaller requires.
void Extensions::prepareStaged(const json& staged)
{
    std::string path = staged.value("staged", "");
    std::string package = staged.value("package", "");
    uint64_t order = staged.value("order", uint64_t(0));
    std::string expectedIdentity = staged.value("expectedIdentity", "");
    std::string store = staged.value("store", "");
    call({ { "op", "prepare" }, { "path", path } }, [=, this](const json& reply) {
        auto refuse = [&](const std::string& message) {
            call({ { "op", "discard" }, { "token", Text(reply, "token") } });
            fStaged.reset();
            setStatus(message);
        };
        if (Error(reply)) {
            fStaged.reset();
            setStatus("Not a valid extension: " + Describe(reply));
            return;
        }
        json manifest = json::parse(Text(reply, "manifest_json"), nullptr, false);
        if (!manifest.is_object())
            manifest = json::object();
        auto identity = summit::ExtensionIdentity(manifest, "summit-" + package, Text(reply, "verified_crx_id"));
        if (!expectedIdentity.empty() && identity != expectedIdentity) {
            refuse("The downloaded extension's identity does not match the selected store item.");
            return;
        }
        // The store's signature for this identity, and a Mozilla signature
        // that verifies and names this add-on (core, as on air/OS, #443).
        summit::ExtensionPackageFacts facts;
        facts.store = store == "Chrome Web Store" ? "chrome" : store == "Firefox Add-ons" ? "firefox" : "";
        facts.identity = identity;
        facts.verifiedCRX = Text(reply, "verified_crx_id");
        std::string header;
        if (!facts.verifiedCRX.empty()) {
            std::ifstream crx(path, std::ios::binary);
            header.assign(12 + 1024 * 1024, '\0');
            crx.read(header.data(), static_cast<std::streamsize>(header.size()));
            header.resize(static_cast<size_t>(crx.gcount()));
        }
        facts.crxHeader = header;
        facts.xpiSignature = Text(reply, "xpi_signature");
        facts.xpiSigner = Text(reply, "xpi_signer");
        facts.xpiError = Text(reply, "xpi_signature_error");
        // Outside extension developer mode a package must be the Chrome Web
        // Store's or Mozilla's (#443).
        facts.storeSignatureRequired = !fBrowser.profile().extensionDeveloperMode;
        if (summit::LoadExtensionBlocklist(fRoot).contains(identity)) {
            refuse("Summit will not install this extension: it is on " + std::string(summit::kExtensionBlocklistCredit) + ".");
            return;
        }
        if (auto problem = summit::ExtensionPackageProblem(facts); !problem.empty()) {
            refuse(problem);
            return;
        }
        Pending pending;
        pending.token = Text(reply, "token");
        pending.name = Text(reply, "name");
        pending.version = Text(reply, "version");
        pending.permissions = Strings(reply, "permission");
        // File access is the person's choice per extension (as on air/OS), not part of adding it.
        for (auto& origin : Strings(reply, "origin")) {
            if (origin.rfind("file:", 0) != 0)
                pending.origins.push_back(origin);
        }
        pending.details = reply;
        pending.package = package;
        pending.order = order;
        // A package added from a file can identify its store too. Use the
        // same rule here as at startup so the first check works immediately.
        pending.source = facts.store.empty() ? summit::ExtensionUpdateSource(manifest, identity, facts.verifiedCRX) : facts.store;
        fPending = std::move(pending);
        setStatus({ });
        // Tests (SUMMIT_TEST_INSTALL): added without asking.
        if (fTestInstall) {
            approve(true);
            return;
        }
        Window* window = windowById(fApprovalWindow);
        if (!window || !window->delegate())
            window = currentWindow();
        if (window && window->delegate())
            window->delegate()->showExtensionApproval(*fPending);
        else
            approve(false);
    });
}

void Extensions::rememberActionArea(const std::string& identifier, const std::string& area)
{
    if (area.empty()) return;
    auto& profile = fBrowser.profile();
    if (profile.RememberExtensionActionArea(identifier, area)) fBrowser.saveSoon();
    const json settings = { { "isOnToolbar", profile.ExtensionActionArea(identifier) != "menupanel" } };
    call({ { "op", "uiEvent" }, { "event", "action.userSettings" }, { "extension", identifier }, { "json", settings.dump() } });
}

void Extensions::approve(bool allow)
{
    if (!fPending)
        return;
    Pending pending = std::move(*fPending);
    fPending.reset();
    if (!allow) {
        call({ { "op", "discard" }, { "token", pending.token } });
        fStaged.reset();
        return;
    }
    json manifest = json::parse(Text(pending.details, "manifest_json"), nullptr, false);
    if (!manifest.is_object())
        manifest = json::object();
    // The identity and installation as air/OS's installer gives them.
    auto identifier = summit::ExtensionIdentity(manifest, "summit-" + pending.package, Text(pending.details, "verified_crx_id"));
    if (findInstalled(identifier)) {
        call({ { "op", "discard" }, { "token", pending.token } });
        fStaged.reset();
        setStatus(pending.name + " is already added");
        return;
    }
    auto fingerprint = Text(pending.details, "fingerprint");
    json load = { { "op", "load" }, { "token", pending.token }, { "purpose", "approved" }, { "uniqueIdentifier", identifier },
        { "expectedFingerprint", fingerprint }, { "permissions", pending.permissions }, { "origins", pending.origins },
        { "installation", pending.package }, { "order", std::to_string(pending.order) } };
    call(load, [this, pending, identifier, fingerprint, startupURL = summit::ExtensionStartupURL(manifest),
        area = summit::ExtensionDefaultActionArea(manifest)](const json& reply) {
        if (Error(reply)) {
            fStaged.reset();
            setStatus(pending.name + " could not be loaded: " + Describe(reply));
            return;
        }
        summit::InstalledExtension entry;
        entry.identifier = identifier;
        entry.name = pending.name;
        entry.version = pending.version;
        entry.fingerprint = fingerprint;
        entry.package = pending.package;
        entry.installationOrder = pending.order;
        entry.source = pending.source;
        entry.permissions = pending.permissions;
        entry.origins = pending.origins;
        std::string error;
        if (!fStaged || !fCatalog->Install(*fStaged, entry, error))
            g_warning("Summit: recording %s: %s", log::Plain(pending.name), log::Plain(error));
        fStaged.reset();
        reloadCatalog();
        forgetSiteAccess(identifier);
        // userScripts has a switch of its own, off until the person turns it
        // on (#446), as on air/OS.
        if (std::find(pending.permissions.begin(), pending.permissions.end(), "userScripts") != pending.permissions.end())
            changeSiteAccess(identifier, { { "revokePermissions", json::array({ "userScripts" }) } });
        if (auto* extension = findInstalled(identifier)) {
            extension->loaded = true;
            extension->error.clear();
            extension->setBaseURL(Text(reply, "base_url"));
            extension->sidebarURL = Text(reply, "sidebar_url");
            extension->sidebarTitle = Text(reply, "sidebar_title");
            extension->startupURL = startupURL;
            // sidebar_action's open_at_install: a fresh install opens it in
            // the front window, as on air/OS (startup restores the saved one).
            if (Bool(reply, "sidebar_open_at_install") && !extension->sidebarURL.empty()) {
                if (auto* front = fBrowser.focusedWindow(); front && sidebarAllowed(*front))
                    openSidebar(*front, identifier);
            }
            rememberActionArea(identifier, area);
            reportExtensionChange("installed", *extension);
            if (summit::MayHaveBlockingRules(pending.permissions))
                expectRules(identifier);
            auto* window = fBrowser.focusedWindow();
            if (extension->searchProvider && extension->searchProvider->requestsDefault && window && window->delegate()) {
                const auto provider = *extension->searchProvider;
                std::weak_ptr<bool> alive = fAlive;
                window->delegate()->confirm("Search engine", "Use " + provider.name + " as your default search engine?", "Use Search Engine",
                    [this, alive, identifier, provider](bool accepted) {
                        auto live = alive.lock();
                        if (!accepted || !live || !*live) return;
                        auto* current = findInstalled(identifier);
                        if (current && current->loaded && current->searchProvider && current->searchProvider->urlTemplate == provider.urlTemplate
                            && fBrowser.profile().ChooseSearchEngine(provider.id))
                            fBrowser.saveSoon();
                    });
            }
        }
        if (fTestInstall) {
            // SUMMIT_TEST_SITE_ACCESS: site-access changes (setHostAccess
            // JSON, or "click"/"all"/a site) applied after the test install.
            if (const char* changes = g_getenv("SUMMIT_TEST_SITE_ACCESS"); changes && *changes) {
                fTestSiteAccess = { identifier, changes };
                changeSiteAccess(identifier, json::object());
            }
            fTestInstall = false;
            if (std::exchange(fTestInstallPrivate, false))
                setAllowedInPrivate(identifier, true);
        }
        // The stores' cards now offer to manage it.
        for (auto& window : fBrowser.windows()) {
            for (auto& tab : window->tabs())
                updateStoreOffer(*tab);
        }
        setStatus(pending.name + " was added");
        notifyChanged();
        syncTabs();
        refreshActions();
    });
}

namespace {

// As air/OS's ExtensionPermissionPrompt.
const std::map<std::string, std::string>& PermissionTexts()
{
    static const std::map<std::string, std::string> descriptions {
        { "tabs", "See open tabs and their addresses" },
        { "history", "Read and change browsing history" },
        { "bookmarks", "Read and change bookmarks" },
        { "tabGroups", "See and manage tab groups" },
        { "topSites", "Read a list of your most visited websites" },
        { "readingList", "Read and change entries in the Reading List" },
        { "pageCapture", "Save the pages of tabs it can access" },
        { "desktopCapture", "Capture the content of your screen" },
        { "tabCapture", "Capture the content of tabs" },
        { "contentSettings", "Change which sites may use JavaScript, pop-ups, notifications, your location, camera and microphone" },
        { "browserSettings", "Read and change browser settings" },
        { "system.storage", "Identify and eject storage devices" },
        { "downloads", "Manage downloads" },
        { "cookies", "Access cookies on permitted sites" },
        { "clipboardRead", "Read the clipboard" },
        { "clipboardWrite", "Write to the clipboard" },
        { "notifications", "Show notifications" },
        { "nativeMessaging", "Communicate with installed applications" },
        { "debugger", "Control pages in tabs: read and change them, click and type in them" },
        { "webRequest", "Observe requests to permitted sites" },
        { "scripting", "Run scripts on permitted sites" },
        { "userScripts", "Run user scripts you add on permitted sites" },
        { "storage", "Store extension data" },
    };
    return descriptions;
}

bool IsEverySite(const std::string& origin)
{
    return origin == "<all_urls>" || origin == "*://*/*" || origin == "http://*/*" || origin == "https://*/*";
}

} // namespace

std::string Extensions::permissionText(const std::string& permission)
{
    const auto& texts = PermissionTexts();
    const auto it = texts.find(permission);
    return it != texts.end() ? it->second : summit::ExtensionDisplayText(permission);
}

std::vector<std::string> Extensions::describeAccess(const Pending& pending)
{
    const auto& descriptions = PermissionTexts();
    std::vector<std::string> lines;
    bool everySite = false;
    std::vector<std::string> sites;
    for (auto& origin : pending.origins) {
        if (IsEverySite(origin))
            everySite = true;
        else
            sites.push_back(origin);
    }
    if (everySite)
        lines.push_back("Read and change your data on all websites");
    else if (!sites.empty()) {
        std::string text = "Read and change your data on ";
        for (size_t i = 0; i < sites.size() && i < 5; ++i)
            text += (i ? ", " : "") + sites[i];
        if (sites.size() > 5)
            text += " and " + std::to_string(sites.size() - 5) + " more";
        lines.push_back(text);
    }
    if (auto url = summit::ExtensionStartupURL(json::parse(Text(pending.details, "manifest_json"), nullptr, false)); !url.empty())
        lines.push_back("Open " + url + " when Summit starts");
    for (auto& permission : pending.permissions) {
        if (auto it = descriptions.find(permission); it != descriptions.end())
            lines.push_back(it->second);
    }
    return lines;
}

void Extensions::askPermissions(const json& fields)
{
    const auto identifier = Text(fields, "identifier");
    const auto extension = Text(fields, "extension_identifier");
    if (identifier.empty())
        return;
    dismissPermissionQuestion();
    auto respond = [this, identifier, extension](bool allowed) {
        call({ { "op", "respondPermission" }, { "identifier", identifier }, { "allowed", allowed } });
        // Its list in the Extensions window, once the engine has kept it.
        if (allowed)
            g_timeout_add_once(500, [](gpointer data) {
                std::unique_ptr<std::string> extension(static_cast<std::string*>(data));
                if (sInstance)
                    sInstance->changeSiteAccess(*extension, json::object());
            }, new std::string(extension));
    };
    Window* window = fPopup && fPopup->extension == extension ? fPopup->window : nullptr;
    if (!window)
        window = fBrowser.focusedWindow();
    if (!window)
        window = currentWindow();
    const auto permissions = Strings(fields, "permission"), origins = Strings(fields, "origin");
    if (!window || !window->delegate() || (permissions.empty() && origins.empty())) {
        respond(false);
        return;
    }
    // Every one of them is named: the answer is for all.
    std::string text = "It could also:";
    if (std::any_of(origins.begin(), origins.end(), IsEverySite))
        text += "\n• Read and change your data on all websites";
    for (const auto& origin : origins)
        if (!IsEverySite(origin))
            text += "\n• Read and change your data on " + summit::ExtensionDisplayText(origin);
    for (const auto& permission : permissions)
        text += "\n• " + permissionText(permission);
    // Its popup would lie over the question.
    if (fPopup && fPopup->extension == extension)
        destroyPopup();
    fPermissionQuestion = identifier;
    auto close = window->delegate()->askExtensionAccess("Give “" + summit::ExtensionDisplayText(Text(fields, "extension_name")) + "” more access?", text,
        [this, alive = std::weak_ptr<bool>(fAlive), identifier, respond](bool allowed) {
            if (auto held = alive.lock(); !held || !*held || fPermissionQuestion != identifier)
                return;
            fPermissionQuestion.clear();
            fClosePermissionQuestion = { };
            respond(allowed);
        });
    if (fPermissionQuestion == identifier)
        fClosePermissionQuestion = std::move(close);
}

void Extensions::dismissPermissionQuestion()
{
    fPermissionQuestion.clear();
    if (auto close = std::exchange(fClosePermissionQuestion, { }))
        close();
}

void Extensions::openAtStartup(std::function<void(const std::string&)> open)
{
    if (!fCatalog || !fCatalog->MayOverrideStartup()) {
        open({});
        return;
    }
    fOpenAtStartup = std::move(open);
    finishStartup();
}

void Extensions::finishStartup()
{
    if (!fOpenAtStartup || fStartupLoading || !fStartupQueue.empty()) return;
    const Installed* winner = nullptr;
    for (const auto& extension : fInstalled) {
        if (extension.loaded && !extension.startupURL.empty()
            && (!winner || extension.entry.installationOrder > winner->entry.installationOrder))
            winner = &extension;
    }
    const auto url = winner ? winner->startupURL : std::string();
    std::exchange(fOpenAtStartup, {})(url);
}

void Extensions::turnOnAfterSafeMode()
{
    if (!fSafeModeOff || !fReady)
        return;
    fSafeModeOff = false;
    for (auto& extension : fInstalled) {
        if (extension.entry.enabled && !extension.loaded && extension.error == "Off in Safe Mode") {
            extension.error.clear();
            fStartupQueue.push_back(extension.identifier);
        }
    }
    g_message("Summit: Safe Mode: extensions turned back on");
    nameTabsAtStartup();
    loadNextAtStartup();
    notifyChanged();
}

void Extensions::setExtensionsOffForSite(const std::string& site, bool off)
{
    if (!fReady || site.empty())
        return;
    call({ { "op", "setExtensionsOffForSite" }, { "site", site }, { "off", off } });
}

// An extension finds every tab when it starts, and each tab without a page needs
// a placeholder for that. With hundreds of tabs that takes seconds: a few
// milliseconds at a time, the tabs in front first, while the packages are read,
// and the extensions load when the last one is there (#1311).
void Extensions::nameTabsAtStartup()
{
    // Where an extension may choose the first page, the windows wait for it.
    if (fStartupQueue.empty() || fNameSource || (fBrowser.windows().empty() && fCatalog->MayOverrideStartup()))
        return;
    fTabsListed = false;
    // After the windows' events and their drawing (GTK draws at 120), before
    // idle work.
    fNameSource = g_idle_add_full(G_PRIORITY_HIGH_IDLE + 30, [](gpointer data) -> gboolean {
        auto& self = *static_cast<Extensions*>(data);
        if (self.nameNextTabs())
            return G_SOURCE_CONTINUE;
        self.fNameSource = 0;
        // Those that block first: pages wait for them.
        auto loads = std::exchange(self.fAfterTabs, { });
        for (const bool blocks : { true, false }) {
            for (auto& [identifier, load] : loads) {
                if (!load || (blocks && !self.fRulesPending.contains(identifier)))
                    continue;
                // Removed or turned off while the tabs got their placeholders.
                auto* extension = self.findInstalled(identifier);
                std::exchange(load, nullptr)(extension && extension->entry.enabled);
            }
        }
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

bool Extensions::anyLoaded() const
{
    return std::any_of(fInstalled.begin(), fInstalled.end(), [](const auto& extension) { return extension.loaded; });
}

void Extensions::listTabsToName()
{
    std::vector<uint64_t> front, others;
    for (const auto& window : fBrowser.windows()) {
        if (window->isTor())
            continue;
        for (const auto& tab : window->tabs()) {
            if (!tab->mirror() && !pageOf(*tab))
                (tab.get() == window->selected() ? front : others).push_back(tab->id());
        }
    }
    front.insert(front.end(), others.begin(), others.end());
    fTabsToName.assign(front.rbegin(), front.rend());
}

// Whether tabs are left.
bool Extensions::nameNextTabs()
{
    constexpr gint64 kTurn = 5000; // microseconds
    if (fBrowser.restoringWindows())
        return true; // all of the last session's windows first
    if (!std::exchange(fTabsListed, true))
        listTabsToName();
    const gint64 start = g_get_monotonic_time();
    while (!fTabsToName.empty() && g_get_monotonic_time() - start < kTurn) {
        // Closed since, or its page was made: nothing to do.
        Tab* tab = fBrowser.findTab(fTabsToName.back());
        fTabsToName.pop_back();
        if (!tab)
            continue;
        fBrowser.ensurePlaceholder(*tab);
        nameTab(*tab);
    }
    return !fTabsToName.empty();
}

void Extensions::loadNextAtStartup()
{
    while (fStartupLoading < kStartupLoadsAtOnce && !fStartupQueue.empty()) {
        auto identifier = fStartupQueue.front();
        fStartupQueue.erase(fStartupQueue.begin());
        ++fStartupLoading;
        loadInstalled(identifier, [this] {
            --fStartupLoading;
            loadNextAtStartup();
            if (!fStartupLoading && fStartupQueue.empty()) {
                // Tabs (and the placeholders of tabs without a page) once something runs.
                syncTabs();
                finishStartup();
            }
        });
    }
}

// An installed extension, as air/OS's ExtensionController loads one: its
// saved state brings back the origins granted; the permissions are the
// package's current ones, covered by the consent recorded for this fingerprint.
void Extensions::loadInstalled(const std::string& identifier, std::function<void()> done)
{
    auto* extension = findInstalled(identifier);
    if (!extension) {
        done();
        return;
    }
    call({ { "op", "prepare" }, { "path", extension->path } }, [this, identifier, done](const json& prepared) {
        auto* extension = findInstalled(identifier);
        if (!extension) {
            call({ { "op", "discard" }, { "token", Text(prepared, "token") } });
            done();
            return;
        }
        auto& entry = extension->entry;
        if (Error(prepared)) {
            extension->error = "The package could not be read";
            notifyChanged();
            done();
            return;
        }
        if (Text(prepared, "fingerprint") != entry.fingerprint) {
            call({ { "op", "discard" }, { "token", Text(prepared, "token") } });
            extension->error = "The installed package has changed and requires new approval.";
            notifyChanged();
            done();
            return;
        }
        // Installed from a file before Summit updated extensions (#481): where its updates come from.
        if (entry.source.empty()) {
            json manifest = json::parse(Text(prepared, "manifest_json"), nullptr, false);
            auto source = manifest.is_object() ? summit::ExtensionUpdateSource(manifest, identifier, Text(prepared, "verified_crx_id")) : std::string();
            std::string error;
            if (!source.empty() && fCatalog->Modify(identifier, [&](summit::InstalledExtension& record) { record.source = source; }, error))
                entry.source = source;
        }
        json load = { { "op", "load" }, { "token", Text(prepared, "token") }, { "purpose", "startup" },
            { "uniqueIdentifier", identifier }, { "expectedFingerprint", entry.fingerprint },
            { "permissions", summit::ExtensionStartupPermissions(Strings(prepared, "permission")) }, { "installation", entry.package },
            { "order", std::to_string(entry.installationOrder) }, { "allowFileURLs", entry.allowFileURLs },
            { "allowPrivateBrowsing", entry.allowPrivateBrowsing } };
        const auto manifest = json::parse(Text(prepared, "manifest_json"), nullptr, false);
        auto whenLoaded = [this, identifier, done, startupURL = summit::ExtensionStartupURL(manifest),
            area = summit::ExtensionDefaultActionArea(manifest)](const json& reply) {
            forgetSiteAccess(identifier);
            if (auto* extension = findInstalled(identifier)) {
                extension->loaded = !Error(reply);
                extension->setBaseURL(Text(reply, "base_url"));
                extension->sidebarURL = Text(reply, "sidebar_url");
                extension->sidebarTitle = Text(reply, "sidebar_title");
                extension->startupURL = startupURL;
                if (extension->loaded) rememberActionArea(identifier, area);
                // Turned on again; a start expects them earlier, and counts from now on.
                if (extension->loaded && (fRulesPending.contains(identifier) || summit::MayHaveBlockingRules(extension->entry.permissions)))
                    expectRules(identifier);
                // A restored session's pages of this extension were made
                // before it loaded, as web pages: made again as its pages
                // now, as air/OS creates them once loading ends.
                const auto base = Text(reply, "base_url");
                std::vector<Tab*> early;
                for (auto& window : fBrowser.windows()) {
                    for (auto& tab : window->tabs()) {
                        if (extension->loaded && !base.empty() && tab->view() && !tab->fExtensionPage && tab->url().starts_with(base))
                            early.push_back(tab.get());
                    }
                }
                for (auto* tab : early)
                    fBrowser.navigate(*tab, std::string(tab->url()));
                extension->error = extension->loaded ? std::string() : "Could not be loaded: " + Describe(reply);
                if (!extension->loaded)
                    g_warning("Summit: extension %s: %s", log::Plain(extension->name), log::Private(extension->error));
            }
            notifyChanged();
            refreshActions();
            done();
        };
        if (fNameSource) {
            // Turned off and on again meanwhile: once, as it is now.
            if (auto earlier = fAfterTabs.find(identifier); earlier != fAfterTabs.end())
                std::exchange(earlier->second, nullptr)(false);
            fAfterTabs[identifier] = [this, load, whenLoaded, done](bool wanted) {
                if (wanted) {
                    call(load, whenLoaded);
                    return;
                }
                call({ { "op", "discard" }, { "token", Text(load, "token") } });
                done();
            };
        } else
            call(load, whenLoaded);
    });
}

// As air/OS's ExtensionController: unloaded, forgotten by the catalog, then
// what it kept (its storage, its website data and its unpacked package), and
// last its package.
void Extensions::remove(const std::string& identifier)
{
    auto* extension = findInstalled(identifier);
    if (!extension)
        return;
    std::string name = extension->name;
    std::string uninstallURL = extension->entry.uninstallURL;
    fDownloadUIHidden.erase(identifier);
    forgetSiteAccess(identifier);
    std::erase_if(fWaitingUpdates, [&](auto& waiting) { return waiting.identifier == identifier; });
    call({ { "op", "unload" }, { "extension", identifier } }, [this, identifier, name, uninstallURL](const json&) {
        std::string package, path, error;
        std::vector<summit::InstalledExtension> entries;
        if (fCatalog->Load(entries, error)) {
            for (auto& entry : entries) {
                if (entry.identifier == identifier) {
                    package = entry.package;
                    path = fCatalog->PackagePath(entry).string();
                }
            }
        }
        error.clear();
        bool forgotten = fCatalog->Forget(identifier, error);
        reloadCatalog();
        refreshActions();
        if (!forgotten) {
            setStatus(name + " could not be removed: " + error);
            return;
        }
        if (fBrowser.profile().ForgetExtensionSearchEngine(identifier)) fBrowser.saveSoon();
        // management.onUninstalled, and runtime.setUninstallURL's page.
        call({ { "op", "extensionsChanged" }, { "event", "uninstalled" }, { "extension", identifier }, { "json", json(identifier).dump() } });
        if (!uninstallURL.empty()) {
            if (Window* window = currentWindow())
                fBrowser.openTab(*window, uninstallURL, true);
        }
        call({ { "op", "removeData" }, { "extension", identifier }, { "package", path } }, [this, name, package](const json& removed) {
            std::string error;
            if (Error(removed))
                error = "Some of the saved data of " + name + " could not be deleted (error " + std::to_string(Error(removed)) + ")";
            else if (!package.empty() && !fCatalog->RemovePackage(package, error))
                error = "The package of " + name + " could not be deleted: " + error;
            else
                error.clear();
            setStatus(error.empty() ? name + " was removed" : error);
        });
    });
}

// ---------------------------------------------------------------- tabs and windows

uint64_t Extensions::pageIdentifier(WebKitWebView* view) const
{
    return view ? webkit_summit_extensions_page_identifier(view) : 0;
}

uint64_t Extensions::pageOf(const Tab& tab) const
{
    return pageIdentifier(tab.view() ? tab.view() : tab.fPlaceholder);
}

Tab* Extensions::tabForPage(uint64_t page) const
{
    if (!page)
        return nullptr;
    for (auto& window : fBrowser.windows()) {
        for (auto& tab : window->tabs()) {
            if (pageOf(*tab) == page)
                return tab.get();
        }
    }
    return nullptr;
}

std::vector<Tab*> Extensions::tabsNamed(const json& fields, const char* field) const
{
    std::vector<Tab*> tabs;
    for (auto& page : Strings(fields, field)) {
        if (Tab* tab = tabForPage(ParseUnsigned(page)))
            tabs.push_back(tab);
    }
    return tabs;
}

Window* Extensions::windowById(uint64_t id) const
{
    for (auto& window : fBrowser.windows()) {
        if (window->id() == id)
            return window.get();
    }
    return nullptr;
}

// A window field is the messenger given to setWindowTabs: {"target": "<id>"}.
Window* Extensions::windowNamed(const json& fields, const char* field) const
{
    const json* value = First(fields, field);
    if (!value || !value->is_object())
        return nullptr;
    // Private windows too: the engine shows them only to the extensions
    // allowed in private browsing.
    return windowById(ParseUnsigned(OptionString(*value, "target")));
}

Window* Extensions::currentWindow() const
{
    if (Window* focused = fBrowser.focusedWindow(); focused && !focused->isPrivate())
        return focused;
    for (auto& window : fBrowser.windows()) {
        if (!window->isPrivate())
            return window.get();
    }
    return nullptr;
}

void Extensions::reportReader(Tab& tab, bool available, bool active)
{
    // The interfaces' Reader button.
    if (tab.fReaderAvailable != available || tab.fReaderActive != active) {
        tab.fReaderAvailable = available;
        tab.fReaderActive = active;
        fBrowser.changed(tab, ReaderChanged);
    }
    if (fReady && tab.view())
        call({ { "op", "setTabReader" }, { "page", std::to_string(pageOf(tab)) }, { "available", available }, { "active", active } });
}

void Extensions::readerPageChanged(Tab& tab, bool finished)
{
    const char* uri = webkit_web_view_get_uri(tab.view());
    bool readerPage = uri && !tab.fReaderURL.empty() && tab.fReaderURL == uri;
    if (!finished) {
        ++tab.fReaderGeneration;
        reportReader(tab, readerPage, readerPage);
        return;
    }
    if (readerPage) {
        reportReader(tab, true, true);
        return;
    }
    if (tab.url().starts_with("https://") || tab.url().starts_with("http://"))
        evaluateReader(tab, false);
}

void Extensions::toggleReader(Tab& tab, std::function<void(const std::string&)> done)
{
    if (!tab.view()) {
        done("The page is not loaded.");
        return;
    }
    const char* uri = tab.showsPage() ? tab.url().c_str() : nullptr;
    if (uri && !tab.fReaderURL.empty() && tab.fReaderURL == uri) {
        // Back to the page the article came from.
        if (webkit_web_view_can_go_back(tab.view()))
            fBrowser.goBack(tab);
        else
            fBrowser.navigate(tab, tab.fReaderSource);
        done({});
        return;
    }
    if (!uri || !(g_str_has_prefix(uri, "https://") || g_str_has_prefix(uri, "http://"))) {
        done("Reader view shows articles of web pages.");
        return;
    }
    evaluateReader(tab, true, std::move(done));
}

void Extensions::readerAlways(Tab& tab)
{
    const std::string url = tab.showsPage() ? tab.url() : std::string();
    if (tab.fReaderAutoShown != url)
        tab.fReaderAutoShown.clear();
    // Private and Tor tabs start from the defaults (#463), as air/OS.
    if (url.empty() || !tab.fReaderAutoShown.empty() || tab.unrecorded() || tab.isTor())
        return;
    const auto& shields = fBrowser.profile().siteShields;
    auto found = shields.find(summit::CrossSiteCookieSite(url));
    if (found == shields.end() || !found->second.readerAlways)
        return;
    evaluateReader(tab, true, [](const std::string& error) {
        if (!error.empty())
            g_message("Summit: Reader view for this site: %s", log::Private(error));
    });
}

void Extensions::evaluateReader(Tab& tab, bool extract, std::function<void(const std::string&)> done)
{
    static const auto probe = MakeReaderProbeScript(BuiltInResource("reader/Readability-readerable.js"));
    static const auto extraction = MakeReaderExtractScript(BuiltInResource("reader/Readability.js"),
        BuiltInResource("reader/purify.js"), BuiltInResource("reader/extract.js"));
    struct Request {
        uint64_t page, generation;
        bool extract;
        std::function<void(const std::string&)> done;
    };
    const auto& script = extract ? extraction : probe;
    if (extract)
        fBrowser.translation().beforeReader(tab);
    webkit_web_view_evaluate_javascript(tab.view(), script.c_str(), script.size(), HeldWorld("summit-reader"), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Request> request(static_cast<Request*>(data));
            auto* view = WEBKIT_WEB_VIEW(object);
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(view, result, nullptr);
            if (!sInstance)
                return;
            auto* tab = sInstance->tabForPage(request->page);
            if (!tab || tab->view() != view || tab->fReaderGeneration != request->generation) {
                if (request->done)
                    request->done("The article changed while entering Reader view.");
                return;
            }
            if (!request->extract) {
                const bool available = value && jsc_value_is_boolean(value) && jsc_value_to_boolean(value);
                sInstance->reportReader(*tab, available, false);
                if (available)
                    sInstance->readerAlways(*tab);
                return;
            }
            g_autofree char* text = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            const char* uri = tab->showsPage() ? tab->url().c_str() : nullptr;
            auto article = text && strlen(text) <= 4000000 ? json::parse(text, nullptr, false) : json();
            auto html = article.is_object() ? Text(article, "html") : std::string();
            if (!uri || html.empty() || html.size() > 3500000 || Text(article, "url") != uri) {
                request->done("The page has no article for Reader view.");
                return;
            }
            g_autofree char* uuid = g_uuid_string_random();
            tab->fReaderSource = uri;
            // Not opened by itself again for this page (#639).
            tab->fReaderAutoShown = uri;
            tab->fReaderURL = std::string("summit-reader://") + uuid + "/";
            tab->fReaderHTML = std::move(html);
            Browser::shared().loadIn(*tab, tab->fReaderURL);
            request->done({});
        }, new Request { pageOf(tab), tab.fReaderGeneration, extract, std::move(done) });
}

void Extensions::syncTabsSoon()
{
    if (!fReady || fSyncSource)
        return;
    fSyncSource = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer self) -> gboolean {
        auto* extensions = static_cast<Extensions*>(self);
        extensions->fSyncSource = 0;
        extensions->syncTabs();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Extensions::announcePageSoon()
{
    if (!fReady || fAnnounceSource)
        return;
    // With hundreds of tabs the engine needs seconds for each announcement
    // (#1288), and the page would have to wait for it: there it stays idle work.
    static constexpr size_t kMany = 100;
    size_t tabs = 0;
    for (const auto& window : fBrowser.windows())
        tabs += window->tabs().size();
    if (tabs > kMany) {
        syncTabsSoon();
        return;
    }
    fAnnounceSource = g_idle_add_full(G_PRIORITY_HIGH, [](gpointer self) -> gboolean {
        auto* extensions = static_cast<Extensions*>(self);
        extensions->fAnnounceSource = 0;
        extensions->reportTabs(nullptr, nullptr, false);
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

// Tells the engine which tabs each window has (BWebKitContext::SetBrowserWindowTabs).
// Private windows' pages are the private session's, which the extensions
// allowed in private browsing serve too (privateSessionCreated).
void Extensions::syncTabs(Window* first, Tab* moved)
{
    if (fSyncSource) {
        g_source_remove(fSyncSource);
        fSyncSource = 0;
    }
    reportTabs(first, moved, true);
}

// What the engine knows of a tab beside its place in the window.
void Extensions::nameTab(Tab& tab)
{
    const uint64_t id = pageOf(tab);
    if (!id)
        return;
    // As air/OS's SetBrowserTabDiscarded: a placeholder shows the tab's address and title.
    std::string discarded = tab.view() ? std::string() : std::to_string(id) + "\n" + tab.url() + "\n" + tab.title();
    if (discarded != tab.fReportedDiscarded) {
        auto reply = call({ { "op", "setTabDiscarded" }, { "page", std::to_string(id) }, { "discarded", !tab.view() },
            { "url", tab.url() }, { "title", tab.title() } });
        if (reply.contains("error"))
            g_warning("Summit: setTabDiscarded: %s", log::Private(reply.dump()));
        tab.fReportedDiscarded = discarded;
    }
    // BWebKitContext::SetBrowserTabPinned: a page made since (the
    // tab's page replaced) is told again.
    if (uint64_t pinned = tab.pinned() ? id : 0; pinned != tab.fReportedPinned) {
        if (tab.fReportedPinned && tab.fReportedPinned != id)
            call({ { "op", "setTabPinned" }, { "page", std::to_string(tab.fReportedPinned) }, { "pinned", false } });
        call({ { "op", "setTabPinned" }, { "page", std::to_string(id) }, { "pinned", tab.pinned() } });
        tab.fReportedPinned = pinned;
    }
}

// placeholders: tabs without any page get one, which takes long with many tabs;
// without it they are left to the next sync.
void Extensions::reportTabs(Window* first, Tab* moved, bool placeholders)
{
    if (!fReady)
        return;
    // Tabs without a live page are tabs too: while extensions run, such a tab
    // has a placeholder page (never loaded) that names it.
    const bool running = anyLoaded();
    Window* focused = currentWindow();
    std::vector<Window*> order;
    if (first)
        order.push_back(first);
    for (auto& window : fBrowser.windows()) {
        if (window.get() != first)
            order.push_back(window.get());
    }
    // Tor windows are no extension's (#556): extensions never learn of them
    // (their pages have no extension controller either).
    std::erase_if(order, [](Window* window) { return window->isTor(); });
    std::stable_partition(order.begin(), order.end(), [&](Window* window) { return window == first || takesPage(*window); });
    std::map<uint64_t, uint64_t> reported;
    for (Window* window : order) {
        json pages = json::array();
        json movedPages = json::array();
        json highlighted = json::array();
        uint64_t active = 0;
        for (auto& owned : window->tabs()) {
            Tab& tab = *owned;
            if (running && placeholders)
                fBrowser.ensurePlaceholder(tab);
            uint64_t id = pageOf(tab);
            if (!id)
                continue;
            nameTab(tab);
            pages.push_back(std::to_string(id));
            reported[id] = window->id();
            if (tab.highlighted())
                highlighted.push_back(std::to_string(id));
            if (&tab == moved)
                movedPages.push_back(std::to_string(id));
            if (&tab == window->selected())
                active = id;
        }
        call({ { "op", "setWindowTabs" }, { "window", std::to_string(window->id()) }, { "pages", pages }, { "moved", movedPages }, { "highlighted", highlighted },
            { "active", std::to_string(active) }, { "focused", window == focused } });
        // BWebKitContext::SetBrowserWindowTabGroups: each group and its
        // tabs, in the order of their tabs (tabGroups, a tab's groupId).
        json groups = json::array();
        std::set<int64_t> listed;
        for (auto& owned : window->tabs()) {
            const int64_t id = owned->group();
            const auto* group = id ? window->group(id) : nullptr;
            if (!group || listed.contains(id))
                continue;
            listed.insert(id);
            json groupPages = json::array();
            for (auto& member : window->tabs())
                if (member->group() == id)
                    if (uint64_t page = pageOf(*member))
                        groupPages.push_back(std::to_string(page));
            groups.push_back({ { "id", std::to_string(id) }, { "title", group->title }, { "color", group->color }, { "collapsed", group->collapsed },
                { "pages", groupPages } });
        }
        if (auto reported = groups.dump(); reported != window->fReportedGroups) {
            auto reply = call({ { "op", "setWindowTabGroups" }, { "window", std::to_string(window->id()) }, { "groups", groups } });
            if (reply.contains("error"))
                g_warning("Summit: setWindowTabGroups: %s", log::Private(reply.dump()));
            window->fReportedGroups = reported;
        }
        // BWebKitContext::SetBrowserWindowProperties: windows.Window type and state.
        if (auto properties = window->type() + "/" + window->state(); properties != window->fReportedProperties) {
            call({ { "op", "setWindowProperties" }, { "window", std::to_string(window->id()) }, { "type", window->type() },
                { "state", window->state() } });
            window->fReportedProperties = properties;
        }
        // The actions are those of the shown tab.
        if (fReportedActive[window->id()] != active) {
            fReportedActive[window->id()] = active;
            refreshActions(*window);
        }
    }
    fReportedWindows = std::move(reported);
    for (uint64_t window : std::exchange(fClosedWindows, {}))
        call({ { "op", "setWindowTabs" }, { "window", std::to_string(window) }, { "pages", json::array() } });
}

// Whether the window has a page that the engine knows in another one.
bool Extensions::takesPage(const Window& window) const
{
    return std::any_of(window.tabs().begin(), window.tabs().end(), [&](const auto& tab) {
        const auto known = fReportedWindows.find(pageOf(*tab));
        return known != fReportedWindows.end() && known->second != window.id();
    });
}

void Extensions::windowClosed(Window& window)
{
    if (auto found = fSidebars.find(window.id()); found != fSidebars.end()) {
        if (found->second.view)
            g_object_unref(found->second.view);
        fSidebars.erase(found);
    }
    if (fPopup && fPopup->window == &window) {
        fPopup->window = nullptr;
        closePopup();
    }
    fActions.erase(window.id());
    fReportedActive.erase(window.id());
    // Its last tab went to another window (Merge All Windows): that one is told
    // first.
    const bool moved = std::any_of(fBrowser.windows().begin(), fBrowser.windows().end(), [&](const auto& other) {
        return other.get() != &window && !other->isTor() && std::any_of(other->tabs().begin(), other->tabs().end(), [&](const auto& tab) {
            const auto known = fReportedWindows.find(pageOf(*tab));
            return known != fReportedWindows.end() && known->second == window.id();
        });
    });
    if (fReady && moved) {
        fClosedWindows.push_back(window.id());
        syncTabsSoon();
    } else if (fReady)
        call({ { "op", "setWindowTabs" }, { "window", std::to_string(window.id()) }, { "pages", json::array() } });
    if (auto waiting = fWindowCloseCommands.extract(window.id()); !waiting.empty()) {
        for (const auto& identifier : waiting.mapped())
            call({ { "op", "respond" }, { "identifier", identifier }, { "status", "B_OK" } });
    }
}

// ---------------------------------------------------------------- sidebars

std::vector<Extensions::Sidebar> Extensions::sidebars() const
{
    std::vector<Sidebar> found;
    for (const auto& extension : fInstalled) {
        if (extension.loaded && !extension.sidebarURL.empty())
            found.push_back({ extension.identifier, extension.sidebarURL, extension.sidebarTitle.empty() ? extension.name : extension.sidebarTitle });
    }
    return found;
}

bool Extensions::sidebarAllowed(const Window& window) const
{
    return fReady && !window.isPrivate() && !window.isTor() && window.webApp().empty() && window.type() == "normal";
}

std::string Extensions::shownSidebar(const Window& window) const
{
    auto found = fSidebars.find(window.id());
    return found != fSidebars.end() && found->second.view ? found->second.extension : std::string();
}

std::pair<std::string, std::string> Extensions::sidebarPage(const Window& window, const std::string& extension, bool withTab) const
{
    std::pair<std::string, std::string> page;
    for (const auto& sidebar : sidebars()) {
        if (sidebar.extension == extension)
            page = { sidebar.url, sidebar.title };
    }
    auto state = fSidebars.find(window.id());
    if (state == fSidebars.end() || page.first.empty())
        return page;
    if (auto found = state->second.overrides.find(extension); found != state->second.overrides.end()) {
        if (!found->second.first.empty())
            page.first = found->second.first;
        if (!found->second.second.empty())
            page.second = found->second.second;
    }
    if (auto found = state->second.tabPanels.find(extension); withTab && found != state->second.tabPanels.end())
        page.first = found->second;
    return page;
}

void Extensions::sidebarEvent(Window& window, const std::string& extension, const char* event, const std::string& url)
{
    // sidePanel.onOpened / onClosed (#389), with the shown tab.
    Tab* tab = window.selected();
    json request = { { "op", "uiEvent" }, { "extension", extension }, { "event", event }, { "json", json { { "url", url } }.dump() } };
    if (tab && tab->view())
        request["page"] = std::to_string(pageIdentifier(tab->view()));
    call(request);
}

void Extensions::openSidebar(Window& window, const std::string& extension)
{
    const auto [url, title] = sidebarPage(window, extension);
    if (url.empty() || !window.delegate() || !sidebarAllowed(window))
        return;
    closeSidebar(window);
    WebKitWebView* view = makeOptionsView(extension, url);
    if (!view)
        return;
    // window.close() in the panel closes the sidebar.
    g_object_set_data(G_OBJECT(view), "summit-sidebar-window", GSIZE_TO_POINTER(static_cast<gsize>(window.id())));
    g_signal_connect(view, "close", G_CALLBACK(+[](WebKitWebView* view, gpointer) {
        g_idle_add_once([](gpointer data) {
            auto* view = static_cast<WebKitWebView*>(data);
            const auto id = static_cast<uint64_t>(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(view), "summit-sidebar-window")));
            if (sInstance) {
                auto found = sInstance->fSidebars.find(id);
                for (auto& window : sInstance->fBrowser.windows()) {
                    if (found != sInstance->fSidebars.end() && found->second.view == view && window->id() == id)
                        sInstance->closeSidebar(*window);
                }
            }
            g_object_unref(view);
        }, g_object_ref(view));
    }), nullptr);
    // Links that open new windows open tabs in the sidebar's window.
    g_signal_connect(view, "decide-policy", G_CALLBACK(+[](WebKitWebView* view, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, gpointer) -> gboolean {
        if (type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION || !sInstance)
            return FALSE;
        const auto id = static_cast<uint64_t>(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(view), "summit-sidebar-window")));
        auto* action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
        const char* uri = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
        for (auto& window : sInstance->fBrowser.windows()) {
            if (window->id() == id && uri && *uri)
                window->newTab(uri, true);
        }
        webkit_policy_decision_ignore(decision);
        return TRUE;
    }), nullptr);
    auto& state = fSidebars[window.id()];
    state.extension = extension;
    state.view = view;
    state.restore.clear();
    window.delegate()->sidebarChanged(view, title);
    sidebarEvent(window, extension, "sidePanel.opened", url);
    fBrowser.saveSoon(); // the session records it
}

void Extensions::toggleSidebar(Window& window, const std::string& extension)
{
    if (shownSidebar(window) == extension)
        closeSidebar(window);
    else
        openSidebar(window, extension);
}

void Extensions::closeSidebar(Window& window)
{
    auto found = fSidebars.find(window.id());
    if (found == fSidebars.end() || !found->second.view)
        return;
    auto* view = std::exchange(found->second.view, nullptr);
    const auto extension = std::exchange(found->second.extension, std::string());
    const auto url = sidebarPage(window, extension).first;
    if (window.delegate())
        window.delegate()->sidebarChanged(nullptr, { });
    g_object_unref(view);
    sidebarEvent(window, extension, "sidePanel.closed", url);
    fBrowser.saveSoon();
}

std::string Extensions::sessionSidebar(const Window& window) const
{
    auto found = fSidebars.find(window.id());
    if (found == fSidebars.end())
        return { };
    return found->second.view ? found->second.extension : found->second.restore;
}

void Extensions::restoreSidebar(Window& window, const std::string& extension)
{
    if (extension.empty() || window.isPrivate() || window.isTor())
        return;
    fSidebars[window.id()].restore = extension;
    restoreSidebars();
}

void Extensions::restoreSidebars()
{
    if (!fReady)
        return;
    const auto all = sidebars();
    for (auto& window : fBrowser.windows()) {
        auto found = fSidebars.find(window->id());
        if (found == fSidebars.end() || found->second.restore.empty() || found->second.view)
            continue;
        const auto extension = found->second.restore;
        if (std::any_of(all.begin(), all.end(), [&](const Sidebar& sidebar) { return sidebar.extension == extension; }))
            openSidebar(*window, extension);
    }
}

// An extension that went (turned off, removed) takes its sidebars along.
void Extensions::pruneSidebars()
{
    for (auto& window : fBrowser.windows()) {
        const auto shown = shownSidebar(*window);
        if (shown.empty())
            continue;
        const auto all = sidebars();
        if (std::none_of(all.begin(), all.end(), [&](const Sidebar& sidebar) { return sidebar.extension == shown; }))
            closeSidebar(*window);
    }
}

WebKitWebView* Extensions::makeOptionsView(const std::string& extension, const std::string& url)
{
    if (extension.empty() || !fReady) return nullptr;
    auto reply = call({ { "op", "pageFor" }, { "url", url }, { "purpose", "tab" } });
    if (reply.value("extension", std::string()) != extension) {
        preparePage({ });
        return nullptr;
    }
    auto* view = fBrowser.makeView(false);
    webkit_web_view_load_uri(view, url.c_str());
    return view;
}

bool Extensions::preparePage(const std::string& url, bool popup, uint64_t openerCommand, bool privateTab)
{
    if (!fReady)
        return false;
    auto reply = call({ { "op", "pageFor" }, { "url", url }, { "purpose", popup ? "popup" : "tab" }, { "private", privateTab }, { "windowCommand", std::to_string(openerCommand) } });
    return !OptionString(reply, "extension").empty();
}

// ---------------------------------------------------------------- the stores

// After a page loaded: on an extension's page in the Chrome Web Store or on
// Firefox Add-ons, the card air/OS's Summit shows (Install, or Manage once
// installed); elsewhere none.
void Extensions::updateStoreOffer(Tab& tab)
{
    if (!fReady || tab.isPrivate() || !tab.view())
        return;
    // Not over Summit's own page in the store's place: a warning (its
    // certificate), or that it could not be loaded.
    if (tab.fErrorPage || (!tab.fSafetyToken.empty() && tab.fSafetyURL == tab.url()))
        return;
    auto evaluate = [&](const std::string& script) {
        webkit_web_view_evaluate_javascript(tab.view(), script.c_str(), script.size(), HeldWorld("summit-store-offer"), nullptr, nullptr, nullptr, nullptr);
    };
    auto item = summit::ParseExtensionStoreURL(tab.url());
    if (!item || tab.fStoreOfferDismissed == tab.url()) {
        if (tab.fStoreOfferShown)
            evaluate(summit::StoreOfferScript(nullptr));
        tab.fStoreOfferShown = false;
        return;
    }
    std::string name = summit::StoreItemNameFromTitle(tab.title());
    std::string identity = item->identifier;
    if (item->store == summit::ExtensionStoreItem::Store::Firefox) {
        // Firefox Add-ons names an add-on by a slug; its ID comes from Mozilla's API.
        auto slug = identity;
        if (!fFirefoxItems.count(slug)) {
            fFirefoxItems[slug] = std::nullopt;
            std::weak_ptr<bool> alive = fAlive;
            std::string url = tab.url();
            std::thread([this, alive, slug, url, item = *item] {
                std::string identifier, itemName, error;
                bool extension = true;
                json resolved = summit::ResolveFirefoxStoreItem(item, identifier, itemName, extension, error)
                    ? json { { "identifier", identifier }, { "name", itemName }, { "extension", extension } }
                    : json { { "error", error } };
                OnMainLoop([this, alive, slug, url, resolved] {
                    if (alive.expired())
                        return;
                    if (resolved.contains("error"))
                        g_warning("Summit: Firefox Add-ons item %s: %s", log::Plain(slug), log::Private(resolved.dump()));
                    fFirefoxItems[slug] = resolved;
                    for (auto& window : fBrowser.windows()) {
                        for (auto& tab : window->tabs()) {
                            if (tab->url() == url)
                                updateStoreOffer(*tab);
                        }
                    }
                });
            }).detach();
        }
        auto& resolved = fFirefoxItems[slug];
        if (resolved && !resolved->contains("error")) {
            if (!resolved->value("extension", true))
                return;
            identity = resolved->value("identifier", "");
            if (auto resolvedName = resolved->value("name", ""); !resolvedName.empty())
                name = resolvedName;
        } else {
            // Until (or unless) Mozilla's API answers, the page's title tells an
            // extension from a theme, so the dialog comes up with the page; not
            // when an installed extension has the same name (the API will tell).
            bool installedName = std::any_of(fInstalled.begin(), fInstalled.end(),
                [&](auto& extension) { return !name.empty() && extension.name == name; });
            if (!summit::StoreTitleShowsExtension(tab.title()) || (installedName && !resolved))
                return;
            identity.clear();
        }
    }
    auto* installed = identity.empty() ? nullptr : findInstalled(identity);
    summit::StoreOffer offer;
    offer.item = item->identifier;
    offer.store = item->store == summit::ExtensionStoreItem::Store::Firefox ? summit::kFirefoxStoreName : summit::kChromeStoreName;
    offer.name = name.empty() && installed ? installed->name : name;
    offer.installed = installed;
    offer.disabled = installed && !installed->entry.enabled;
    offer.token = fStoreOfferToken;
    evaluate(summit::StoreOfferScript(&offer));
    tab.fStoreOfferShown = true;
}

bool Extensions::storeOfferChosen(Tab& tab, const std::string& url)
{
    if (url.rfind(std::string(summit::kStoreOfferScheme) + ":", 0) != 0)
        return false;
    auto choice = summit::ParseStoreOfferLink(url);
    if (!choice)
        return true;
    if (choice->token != fStoreOfferToken || !tab.fStoreOfferShown) {
        g_warning("Summit: store card link ignored");
        return true;
    }
    if (choice->action == "dismiss") {
        tab.fStoreOfferDismissed = tab.url();
        updateStoreOffer(tab);
    } else if (choice->action == "install")
        installFromStore(tab.url(), &tab.window());
    else if (auto* delegate = tab.window().delegate())
        delegate->showExtensions();
    return true;
}

// ---------------------------------------------------------------- history and bookmarks

void Extensions::historyVisited(const std::string& url)
{
    if (!fReady)
        return;
    for (auto& page : fBrowser.profile().history) {
        if (page.url == url) {
            call({ { "op", "historyChanged" }, { "event", "visited" }, { "json", summit::HistoryItemJSON(page).dump() } });
            return;
        }
    }
}

json Extensions::bookmarkEventsJson()
{
    json events = json::array();
    for (auto& event : fBookmarkReporter->reporter.Changes(fBrowser.profile().bookmarks))
        events.push_back({ { "event", event.kind }, { "id", std::to_string(event.id) }, { "json", event.info.dump() } });
    return events;
}

void Extensions::bookmarksChanged()
{
    if (fReady)
        forwardBookmarkEvents(bookmarkEventsJson());
}

void Extensions::forwardBookmarkEvents(const json& events)
{
    for (auto& event : events) {
        call({ { "op", "bookmarksChanged" }, { "event", event.value("event", "") }, { "id", event.value("id", "") },
            { "json", event.value("json", "") } });
    }
}

// ---------------------------------------------------------------- actions and popups

const std::vector<Extensions::Action>& Extensions::actions(const Window& window) const
{
    static const std::vector<Action> none;
    auto it = fActions.find(window.id());
    return it != fActions.end() ? it->second : none;
}

void Extensions::refreshActions()
{
    for (auto& window : fBrowser.windows())
        refreshActions(*window);
}

void Extensions::refreshActions(Window& window)
{
    if (!fReady)
        return;
    uint64_t id = window.id();
    call({ { "op", "actions" }, { "window", std::to_string(id) } }, [this, id](const json& reply) {
        Window* window = windowById(id);
        if (!window)
            return;
        std::vector<Action> list;
        for (auto& item : Messages(reply, "action")) {
            Action action;
            action.extension = Text(item, "extension_identifier");
            action.area = Bool(item, "page_action") ? "navbar" : fBrowser.profile().ExtensionActionArea(action.extension);
            action.name = Text(item, "name");
            action.title = Text(item, "title");
            if (action.title.empty())
                action.title = action.name;
            action.badge = Text(item, "badge");
            action.loadIdentifier = Unsigned(item, "load_identifier");
            action.page = Unsigned(item, "page_identifier");
            action.enabled = Bool(item, "enabled", true);
            action.hasPopup = Bool(item, "has_popup");
            action.badgeBackground = static_cast<uint32_t>(Integer(item, "badge_background_rgba"));
            action.badgeText = static_cast<uint32_t>(Integer(item, "badge_text_rgba"));
            action.icon16 = Base64(Text(item, "icon_bgra"));
            action.icon32 = Base64(Text(item, "icon_bgra_32"));
            if (action.icon16.size() != 16 * 16 * 4)
                action.icon16.clear();
            if (action.icon32.size() != 32 * 32 * 4)
                action.icon32.clear();
            list.push_back(std::move(action));
        }
        fActions[id] = std::move(list);
        if (window->delegate())
            window->delegate()->extensionActionsChanged();
    });
}

void Extensions::activate(const Action& action, Window& window)
{
    if (!fReady)
        return;
    uint64_t page = window.selected() ? pageOf(*window.selected()) : 0;
    call({ { "op", "activateAction" }, { "extension", action.extension }, { "window", std::to_string(window.id()) },
        { "load", std::to_string(action.loadIdentifier) }, { "page", std::to_string(page) } }, [](const json& reply) {
        if (Error(reply))
            g_warning("Summit: action not activated: %s", log::Private(Describe(reply)));
    });
}

void Extensions::performCommand(const std::string& extension, const std::string& command, Window& window)
{
    if (fReady)
        call({ { "op", "performCommand" }, { "extension", extension }, { "command", command }, { "window", std::to_string(window.id()) } });
}

// An action's popup (ExtensionActionPopupWPE.h): the engine asks for it, the
// browser makes its page and shows it over the window.
bool Extensions::popupPreparingRules()
{
    if (!fPopup)
        return false;
    const auto reply = call({ { "op", "rulesInForce" }, { "extension", fPopup->extension } });
    return summit::ShowPreparingRules(reply.value("rulesCompiling", false), reply.value("rulesChanging", false), reply.contains("rulesFailed"));
}

void Extensions::showPopup(const json& fields)
{
    closePopup();
    auto extension = Text(fields, "extension_identifier");
    auto url = Text(fields, "url");
    Tab* tab = tabForPage(Unsigned(fields, "page_identifier"));
    Window* window = tab ? &tab->window() : currentWindow();
    if (!window || !window->delegate() || url.empty())
        return;
    auto context = Text(fields, "context_identifier");
    bool privateSplit = Bool(fields, "private_split");
    if ((privateSplit && (!tab || !tab->isPrivate())) || !preparePage(url, true, 0, privateSplit))
        return;
    WebKitWebView* view = fBrowser.makeView(privateSplit);
    auto attached = call({ { "op", "attachPopup" }, { "extension", extension }, { "context", context }, { "page", std::to_string(pageIdentifier(view)) } });
    if (attached.contains("error")) {
        g_warning("Summit: popup of %s: %s", log::Plain(extension), log::Private(attached.dump()));
        webkit_web_view_try_close(view);
        g_object_unref(view);
        return;
    }
    // Escape closes the popup, unless its page uses the key or an input method does.
    static const WorldScript escape { "SummitPopup", "summitPopup", R"(addEventListener('keydown', event => {
            if (event.key !== 'Escape' || event.isComposing || event.keyCode === 229 || !event.isTrusted
                || event.ctrlKey || event.altKey || event.metaKey || event.shiftKey)
                return;
            setTimeout(() => { // when the page has had it
                if (!event.defaultPrevented)
                    webkit.messageHandlers.summitPopup.postMessage('escape');
            }, 0);
        }, true);
        // The page can be measured, though its pictures may take longer.
        if (top === self)
            addEventListener('DOMContentLoaded', () => webkit.messageHandlers.summitPopup.postMessage('ready'), { once: true });)", nullptr, true, +[](WebKitUserContentManager* manager, const std::string& text) {
            if (text == "ready") {
                if (sInstance && sInstance->fPopup && webkit_web_view_get_user_content_manager(sInstance->fPopup->view) == manager)
                    sInstance->followPopup();
                return;
            }
            // Not from inside the message of the page that goes with it.
            g_idle_add_once([](gpointer manager) {
                if (sInstance && sInstance->fPopup && webkit_web_view_get_user_content_manager(sInstance->fPopup->view) == manager)
                    sInstance->closePopup();
            }, manager);
        } };
    SetWorldScript(view, escape, true);
    // window.close() in the popup, as extensions do after an action.
    g_signal_connect(view, "close", G_CALLBACK(+[](WebKitWebView* view, Extensions* self) {
        g_idle_add_once([](gpointer data) {
            if (sInstance && sInstance->fPopup && sInstance->fPopup->view == data)
                sInstance->closePopup();
        }, view);
    }), this);
    // Links that open new windows open tabs in the popup's window.
    g_signal_connect(view, "decide-policy", G_CALLBACK(+[](WebKitWebView*, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, Extensions* self) -> gboolean {
        if (type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION || !self->fPopup || !self->fPopup->window)
            return FALSE;
        auto* action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
        const char* uri = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
        if (uri && *uri)
            self->fPopup->window->newTab(uri, true);
        webkit_policy_decision_ignore(decision);
        return TRUE;
    }), this);
    // The popup takes its page's size, as in other browsers (at most 800 by
    // 600): measured when it has loaded, and again as scripts fill or change it.
    g_signal_connect(view, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event, Extensions* self) {
        if (event == WEBKIT_LOAD_FINISHED)
            self->followPopup();
    }), this);
    webkit_web_view_load_uri(view, url.c_str());
    fPopup = std::make_unique<Popup>(Popup { extension, context, Text(fields, "title"), view, window });
    window->delegate()->showExtensionPopup(*fPopup);
}

// Answers when the page asks for another size than the last one, however late.
void Extensions::followPopup()
{
    if (!fPopup)
        return;
    GVariantBuilder arguments;
    g_variant_builder_init(&arguments, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&arguments, "{sv}", "last", g_variant_new_string(fPopup->asked.c_str()));
    webkit_web_view_call_async_javascript_function(fPopup->view, extensionpopup::kFollowSize.c_str(), -1, g_variant_builder_end(&arguments),
        nullptr, nullptr, nullptr, [](GObject* object, GAsyncResult* result, gpointer question) {
            auto* view = WEBKIT_WEB_VIEW(object);
            g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(view, result, nullptr);
            if (!value || !jsc_value_is_string(value) || !sInstance || !sInstance->fPopup || sInstance->fPopup->view != view
                || sInstance->fPopup->question != GPOINTER_TO_UINT(question))
                return;
            g_autofree char* text = jsc_value_to_string(value);
            const json size = json::parse(text, nullptr, false);
            if (!size.is_array() || size.size() != 5
                || !std::all_of(size.begin(), size.end(), [](const auto& each) { return each.is_number_integer() && each >= 0 && each < 1000000; }))
                return;
            auto& popup = *sInstance->fPopup;
            popup.asked = text;
            const auto next = popup.fit.next(size[0].get<int>(), size[1].get<int>(), size[2].get<int>(), size[3].get<int>(), size[4].get<int>(),
                g_get_monotonic_time() / 1000);
            if (popup.window && popup.window->delegate())
                popup.window->delegate()->resizeExtensionPopup(popup, next.width, next.height);
            sInstance->followPopup();
        }, GUINT_TO_POINTER(++fPopup->question));
}

void Extensions::closePopup()
{
    if (!fPopup)
        return;
    call({ { "op", "popupClosed" }, { "extension", fPopup->extension }, { "context", fPopup->context },
        { "page", std::to_string(pageIdentifier(fPopup->view)) } });
    destroyPopup();
}

void Extensions::destroyPopup()
{
    auto popup = std::move(fPopup);
    if (!popup)
        return;
    if (popup->window && popup->window->delegate())
        popup->window->delegate()->closeExtensionPopup(*popup);
    g_signal_handlers_disconnect_by_data(popup->view, this);
    webkit_web_view_try_close(popup->view);
    g_object_unref(popup->view);
}

// ---------------------------------------------------------------- context menus

namespace {

std::vector<Extensions::MenuItem> ParseMenuItems(const json& list)
{
    std::vector<Extensions::MenuItem> items;
    if (!list.is_array())
        return items;
    for (auto& value : list) {
        if (!value.is_object())
            continue;
        Extensions::MenuItem item;
        item.title = OptionString(value, "title");
        item.separator = value.value("separator", false);
        item.enabled = value.value("enabled", true);
        item.checkable = value.value("checkable", false);
        item.checked = value.value("checked", false);
        if (auto it = value.find("token"); it != value.end() && it->is_number())
            item.token = it->get<uint64_t>();
        if (auto it = value.find("items"); it != value.end())
            item.items = ParseMenuItems(*it);
        items.push_back(std::move(item));
    }
    return items;
}

} // namespace

std::vector<Extensions::ExtensionMenu> Extensions::contextMenuItems()
{
    std::vector<ExtensionMenu> menus;
    if (!fReady)
        return menus;
    auto reply = call({ { "op", "contextMenuItems" } });
    if (auto it = reply.find("menus"); it != reply.end() && it->is_array()) {
        for (auto& value : *it) {
            if (value.is_object())
                menus.push_back({ OptionString(value, "name"), ParseMenuItems(value.value("items", json::array())) });
        }
    }
    return menus;
}

void Extensions::performContextMenuItem(uint64_t token)
{
    if (fReady && token)
        call({ { "op", "performContextMenuItem" }, { "token", token } });
}

void Extensions::contextMenuClosed()
{
    if (fReady)
        call({ { "op", "contextMenuClosed" } });
}

// ---------------------------------------------------------------- chrome.idle

// Input in Summit's windows: chrome.idle's "active", reported at most every
// 5 s (the shortest interval an extension can ask about is 15 s).
void Extensions::noteUserActivity()
{
    if (!fReady)
        return;
    int64_t now = g_get_monotonic_time() / 1000;
    if (now - fLastActivityReport < 5000)
        return;
    fLastActivityReport = now;
    call({ { "op", "userActivity" } });
}

void Extensions::setScreenLocked(bool locked)
{
    if (!fReady)
        return;
    fLastActivityReport = 0;
    call({ { "op", "userActivity" }, { "locked", locked } });
}

// The desktop's screen lock: GNOME's and KDE's screen savers say when it
// starts and ends (ActiveChanged).
void Extensions::watchScreenLock()
{
    if (!fBus)
        return;
    for (const char* interface : { "org.freedesktop.ScreenSaver", "org.gnome.ScreenSaver" }) {
        fBusSignals.push_back(g_dbus_connection_signal_subscribe(fBus, nullptr, interface, "ActiveChanged", nullptr, nullptr,
            G_DBUS_SIGNAL_FLAGS_NONE, [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, gpointer self) {
                if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(b)")))
                    return;
                gboolean active = FALSE;
                g_variant_get(parameters, "(b)", &active);
                static_cast<Extensions*>(self)->setScreenLocked(active);
            }, this, nullptr));
    }
}

// ---------------------------------------------------------------- notifications

// Extensions' chrome.notifications as desktop notifications
// (org.freedesktop.Notifications, which GNOME Shell and Plasma serve): a
// click on one, or on one of its buttons, is the extension's
// notifications.onClicked or onButtonClicked.
void Extensions::checkBlocklist()
{
    const int64_t now = static_cast<int64_t>(time(nullptr));
    if (fBlocklistFetching || fInstalled.empty() || summit::ScheduledConnectionsWait() || !summit::ExtensionBlocklistDue(fRoot, now)
        || !summit::OwnConnectionAllowed("extension-blocklist"))
        return;
    fBlocklistFetching = true;
    std::thread([root = fRoot, cancelled = fStoreCancelled] {
        std::string text, error;
        bool saved = summit::FetchExtensionBlocklist(root, *cancelled, text, error)
            && summit::SaveExtensionBlocklist(root, text, error);
        auto* result = new std::string(saved ? std::string() : error);
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::string> error(static_cast<std::string*>(data));
            if (!sInstance)
                return;
            sInstance->fBlocklistFetching = false;
            if (!error->empty()) {
                g_message("Summit: list of malicious extensions not fetched: %s", log::Plain(error->c_str()));
                return;
            }
            sInstance->enforceBlocks();
        }, result);
    }).detach();
}

// Extension updates (#481), as air/OS's ExtensionUpdater: the extensions from
// the Chrome Web Store and Firefox Add-ons look for a newer version (the
// store's answer and download: core/ExtensionUpdateCheck, on a thread), which
// is checked as a store installation is and loaded in place of the running
// version (purpose extensionUpdate keeps its storage and grants). A version
// that asks for more access waits for approval before the event or install.
void Extensions::answerUpdate(const std::string& identifier, const char* status, const std::string& version)
{
    auto answers = fUpdateAnswers.extract(identifier);
    if (answers.empty())
        return;
    json result = { { "status", status } };
    if (!version.empty())
        result["version"] = version;
    for (auto& respond : answers.mapped())
        respond("B_OK", result.dump(), { });
}

void Extensions::updateRound(bool manual, const std::string& only)
{
    // Not in Safe Mode until extensions are turned back on (#628).
    if (!fReady || !fCatalog || fUpdating || !fUpdateQueue.empty() || fSafeModeOff || (!manual && summit::ScheduledConnectionsWait()))
        return;
    const int64_t now = static_cast<int64_t>(time(nullptr));
    std::vector<summit::ExtensionUpdateCheck> checks;
    // Summit's own connections (#625): the stores are asked only with the
    // user's switch on.
    const bool storesAllowed = summit::OwnConnectionAllowed("extension-updates");
    for (auto& extension : fInstalled) {
        if (!storesAllowed)
            break;
        const auto& entry = extension.entry;
        if (!extension.loaded || !entry.enabled || entry.source.empty() || waitingUpdate(extension.identifier)
            || (!only.empty() && extension.identifier != only))
            continue;
        if (!manual && (!entry.autoUpdate || !summit::UpdateCheckDue(entry.checked, now)))
            continue;
        summit::ExtensionUpdateCheck check;
        check.identifier = entry.identifier;
        check.source = entry.source;
        check.version = entry.version;
        checks.push_back(std::move(check));
    }
    if (checks.empty()) {
        if (!only.empty())
            answerUpdate(only, "no_update");
        if (manual && only.empty())
            setStatus(storesAllowed ? "No extension comes from the Chrome Web Store or Firefox Add-ons."
                                    : summit::OwnConnectionOffText("extension-updates"));
        return;
    }
    fUpdating = true;
    if (manual && only.empty())
        setStatus("Looking for updates…");
    std::weak_ptr<bool> alive = fAlive;
    auto* catalog = fCatalog.get();
    auto temporary = fTemporary / "updates";
    auto cancelled = fStoreCancelled;
    auto results = std::make_shared<std::vector<summit::ExtensionUpdateCheck>>(std::move(checks));
    std::thread([this, alive, catalog, temporary, cancelled, results, manual, only] {
        std::error_code ignored;
        fs::create_directories(temporary, ignored);
        for (auto& check : *results) {
            if (*cancelled)
                break;
            summit::CheckExtensionStoreUpdate(check, *catalog, temporary, *cancelled);
        }
        OnMainLoop([this, alive, results, manual, only] {
            if (alive.expired())
                return;
            fUpdating = false;
            const int64_t now = static_cast<int64_t>(time(nullptr));
            int failed = 0;
            for (auto& check : *results) {
                std::string error;
                fCatalog->Modify(check.identifier, [&](summit::InstalledExtension& record) { record.checked = now; }, error);
                auto* extension = findInstalled(check.identifier);
                if (!extension)
                    continue;
                extension->entry.checked = now;
                const std::string name = extension->name.empty() ? extension->identifier : extension->name;
                if (check.verdict == "malware")
                    notifyDesktop("Extension marked as malware", "The Chrome Web Store marks " + name + " as malware. Remove it.");
                else if (check.verdict == "disabled")
                    notifyDesktop("Extension disabled by Mozilla", "Mozilla has disabled " + name + " on Firefox Add-ons. Remove it unless you are sure it is safe.");
                if (!check.error.empty()) {
                    failed++;
                    g_message("Summit extension %s: update check failed: %s", log::Plain(check.identifier), log::Plain(check.error));
                }
                if (check.package)
                    fUpdateQueue.push_back({ check.identifier, name, check.newVersion, std::shared_ptr<summit::StagedExtensionPackage>(std::move(check.package)), { } });
                else
                    answerUpdate(check.identifier, "no_update");
            }
            if (fUpdateQueue.empty() && manual && only.empty())
                setStatus(failed ? "Some extensions could not be checked for updates." : "All extensions are up to date.");
            installNextUpdate();
        });
    }).detach();
}

void Extensions::installNextUpdate()
{
    if (fUpdateQueue.empty())
        return;
    auto found = fUpdateQueue.front();
    auto finish = [this, found](const std::string& failure) {
        if (!fUpdateQueue.empty())
            fUpdateQueue.erase(fUpdateQueue.begin());
        if (!failure.empty()) {
            g_warning("Summit extension %s: update to %s not installed: %s", log::Plain(found.identifier), log::Plain(found.version), log::Plain(failure));
            setStatus(found.name + " " + found.version + " was not installed: " + failure);
            answerUpdate(found.identifier, "no_update");
        }
        installNextUpdate();
    };
    auto* extension = findInstalled(found.identifier);
    if (!extension || !extension->loaded) {
        finish("the extension is not running");
        return;
    }
    const auto path = found.staged->Path().string();
    const auto package = found.staged->Path().parent_path().filename().string();
    call({ { "op", "prepare" }, { "path", path } }, [this, found, finish, path, package](const json& reply) {
        auto discard = [&] { call({ { "op", "discard" }, { "token", Text(reply, "token") } }); };
        auto* extension = findInstalled(found.identifier);
        if (Error(reply) || !extension || !extension->loaded || !extension->entry.enabled) {
            discard();
            finish(Error(reply) ? Describe(reply) : "the extension is no longer running");
            return;
        }
        const auto entry = extension->entry;
        json manifest = json::parse(Text(reply, "manifest_json"), nullptr, false);
        if (!manifest.is_object())
            manifest = json::object();
        const auto identity = summit::ExtensionIdentity(manifest, "summit-" + package, Text(reply, "verified_crx_id"));
        if (identity != found.identifier) {
            discard();
            finish("the package is for another extension");
            return;
        }
        // The store's signature, as for an installation from the store (#443).
        summit::ExtensionPackageFacts facts;
        facts.store = entry.source;
        facts.identity = identity;
        facts.verifiedCRX = Text(reply, "verified_crx_id");
        std::string header;
        if (!facts.verifiedCRX.empty()) {
            std::ifstream crx(path, std::ios::binary);
            header.assign(12 + 1024 * 1024, '\0');
            crx.read(header.data(), static_cast<std::streamsize>(header.size()));
            header.resize(static_cast<size_t>(crx.gcount()));
        }
        facts.crxHeader = header;
        facts.xpiSignature = Text(reply, "xpi_signature");
        facts.xpiSigner = Text(reply, "xpi_signer");
        facts.xpiError = Text(reply, "xpi_signature_error");
        facts.storeSignatureRequired = true;
        if (auto problem = summit::ExtensionPackageProblem(facts); !problem.empty()) {
            discard();
            finish(problem);
            return;
        }
        const auto version = Text(reply, "version");
        const auto token = Text(reply, "token");
        const auto fingerprint = Text(reply, "fingerprint");
        if (token.empty() || fingerprint.size() != 64 || version.empty()) {
            discard();
            finish("the prepared package is incomplete");
            return;
        }
        if (summit::CompareExtensionVersions(version, entry.version) <= 0) {
            discard();
            finish("it is not newer than version " + entry.version);
            return;
        }
        auto permissions = Strings(reply, "permission");
        std::vector<std::string> origins;
        for (auto& origin : Strings(reply, "origin")) {
            if (origin.rfind("file:", 0) != 0 || entry.allowFileURLs)
                origins.push_back(origin);
        }
        const auto area = summit::ExtensionDefaultActionArea(manifest);
        const auto startupURL = summit::ExtensionStartupURL(manifest);
        if (auto beyond = summit::ExtensionAccessBeyond(entry, permissions, origins, extension->startupURL, startupURL);
            !beyond.empty() && found.approvedFingerprint != fingerprint) {
            // It waits in the Extensions list for the person's Update (#481).
            discard();
            std::string list;
            for (auto& item : beyond)
                list += (list.empty() ? "" : ", ") + item;
            std::erase_if(fWaitingUpdates, [&](auto& waiting) { return waiting.identifier == found.identifier; });
            fWaitingUpdates.push_back({ found.identifier, found.name, version, beyond, found.staged, fingerprint });
            notifyDesktop("Extension update needs approval", found.name + " " + version + " asks for more access (" + list
                + "). Open Extensions and choose Update to install it.");
            setStatus(found.name + " " + version + " asks for more access: " + list + ". Choose Update to install it.");
            answerUpdate(found.identifier, "update_available", version);
            if (!fUpdateQueue.empty())
                fUpdateQueue.erase(fUpdateQueue.begin());
            notifyChanged();
            installNextUpdate();
            return;
        }
        answerUpdate(found.identifier, "update_available", version);
        // Let this extension's current background page save state before
        // unloading it, for the same three seconds as on air/OS.
        call({ { "op", "extensionsChanged" }, { "event", "update_available" }, { "extension", found.identifier },
            { "json", json { { "version", version } }.dump() } });
        const auto name = Text(reply, "name");
        const auto source = summit::ExtensionUpdateSource(manifest, identity, Text(reply, "verified_crx_id"));
        auto apply = [=, this](const json& access) {
            // Re-read the current grants and settings after the event.
            // Never re-enable an extension removed, replaced or turned off
            // in the meantime.
            const auto* current = findInstalled(found.identifier);
            if (Error(access) || !current || !current->loaded || !current->entry.enabled
                || current->entry.package != entry.package || current->entry.allowFileURLs != entry.allowFileURLs) {
                call({ { "op", "discard" }, { "token", token } });
                finish("the installation or its access changed");
                return;
            }
            const auto grants = summit::ExtensionGrantsForUpdate(current->entry, permissions, origins,
                summit::ExtensionGrantedSites(Text(access, "json")));
            call({ { "op", "unload" }, { "extension", found.identifier } }, [=, this, entry = current->entry](const json&) {
                if (auto* extension = findInstalled(found.identifier))
                    extension->loaded = false;
                json load = { { "op", "load" }, { "token", token }, { "purpose", "extensionUpdate" }, { "uniqueIdentifier", found.identifier },
                    { "expectedFingerprint", fingerprint }, { "permissions", grants.permissions }, { "origins", grants.origins },
                    { "installation", package }, { "order", std::to_string(entry.installationOrder) },
                    { "allowFileURLs", entry.allowFileURLs }, { "allowPrivateBrowsing", entry.allowPrivateBrowsing } };
                call(load, [=, this](const json& loaded) {
                    if (Error(loaded)) {
                        // The installed version runs again.
                        loadInstalled(found.identifier, [] { });
                        finish("it did not start (" + Describe(loaded) + ")");
                        return;
                    }
                    auto record = entry;
                    record.name = name.empty() ? entry.name : name;
                    record.version = version;
                    record.fingerprint = fingerprint;
                    record.source = source.empty() ? entry.source : source;
                    record.updateURL.clear();
                    record.permissions = permissions;
                    record.origins = origins;
                    record.updated = record.checked = static_cast<int64_t>(time(nullptr));
                    std::string error;
                    if (fCatalog->Replace(*found.staged, record, error)) {
                        std::string ignored;
                        fCatalog->RemovePackage(entry.package, ignored);
                    } else {
                        g_warning("Summit extension %s: %s runs until Summit quits, but the update could not be saved: %s",
                            log::Plain(found.identifier), log::Plain(version), log::Plain(error));
                    }
                    reloadCatalog();
                    forgetSiteAccess(found.identifier);
                    if (auto* extension = findInstalled(found.identifier)) {
                        extension->loaded = true;
                        extension->error.clear();
                        extension->setBaseURL(Text(loaded, "base_url"));
                        extension->sidebarURL = Text(loaded, "sidebar_url");
                        extension->sidebarTitle = Text(loaded, "sidebar_title");
                        extension->startupURL = startupURL;
                        rememberActionArea(found.identifier, area);
                        reportExtensionChange("installed", *extension);
                        if (summit::MayHaveBlockingRules(permissions))
                            expectRules(found.identifier);
                    }
                    setStatus(found.name + " was updated to version " + version);
                    // Asking also saves what the update was granted.
                    changeSiteAccess(found.identifier, json::object());
                    notifyChanged();
                    syncTabs();
                    refreshActions();
                    finish({ });
                });
            });
        };
        auto afterNotice = [this, alive = std::weak_ptr<bool>(fAlive), identifier = found.identifier, apply] {
            if (!alive.expired())
                call({ { "op", "setHostAccess" }, { "extension", identifier }, { "changes", "{}" } }, apply);
        };
        g_timeout_add_full(G_PRIORITY_DEFAULT, 3000, [](gpointer data) -> gboolean {
            (*static_cast<std::function<void()>*>(data))();
            return G_SOURCE_REMOVE;
        }, new std::function<void()>(std::move(afterNotice)), [](gpointer data) { delete static_cast<std::function<void()>*>(data); });
    });
}

const Extensions::WaitingUpdate* Extensions::waitingUpdate(const std::string& identifier) const
{
    auto it = std::find_if(fWaitingUpdates.begin(), fWaitingUpdates.end(), [&](auto& waiting) { return waiting.identifier == identifier; });
    return it != fWaitingUpdates.end() ? &*it : nullptr;
}

// The person chose Update for a version that asks for more access: it
// installs as any update (checked again), its new access approved.
void Extensions::approveUpdate(const std::string& identifier)
{
    auto it = std::find_if(fWaitingUpdates.begin(), fWaitingUpdates.end(), [&](auto& waiting) { return waiting.identifier == identifier; });
    if (it == fWaitingUpdates.end())
        return;
    FoundUpdate found { it->identifier, it->name, it->version, it->staged, it->fingerprint };
    fWaitingUpdates.erase(it);
    bool idle = fUpdateQueue.empty() && !fUpdating;
    fUpdateQueue.push_back(std::move(found));
    setStatus("Updating " + fUpdateQueue.back().name + "…");
    notifyChanged();
    // Else the update round or the update being installed goes on to it.
    if (idle)
        installNextUpdate();
}

// ---------------------------------------------------------------- site access (#446)

std::string Extensions::SiteAccess::mode() const
{
    std::vector<std::string> patterns;
    for (auto& [origin, expires] : granted)
        patterns.push_back(origin);
    return summit::ExtensionSiteAccessMode(requested, patterns);
}

const Extensions::SiteAccess* Extensions::siteAccess(const std::string& identifier)
{
    if (auto it = fSiteAccess.find(identifier); it != fSiteAccess.end())
        return &it->second;
    auto* extension = findInstalled(identifier);
    if (fReady && extension && extension->loaded && !fSiteAccessAsked[identifier])
        changeSiteAccess(identifier, json::object());
    return nullptr;
}

void Extensions::forgetSiteAccess(const std::string& identifier)
{
    fSiteAccess.erase(identifier);
    fSiteAccessAsked.erase(identifier);
}

// BWebKitContext::SetExtensionHostAccess's request: changes, or {} to ask.
void Extensions::changeSiteAccess(const std::string& identifier, const json& changes, const std::string& note)
{
    if (!fReady || !changes.is_object())
        return;
    fSiteAccessAsked[identifier] = true;
    call({ { "op", "setHostAccess" }, { "extension", identifier }, { "changes", changes.dump() } }, [this, identifier, note](const json& reply) {
        auto* extension = findInstalled(identifier);
        if (!extension)
            return;
        auto& state = fSiteAccess[identifier];
        state.userScriptsRequested = std::find(extension->entry.permissions.begin(), extension->entry.permissions.end(), "userScripts")
            != extension->entry.permissions.end();
        state.error = note;
        json answer = Error(reply) ? json() : json::parse(Text(reply, "json"), nullptr, false);
        if (!answer.is_object())
            state.error = Error(reply) ? "Its sites could not be changed (" + Describe(reply) + ")." : "Its sites could not be read.";
        else {
            state.requested = answer.value("requested", std::vector<std::string>());
            state.permissions = answer.value("permissions", std::vector<std::string>());
            state.userScriptsRequested = answer.value("userScriptsRequested", state.userScriptsRequested);
            state.added.clear();
            for (const auto& permission : state.permissions)
                if (permission != "userScripts" && std::find(extension->entry.permissions.begin(), extension->entry.permissions.end(), permission) == extension->entry.permissions.end())
                    state.added.push_back(permission);
            state.granted.clear();
            if (auto granted = answer.find("granted"); granted != answer.end() && granted->is_array()) {
                for (auto& item : *granted) {
                    if (item.is_object())
                        state.granted.emplace_back(item.value("origin", std::string()), item.value("expires", 0.0));
                }
            }
            g_message("Summit: site access of %s: %s, granted %s, permissions %s", log::Plain(identifier), log::Plain(state.mode()),
                log::Private(answer.value("granted", json::array()).dump()), log::Plain(answer.value("permissions", json::array()).dump()));
        }
        notifyChanged();
        if (!fTestSiteAccess.first.empty() && fTestSiteAccess.first == identifier) {
            std::string text = std::move(fTestSiteAccess.second);
            fTestSiteAccess.first.clear();
            if (text == "click" || text == "all" || text == "sites")
                setSiteAccessMode(identifier, text);
            else if (text.front() == '{')
                changeSiteAccess(identifier, json::parse(text, nullptr, false));
            else
                allowSite(identifier, text, g_getenv("SUMMIT_TEST_SITE_ACCESS_DAY"));
        }
    });
}

void Extensions::setSiteAccessMode(const std::string& identifier, const std::string& mode)
{
    auto it = fSiteAccess.find(identifier);
    if (it == fSiteAccess.end())
        return;
    // As air/OS's Extensions window: every choice starts from no sites.
    json changes = { { "revokeAll", true } };
    if (mode == "all") {
        for (auto& pattern : it->second.requested) {
            if (pattern.rfind("file:", 0) != 0)
                changes["grant"].push_back({ { "origin", pattern } });
        }
    }
    changeSiteAccess(identifier, changes, mode == "sites" ? "Add the sites it may read and change." : "");
}

void Extensions::allowSite(const std::string& identifier, const std::string& site, bool oneDay)
{
    auto it = fSiteAccess.find(identifier);
    if (it == fSiteAccess.end())
        return;
    std::string host = site;
    if (auto scheme = host.find("://"); scheme != std::string::npos)
        host = host.substr(scheme + 3);
    host = host.substr(0, host.find_first_of("/:?#"));
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
    auto patterns = summit::ExtensionSiteGrantPatterns(it->second.requested, host);
    if (patterns.empty()) {
        it->second.error = host.empty() ? "Enter a site, like example.com." : "It does not ask for " + host + ".";
        notifyChanged();
        return;
    }
    json changes = json::object();
    // Leaving "all sites" for a list starts the list.
    if (it->second.mode() == "all")
        changes["revokeAll"] = true;
    double expires = oneDay ? (static_cast<double>(time(nullptr)) + 86400) * 1000 : 0;
    for (auto& pattern : patterns)
        changes["grant"].push_back({ { "origin", pattern }, { "expires", expires } });
    changeSiteAccess(identifier, changes);
}

void Extensions::revokeSite(const std::string& identifier, const std::string& origin)
{
    changeSiteAccess(identifier, { { "revoke", json::array({ origin }) } });
}

void Extensions::setUserScriptsAllowed(const std::string& identifier, bool allowed)
{
    changeSiteAccess(identifier, { { allowed ? "grantPermissions" : "revokePermissions", json::array({ "userScripts" }) } });
}

void Extensions::revokePermission(const std::string& identifier, const std::string& permission)
{
    changeSiteAccess(identifier, { { "revokePermissions", json::array({ permission }) } });
}

void Extensions::enforceBlocks()
{
    if (!fCatalog)
        return;
    const auto list = summit::LoadExtensionBlocklist(fRoot);
    if (list.empty())
        return;
    bool changed = false;
    for (auto& extension : fInstalled) {
        const auto& entry = extension.entry;
        if (entry.blockOverridden)
            continue;
        auto listed = list.find(extension.identifier);
        if (listed == list.end())
            continue;
        std::string error;
        if (entry.blockReason.empty()) {
            const auto reason = summit::ExtensionBlocklistReason(listed->second);
            g_message("Summit extension %s: on the list of malicious extensions", log::Plain(extension.identifier));
            fCatalog->Modify(extension.identifier, [&](summit::InstalledExtension& record) { record.blockReason = reason; }, error);
            changed = true;
        }
        if (!entry.enabled)
            continue;
        // Turned off, and the person told, as Chrome and Firefox do.
        const std::string name = extension.name.empty() ? extension.identifier : extension.name;
        notifyDesktop("Extension turned off", "Summit turned off " + name + ": it is on a list of malicious extensions.");
        setStatus("Summit turned off " + name + ": it is on a list of malicious extensions.");
        if (extension.loaded)
            setEnabled(extension.identifier, false, [](bool) { });
        else
            fCatalog->SetEnabled(extension.identifier, false, error);
        changed = true;
    }
    if (changed)
        reloadCatalog();
}

void Extensions::notifyDesktop(const std::string& title, const std::string& body)
{
    if (!fBus)
        return;
    GVariantBuilder actions, hints;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("works.airos.Summit"));
    g_dbus_connection_call(fBus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
        g_variant_new("(susssasa{sv}i)", "Summit", 0u, "works.airos.Summit", title.c_str(), body.c_str(), &actions, &hints, -1), nullptr,
        G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr, nullptr);
}

void Extensions::showNotification(const json& fields)
{
    auto extension = Text(fields, "extension_identifier");
    auto notification = Text(fields, "notification");
    if (extension.empty() || notification.empty() || !fBus)
        return;
    std::pair<std::string, std::string> key { extension, notification };
    uint32_t existing = 0;
    for (auto& [id, shown] : fNotifications) {
        if (shown == key)
            existing = id;
    }
    if (Text(fields, "operation") == "clear") {
        if (existing) {
            g_dbus_connection_call(fBus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                "CloseNotification", g_variant_new("(u)", existing), nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr, nullptr);
            fNotifications.erase(existing);
        }
        return;
    }
    json options = json::parse(Text(fields, "options"), nullptr, false);
    if (!options.is_object())
        return;
    std::string body = OptionString(options, "message");
    if (auto context = OptionString(options, "contextMessage"); !context.empty())
        body += (body.empty() ? "" : "\n") + context;
    GVariantBuilder actions;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&actions, "s", "default");
    g_variant_builder_add(&actions, "s", "Open");
    if (auto buttons = options.find("buttons"); buttons != options.end() && buttons->is_array()) {
        for (size_t i = 0; i < std::min<size_t>(buttons->size(), 2); ++i) {
            auto title = (*buttons)[i].is_object() ? OptionString((*buttons)[i], "title") : std::string();
            if (title.empty())
                continue;
            g_variant_builder_add(&actions, "s", std::to_string(i).c_str());
            g_variant_builder_add(&actions, "s", title.c_str());
        }
    }
    GVariantBuilder hints;
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("works.airos.Summit"));
    auto source = Text(fields, "extension_name");
    auto* parameters = g_variant_new("(susssasa{sv}i)", source.empty() ? "Summit" : source.c_str(), existing, "works.airos.Summit",
        OptionString(options, "title").c_str(), body.c_str(), &actions, &hints, -1);
    struct Shown {
        std::weak_ptr<bool> alive;
        Extensions* self;
        std::pair<std::string, std::string> key;
    };
    g_dbus_connection_call(fBus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
        "Notify", parameters, G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr, [](GObject* bus, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Shown> shown(static_cast<Shown*>(data));
            GError* error = nullptr;
            GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), result, &error);
            if (!reply) {
                g_warning("Summit: notification not shown: %s", log::Plain(error->message));
                g_error_free(error);
                return;
            }
            guint32 id = 0;
            g_variant_get(reply, "(u)", &id);
            g_variant_unref(reply);
            if (!shown->alive.expired()) {
                std::erase_if(shown->self->fNotifications, [&](auto& entry) { return entry.second == shown->key; });
                shown->self->fNotifications[id] = shown->key;
            }
        }, new Shown { fAlive, this, key });
}

void Extensions::notificationAction(uint32_t id, const std::string& action)
{
    auto it = fNotifications.find(id);
    if (it == fNotifications.end())
        return;
    json request = { { "op", "notificationClicked" }, { "extension", it->second.first }, { "notification", it->second.second } };
    if (action != "default")
        request["button"] = std::atoi(action.c_str());
    call(request);
}

// ---------------------------------------------------------------- downloads

// downloads.open and downloads.show: the file with its application, or its folder.
void Extensions::openDownload(const json& fields)
{
    auto path = Text(fields, "path");
    if (path.empty())
        return;
    if (fBrowser.downloads().isPrivateFile(path))
        RecentFiles().keepOut(path, 60);
    if (Text(fields, "operation") != "open") {
        fBrowser.showInFolder(path);
        return;
    }
    g_autofree gchar* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
    g_autoptr(GAppLaunchContext) context = LaunchContext();
    if (uri)
        g_app_info_launch_default_for_uri(uri, context, nullptr);
}

// ---------------------------------------------------------------- engine events

void Extensions::onEvent(const json& event)
{
    static const bool debug = g_getenv("SUMMIT_EXTENSIONS_DEBUG");
    if (debug)
        g_message("Summit: engine: %.600s", log::Private(event.dump()));
    json fields = event.value("fields", json::object());
    auto target = event.value("target", "");
    auto what = static_cast<uint32_t>(event.value("what", 0.0));
    if (target == kReplyTarget) {
        auto it = fReplies.find(Unsigned(fields, "identifier"));
        if (it == fReplies.end())
            return;
        auto reply = std::move(it->second);
        fReplies.erase(it);
        reply(fields);
    } else if (target == kActionTarget) {
        if (what == kPopupShow)
            showPopup(fields);
        else if (what == kPopupClose) {
            if (fPopup && fPopup->extension == Text(fields, "extension_identifier") && fPopup->context == Text(fields, "context_identifier"))
                destroyPopup();
        } else if (what == kNotification)
            showNotification(fields);
        else if (what == kContextMenuRefresh) {
            // menus.refresh() while a menu is open: the shown menus keep their
            // items (Qt's and GTK's menus are not rebuilt while open).
        } else
            refreshActions();
    } else if (target == kPermissionTarget) {
        if (what == kPermissionRequested)
            askPermissions(fields);
        else if (what == kPermissionCancelled && fPermissionQuestion == Text(fields, "identifier"))
            dismissPermissionQuestion();
    } else if (target == kDownloadsTarget) {
        if (what == kDownloadOpen)
            openDownload(fields);
        else if (what == kDownloadCancel)
            fBrowser.downloads().cancel(Unsigned(fields, "download"));
        else if (what == kDownloadFinished && Integer(fields, "result", -1) == kDownloadSucceeded)
            g_message("Summit: an extension downloaded %s", log::Private(Text(fields, "path")));
    } else if (target == kBrowserTarget) {
        if (what == kBrowserCommand)
            browserCommand(fields);
        else if (what == kProxyChanged)
            applyProxy(fields);
        else if (what == kPrivacyChanged) {
            summit::SetExtensionPrivacyValues(Text(fields, "regular"), Text(fields, "private"));
            fBrowser.settings();
        } else if (what == kContainersChanged) {
            const auto container = static_cast<uint32_t>(std::max<int64_t>(0, Integer(fields, "container", 0)));
            // Nothing of an older one that had its number.
            if (Text(fields, "event") == "created")
                fBrowser.sinceLastVisit().forgetContainer(container);
            fBrowser.containersChanged(Text(fields, "event"), container);
        } else if (what == kExternalNavigationRequested) {
            // A page made for an extension went to a web page: a normal page shows it.
            uint64_t page = Unsigned(fields, "page_identifier");
            auto url = Text(fields, "url");
            if (fPopup && pageIdentifier(fPopup->view) == page) {
                if (fPopup->window)
                    fPopup->window->newTab(url, true);
                closePopup();
            } else if (Tab* tab = tabForPage(page))
                fBrowser.navigate(*tab, url, false);
        }
    }
}

// An extension asks the browser to change its tabs and windows (the BROWSER_*
// commands of WebKitContext.h).
void Extensions::browserCommand(const json& fields)
{
    auto identifier = Text(fields, "identifier");
    auto respond = [&](const char* status, const std::vector<uint64_t>& pages = { }, const std::string& error = { }, const std::string& data = { }) {
        json request = { { "op", "respond" }, { "identifier", identifier }, { "status", status }, { "error", error }, { "pages", json::array() } };
        for (auto page : pages)
            request["pages"].push_back(std::to_string(page));
        if (!data.empty())
            request["data"] = data;
        call(request);
    };
    auto resolve = [](const std::string& url) { return url.empty() ? url : summit::ResolveAddress(url).url; };
    auto pageTabs = tabsNamed(fields, "page_identifier");
    Tab* tab = pageTabs.empty() ? nullptr : pageTabs.front();
    switch (Integer(fields, "command")) {
    case command::OpenTab: {
        Window* window = windowNamed(fields, "window");
        if (!window)
            window = currentWindow();
        if (!window && fBrowser.windowFactory)
            window = fBrowser.newNormalWindow();
        if (!window) {
            respond("B_ERROR", { }, "There is no browser window.");
            return;
        }
        bool active = Bool(fields, "active", true);
        // tabs.create's cookieStoreId: the container (the engine checked it).
        Tab& created = fBrowser.openTab(*window, resolve(Text(fields, "url")), active, 0, static_cast<uint32_t>(std::max<int64_t>(0, Integer(fields, "container", 0))));
        if (auto index = Integer(fields, "index", -1); index >= 0) {
            StripChange quiet(*window, {});
            window->move(created, static_cast<size_t>(index));
        }
        if (Tab* opener = tabForPage(Unsigned(fields, "opener_page_identifier")))
            fBrowser.setOpener(created, *opener);
        syncTabs();
        uint64_t page = pageOf(created);
        respond("B_OK", page ? std::vector<uint64_t> { page } : std::vector<uint64_t> { });
        return;
    }
    case command::CloseTabs: {
        std::map<Window*, std::vector<uint64_t>> closing;
        for (Tab* tab : pageTabs)
            closing[&tab->window()].push_back(tab->id());
        for (auto& [window, ids] : closing)
            window->closeTabs(ids, Bool(fields, "clear_highlights_on_active_close"));
        syncTabs();
        respond("B_OK");
        return;
    }
    case command::ActivateTab: {
        auto pages = Strings(fields, "highlighted_page_identifier");
        auto members = tabsNamed(fields, "highlighted_page_identifier");
        if (!tab || members.size() != pages.size()
            || std::any_of(members.begin(), members.end(), [&](Tab* member) { return &member->window() != &tab->window(); })) {
            respond("B_ENTRY_NOT_FOUND");
            return;
        }
        auto& owner = tab->window();
        Tab* active = tab;
        if (fields.contains("highlight_tab")) {
            for (const auto& candidate : owner.tabs()) {
                if (candidate->highlighted() || candidate.get() == owner.selected())
                    members.push_back(candidate.get());
            }
            members = summit::UpdateTabHighlight(std::move(members), owner.selected(), tab, Bool(fields, "highlight_tab"),
                Bool(fields, "activate_highlight", true), Bool(fields, "keep_last_highlight"));
            if (members.empty()) { respond("B_BAD_VALUE", { }, "Cannot unhighlight all tabs."); return; }
            active = members.front();
        }
        owner.select(*active, std::set<Tab*>(members.begin(), members.end()));
        syncTabs();
        respond("B_OK");
        return;
    }
    case command::NavigateTab:
        if (tab)
            fBrowser.navigate(*tab, resolve(Text(fields, "url")), false);
        respond(tab ? "B_OK" : "B_ENTRY_NOT_FOUND");
        return;
    case command::ReloadTab:
        if (tab)
            fBrowser.reload(*tab, Bool(fields, "bypass_cache"), summit::LoadStart::Page);
        respond("B_OK");
        return;
    case command::GoBack:
        if (tab)
            fBrowser.goBack(*tab, summit::LoadStart::Page);
        respond("B_OK");
        return;
    case command::GoForward:
        if (tab)
            fBrowser.goForward(*tab, summit::LoadStart::Page);
        respond("B_OK");
        return;
    // chrome.history and chrome.bookmarks, answered by the shared core as on air/OS.
    case command::History:
    case command::Bookmarks: {
        bool history = Integer(fields, "command") == command::History;
        DesktopProfileStore store(fBrowser);
        auto arguments = Text(fields, "arguments");
        if (arguments.empty())
            arguments = "{}";
        auto answer = history ? summit::ExtensionHistoryCommand(store, Text(fields, "method"), arguments)
                              : summit::ExtensionBookmarksCommand(store, Text(fields, "method"), arguments);
        for (auto& [kind, info] : answer.historyEvents)
            call({ { "op", "historyChanged" }, { "event", kind }, { "json", info } });
        // Extensions hear of bookmark changes before the answer, as in Chrome.
        if (answer.bookmarksChanged)
            forwardBookmarkEvents(bookmarkEventsJson());
        const char* status = answer.status == summit::BrowserDataAnswer::Status::Ok ? "B_OK"
            : answer.status == summit::BrowserDataAnswer::Status::BadValue ? "B_BAD_VALUE" : "B_NOT_SUPPORTED";
        respond(status, { }, answer.error, answer.data);
        return;
    }
    case command::OpenWindow: {
        // A private window for an extension allowed in private browsing (the
        // engine refuses the others).
        const auto type = Text(fields, "type");
        const bool popup = type == "popup" || type == "panel";
        Window* window = fBrowser.openWindowOver(popup ? fBrowser.focusedWindow() : nullptr, Bool(fields, "private"));
        if (!window) {
            respond("B_ERROR", { }, "The window could not be opened.");
            return;
        }
        std::vector<std::string> urls;
        for (auto& url : Strings(fields, "url")) {
            if (!url.empty())
                urls.push_back(resolve(url));
        }
        if (urls.empty())
            urls.push_back({ });
        bool select = true;
        std::vector<Tab*> created;
        for (auto& url : urls) {
            created.push_back(&fBrowser.openTab(*window, url, select, Bool(fields, "with_opener") ? Unsigned(fields, "identifier") : 0,
                static_cast<uint32_t>(std::max<int64_t>(0, Integer(fields, "container", 0)))));
            select = false;
        }
        // windows.create({type: "popup"}): no tab strip; titlePreface.
        if (popup)
            window->setType("popup");
        if (auto preface = Text(fields, "title_preface"); !preface.empty())
            window->setTitlePreface(preface);
        double width = Double(fields, "width", NAN), height = Double(fields, "height", NAN);
        if (window->delegate()) {
            if (!std::isnan(width) || !std::isnan(height))
                window->askSize(width, height);
            if (auto state = Text(fields, "state"); !state.empty() && state != "normal")
                window->delegate()->setWindowState(state);
        }
        syncTabs();
        std::vector<uint64_t> pages;
        for (Tab* made : created) {
            if (uint64_t page = pageOf(*made))
                pages.push_back(page);
        }
        respond("B_OK", pages);
        return;
    }
    case command::CloseWindow:
        if (Window* window = windowNamed(fields, "window"); window && window->delegate()) {
            auto& waiting = fWindowCloseCommands[window->id()];
            waiting.push_back(identifier);
            if (waiting.size() == 1) window->delegate()->requestClose();
        } else
            respond("B_ENTRY_NOT_FOUND", { }, "No such window.");
        return;
    case command::FocusWindow:
        if (Window* window = windowNamed(fields, "window"); window && window->delegate())
            window->delegate()->presentWindow();
        respond("B_OK");
        return;
    case command::SetWindowState:
        if (Window* window = windowNamed(fields, "window"); window && window->delegate())
            window->delegate()->setWindowState(Text(fields, "state"));
        respond("B_OK");
        return;
    case command::SetWindowFrame:
        // Wayland lets no program place its windows: only the size changes.
        if (Window* window = windowNamed(fields, "window"); window && window->delegate())
            window->askSize(Double(fields, "width", NAN), Double(fields, "height", NAN));
        respond("B_OK");
        return;
    case command::MoveTab: {
        if (!tab) {
            respond("B_ENTRY_NOT_FOUND", { }, "The tab is not open.");
            return;
        }
        Window* target = windowNamed(fields, "target_window");
        auto index = Integer(fields, "index", -1);
        if (target && target != &tab->window()) {
            // Into another window, with its page.
            if (target->isPrivate() != tab->isPrivate()) {
                respond("B_NOT_ALLOWED", { }, "Tabs cannot move between private and normal windows.");
                return;
            }
            if (!fBrowser.transferTab(*tab, *target, index < 0 ? target->tabs().size() : static_cast<size_t>(index))) {
                respond("B_ERROR", { }, "The tab could not be moved to that window.");
                return;
            }
            syncTabs(target);
            respond("B_OK");
            return;
        }
        tab->window().moveByUser(*tab, index < 0 ? tab->window().tabs().size() - 1 : static_cast<size_t>(index));
        syncTabs();
        respond("B_OK");
        return;
    }
    case command::SetZoom:
        if (tab && tab->fZoomMode == "disabled") {
            respond("B_NOT_ALLOWED", { }, "Zooming is turned off for this tab.");
            return;
        }
        if (tab) {
            double zoom = Double(fields, "zoom", 0);
            fBrowser.setZoom(*tab, zoom > 0 ? zoom : 1);
        }
        respond(tab ? "B_OK" : "B_ENTRY_NOT_FOUND");
        return;
    case command::DiscardTab: {
        Tab* discarding = tab;
        if (!discarding) {
            // The least recently shown background tab with a page.
            for (auto& window : fBrowser.windows()) {
                for (auto& candidate : window->tabs()) {
                    if (!window->isPrivate() && candidate->view() && candidate.get() != window->selected()
                        && (!discarding || candidate->lastShown() < discarding->lastShown()))
                        discarding = candidate.get();
                }
            }
        }
        if (!discarding || discarding == discarding->window().selected()) {
            respond("B_NOT_ALLOWED", { }, "The tab cannot be unloaded while it is shown.");
            return;
        }
        fBrowser.discard(*discarding);
        if (discarding->view()) {
            respond("B_NOT_ALLOWED", { }, "The tab cannot be unloaded while it plays sound.");
            return;
        }
        syncTabs();
        uint64_t page = pageOf(*discarding);
        respond("B_OK", page ? std::vector<uint64_t> { page } : std::vector<uint64_t> { });
        return;
    }
    case command::Search: {
        auto arguments = Text(fields, "arguments");
        auto search = summit::ExtensionSearchCommand(Text(fields, "method"), arguments.empty() ? "{}" : arguments);
        if (search.url.empty()) {
            const char* status = search.answer.status == summit::BrowserDataAnswer::Status::Ok ? "B_OK"
                : search.answer.status == summit::BrowserDataAnswer::Status::BadValue ? "B_BAD_VALUE" : "B_NOT_SUPPORTED";
            respond(status, { }, search.answer.error, search.answer.data);
            return;
        }
        Window* window = tab ? &tab->window() : currentWindow();
        if (search.disposition == "NEW_WINDOW" && fBrowser.windowFactory) {
            if (Window* made = fBrowser.newNormalWindow())
                fBrowser.openTab(*made, search.url, true);
        } else if (search.disposition == "NEW_TAB" && window)
            fBrowser.openTab(*window, search.url, true);
        else if (Tab* target = tab ? tab : window ? window->selected() : nullptr)
            fBrowser.navigate(*target, search.url);
        syncTabs();
        respond("B_OK", { }, { }, "null");
        return;
    }
    case command::DetectLanguage:
        respond("B_OK", { }, { }, summit::ExtensionDetectLanguageAnswer(Text(fields, "text")));
        return;
    case command::SetPinned:
        if (!tab) {
            respond("B_ENTRY_NOT_FOUND", { }, "The tab is not open.");
            return;
        }
        fBrowser.setPinned(*tab, Bool(fields, "pinned"));
        syncTabs();
        respond("B_OK");
        return;
    case command::SetReader:
        if (!tab || !tab->view()) {
            respond("B_ENTRY_NOT_FOUND", {}, "The tab is not open.");
            return;
        }
        if (Bool(fields, "active")) {
            evaluateReader(*tab, true, [this, identifier](const std::string& error) {
                call({ { "op", "respond" }, { "identifier", identifier }, { "status", error.empty() ? "B_OK" : "B_NOT_ALLOWED" }, { "error", error } });
            });
        } else if (!tab->fReaderSource.empty()) {
            auto source = tab->fReaderSource;
            fBrowser.navigate(*tab, source);
            respond("B_OK");
        } else
            respond("B_NOT_ALLOWED", {}, "The tab has no original article.");
        return;
    case command::Sidebar: {
        // sidebarAction and sidePanel (#389), as air/OS's SidebarCommand.
        const auto method = Text(fields, "method"), extension = Text(fields, "extension_identifier");
        const auto arguments = json::parse(Text(fields, "arguments"), nullptr, false);
        Window* window = windowNamed(fields, "window");
        if (!window)
            window = tab ? &tab->window() : currentWindow();
        if (!arguments.is_object() || extension.empty() || !window) {
            respond("B_BAD_VALUE");
            return;
        }
        auto answer = [&](const json& value) { respond("B_OK", { }, { }, value.dump()); };
        if (!sidebarAllowed(*window)) {
            if (method == "isOpen")
                answer(false);
            else
                respond("B_NOT_ALLOWED", { }, "This window has no sidebar.");
            return;
        }
        auto& state = fSidebars[window->id()];
        const bool shown = state.extension == extension && state.view;
        auto [url, title] = sidebarPage(*window, extension);
        if (method == "open" || (method == "toggle" && !shown)) {
            if (url.empty()) {
                respond("B_NOT_ALLOWED", { }, "The extension has no sidebar panel.");
                return;
            }
            if (!shown)
                openSidebar(*window, extension);
            answer(nullptr);
        } else if (method == "close" || method == "toggle") {
            if (shown)
                closeSidebar(*window);
            answer(nullptr);
        } else if (method == "isOpen")
            answer(shown);
        else if (method == "getLayout")
            answer(json { { "side", "left" } });
        else if (method == "setIcon")
            answer(nullptr); // the menu has no icons
        else if (method == "getPanel") {
            // The window's panel, or with a tabId the one that tab shows.
            const bool forTab = arguments.contains("tabId") && !arguments["tabId"].is_null();
            answer(forTab ? url : sidebarPage(*window, extension, false).first);
        } else if (method == "getTitle")
            answer(title);
        else if (method == "setPanel" || method == "setTitle") {
            const char* key = method == "setPanel" ? "panel" : "title";
            const auto value = arguments.contains(key) && arguments[key].is_string() ? arguments[key].get<std::string>() : std::string();
            if (method == "setPanel" && arguments.contains("tabId") && !arguments["tabId"].is_null()) {
                // A tab's panel (sent while that tab is shown); none: the window's again.
                if (value.empty())
                    state.tabPanels.erase(extension);
                else
                    state.tabPanels[extension] = value;
            } else {
                auto& overrides = state.overrides[extension];
                (method == "setPanel" ? overrides.first : overrides.second) = value;
            }
            const auto [newURL, newTitle] = sidebarPage(*window, extension);
            if (shown && method == "setPanel" && !newURL.empty())
                webkit_web_view_load_uri(state.view, newURL.c_str());
            if (shown && method == "setTitle" && window->delegate())
                window->delegate()->sidebarChanged(state.view, newTitle);
            answer(nullptr);
        } else
            respond("B_NOT_SUPPORTED");
        return;
    }
    case command::TabGroups:
        tabGroupsCommand(fields, [this, identifier](const char* status, const std::string& data, const std::string& error) {
            json request = { { "op", "respond" }, { "identifier", identifier }, { "status", status }, { "error", error }, { "pages", json::array() } };
            if (!data.empty())
                request["data"] = data;
            call(request);
        });
        return;
    case command::Tabs:
        tabsCommand(fields, [this, identifier](const char* status, const std::string& data, const std::string& error) {
            json request = { { "op", "respond" }, { "identifier", identifier }, { "status", status }, { "error", error }, { "pages", json::array() } };
            if (!data.empty())
                request["data"] = data;
            call(request);
        });
        return;
    case command::Sessions:
        sessionsCommand(fields, respond);
        return;
    case command::BrowsingData:
    case command::DownloadsUI:
    case command::Management: {
        // Answered here or later (a prompt, website data removal).
        auto answer = [this, identifier](const char* status, const std::string& data, const std::string& error) {
            json request = { { "op", "respond" }, { "identifier", identifier }, { "status", status }, { "error", error }, { "pages", json::array() } };
            if (!data.empty())
                request["data"] = data;
            call(request);
        };
        auto which = Integer(fields, "command");
        if (which == command::BrowsingData)
            browsingDataCommand(fields, answer);
        else if (which == command::DownloadsUI)
            downloadsUICommand(fields, answer);
        else
            managementCommand(fields, answer);
        return;
    }
    // Chrome's favicon permission (chrome-extension://ID/_favicon/?pageUrl=): the icon tabs show.
    case command::Favicon: {
        auto pageUrl = Text(fields, "page_url");
        std::string dataUrl;
        for (auto& window : fBrowser.windows()) {
            for (auto& candidate : window->tabs()) {
                if (dataUrl.empty() && candidate->url() == pageUrl)
                    dataUrl = PngDataUrl(candidate->siteIcon());
            }
        }
        respond("B_OK", { }, { }, json { { "dataURL", dataUrl } }.dump());
        return;
    }
    case command::DevTools:
        // devtools.* (panels, inspectedWindow.eval, getHAR...) needs a developer
        // tools window to host extensions' pages; Summit on Linux has none, so a
        // devtools_page is never opened and any command is refused at once.
        respond("B_NOT_SUPPORTED", { }, "Summit on Linux has no developer tools window for extensions");
        return;
    case command::Namespace:
        // The desktop's fonts, by name (chrome.fontSettings). Dark Reader's
        // popup waits for this list before it shows anything (#1045).
        if (Text(fields, "namespace") == "fontSettings" && Text(fields, "method") == "getFontList" && fBrowser.fontFamilies) {
            json list = json::array();
            for (const auto& family : fBrowser.fontFamilies())
                list.push_back({ { "fontId", family }, { "displayName", family } });
            respond("B_OK", { }, { }, list.dump(-1, ' ', false, json::error_handler_t::replace));
            return;
        }
        respond("B_NOT_SUPPORTED", { }, "not supported on Linux yet");
        return;
    case command::ExtensionUI: {
        auto method = Text(fields, "method");
        if (method == "openOptionsPage") {
            auto settings = json::parse(Text(fields, "arguments"), nullptr, false);
            auto* window = currentWindow();
            if (settings.is_object() && window && window->delegate()
                && window->delegate()->showExtensionOptions(Text(fields, "extension_identifier"), settings.value("url", std::string())))
                respond("B_OK", { }, { }, "null");
            else
                respond("B_NOT_ALLOWED", { }, "The extension options could not be opened.");
            return;
        }
        if (method == "theme.update" || method == "theme.reset") {
            ExtensionTheme theme;
            auto arguments = json::parse(Text(fields, "arguments"), nullptr, false);
            auto frame = summit::ExtensionThemeFramePath(arguments);
            if (!frame.empty()) {
                if (auto* owner = findInstalled(Text(fields, "extension_identifier"))) {
                    if (auto bytes = summit::ReadExtensionPackageFile(owner->path, frame))
                        theme.frameImage = std::move(*bytes);
                }
            }
            if (arguments.is_object() && arguments.contains("rgba") && arguments["rgba"].is_object()) {
                for (const auto& [key, value] : arguments["rgba"].items()) {
                    if (value.is_number_unsigned())
                        theme.colors.emplace(key, value.get<uint32_t>());
                }
            }
            if (fields.contains("window")) {
                if (auto* window = windowNamed(fields, "window"); window && window->delegate())
                    window->delegate()->setExtensionTheme(method == "theme.reset" ? fDefaultTheme : theme);
            } else {
                fDefaultTheme = std::move(theme);
                for (auto& window : fBrowser.windows()) {
                    if (window->delegate())
                        window->delegate()->setExtensionTheme(fDefaultTheme);
                }
            }
            respond("B_OK", { }, { }, "null");
            return;
        }
        // commands.openShortcutSettings: Preferences › Shortcuts has them.
        if (method.rfind("omnibox.", 0) != 0) {
            if (!fBrowser.preferencesOpener)
                return respond("B_NOT_SUPPORTED", { }, "Preferences cannot open here.");
            fBrowser.preferencesOpener("setting:shortcuts-extensions");
        }
        respond("B_OK", { }, { }, "null");
        return;
    }
    default:
        respond("B_NOT_SUPPORTED", { }, "not supported on Linux yet");
        return;
    }
}

// ---------------------------------------------------------------- private windows

void Extensions::privateSessionCreated(WebKitNetworkSession* session)
{
    fPrivateSession = session;
    if (!fReady)
        return;
    // NULL: the private windows have gone, and their session.
    if (!session) {
        webkit_summit_extensions_attach_private_session(nullptr);
        return;
    }
    webkit_summit_extensions_attach_private_session(session);
}

void Extensions::containerSessionCreated(WebKitNetworkSession* session)
{
    // A container's pages get the profile's extensions (#528).
    if (fReady)
        webkit_summit_extensions_attach_container_session(session, TRUE);
}

void Extensions::updateWebRTCPolicy()
{
    const auto& policy = fBrowser.profile().webrtcIPPolicy;
    if (!fReady || policy == fWebRTCPolicy)
        return;
    fWebRTCPolicy = policy;
    call({ { "op", "webRTCPolicy" }, { "value", policy } });
}

void Extensions::setAllowedInPrivate(const std::string& identifier, bool allowed)
{
    auto* extension = findInstalled(identifier);
    if (!fReady || !extension || extension->entry.allowPrivateBrowsing == allowed)
        return;
    std::string error;
    if (!fCatalog->SetAllowPrivateBrowsing(identifier, allowed, error)) {
        setStatus(extension->name + ": " + error);
        return;
    }
    extension->entry.allowPrivateBrowsing = allowed;
    call({ { "op", "setPrivateAccess" }, { "extension", identifier }, { "allowed", allowed } });
    notifyChanged();
    syncTabs();
    refreshActions();
}

void Extensions::setAutoUpdate(const std::string& identifier, bool automatic)
{
    auto* extension = findInstalled(identifier);
    if (!fReady || !extension || extension->entry.autoUpdate == automatic)
        return;
    std::string error;
    if (!fCatalog->Modify(identifier, [automatic](summit::InstalledExtension& entry) { entry.autoUpdate = automatic; }, error)) {
        setStatus(extension->name + ": " + error);
        return;
    }
    extension->entry.autoUpdate = automatic;
    notifyChanged();
}

// ---------------------------------------------------------------- tabs, sessions, downloads

void Extensions::tabPinnedChanged(Tab&)
{
    syncTabsSoon();
}

void Extensions::sessionsChanged()
{
    if (fReady)
        call({ { "op", "sessionsChanged" } });
}

void Extensions::pageDownload(const char* event, uint64_t id, const summit::DownloadRecord& record, bool isPrivate)
{
    if (!fReady || !id)
        return;
    using State = summit::DownloadStatus::State;
    json request = { { "op", isPrivate ? "privatePageDownload" : "pageDownload" }, { "event", event }, { "download", std::to_string(id) }, { "url", record.requestURL },
        { "finalUrl", record.url }, { "path", record.path }, { "received", static_cast<double>(record.received) },
        { "total", static_cast<double>(record.expected) } };
    if (std::string_view(event) == "finished") {
        request["result"] = record.state == State::Succeeded ? "succeeded" : record.state == State::Cancelled ? "cancelled" : "failed";
        request["error"] = record.error;
    }
    call(request);
}

bool Extensions::downloadUIHidden() const
{
    return std::any_of(fDownloadUIHidden.begin(), fDownloadUIHidden.end(), [](auto& entry) { return entry.second; });
}

void Extensions::downloadsUICommand(const json& fields, Respond respond)
{
    // downloads.getFileIcon: the desktop's icon for the file's type.
    if (auto path = Text(fields, "icon_path"); !path.empty()) {
        int size = static_cast<int>(Integer(fields, "size", 32));
        std::string dataURL = fBrowser.fileIcon ? fBrowser.fileIcon(path, size == 16 ? 16 : 32) : std::string();
        respond("B_OK", json { { "dataURL", dataURL } }.dump(), { });
        return;
    }
    // downloads.setUiOptions: while an extension keeps it off, new downloads
    // do not open the downloads panel (the toolbar button stays).
    fDownloadUIHidden[Text(fields, "extension_identifier")] = !Bool(fields, "enabled", true);
    respond("B_OK", "null", { });
}

// chrome.sessions: the tabs and windows closed recently (Browser::closedSessions).
void Extensions::sessionsCommand(const json& fields, const TabCommandResponse& respond)
{
    auto method = Text(fields, "method");
    json arguments = json::parse(Text(fields, "arguments").empty() ? "{}" : Text(fields, "arguments"), nullptr, false);
    if (!arguments.is_object()) {
        respond("B_BAD_VALUE", { }, "Invalid arguments.", "null");
        return;
    }
    if (method == "getRecentlyClosed") {
        double wanted = arguments.contains("maxResults") && arguments["maxResults"].is_number() ? arguments["maxResults"].get<double>() : 25;
        size_t limit = static_cast<size_t>(std::clamp(wanted, 0.0, 25.0));
        json sessions = json::array();
        auto& closed = fBrowser.closedSessions();
        for (auto it = closed.rbegin(); it != closed.rend() && sessions.size() < limit; ++it)
            sessions.push_back(ClosedSessionJSON(*it));
        respond("B_OK", { }, { }, sessions.dump());
        return;
    }
    if (method != "restore" && method != "forget") {
        respond("B_NOT_SUPPORTED", { }, "sessions." + method + " is not supported.", "null");
        return;
    }
    std::string wanted = OptionString(arguments, "sessionId");
    uint64_t id = wanted.empty() ? 0 : ParseUnsigned(wanted);
    if (!wanted.empty() && !id) {
        respond("B_BAD_VALUE", { }, "Could not find a session with that id.", "null");
        return;
    }
    auto taken = fBrowser.takeClosed(id);
    if (!taken) {
        respond("B_BAD_VALUE", { }, wanted.empty() ? "There are no recently closed sessions." : "Could not find a session with that id.", "null");
        return;
    }
    if (method == "forget") {
        respond("B_OK", { }, { }, "null");
        return;
    }
    auto opened = fBrowser.reopen(*taken);
    if (opened.empty()) {
        respond("B_ERROR", { }, "Could not reopen the session.", "null");
        return;
    }
    syncTabs();
    taken->time = static_cast<int64_t>(std::time(nullptr));
    std::vector<uint64_t> pages;
    for (auto* tab : opened) pages.push_back(pageOf(*tab));
    respond("B_OK", pages, { }, ClosedSessionJSON(*taken).dump());
}

// chrome.browsingData: the normal session's website data (WebKit's data
// manager), the history and the downloads list.
void Extensions::browsingDataCommand(const json& fields, Respond respond)
{
    auto method = Text(fields, "method");
    json arguments = json::parse(Text(fields, "arguments").empty() ? "{}" : Text(fields, "arguments"), nullptr, false);
    if (!arguments.is_object()) {
        respond("B_BAD_VALUE", { }, "Invalid arguments.");
        return;
    }
    static const std::map<std::string, unsigned> kSiteData {
        { "cookies", WEBKIT_WEBSITE_DATA_COOKIES }, { "cache", WEBKIT_WEBSITE_DATA_DISK_CACHE | WEBKIT_WEBSITE_DATA_MEMORY_CACHE },
        { "appcache", WEBKIT_WEBSITE_DATA_DISK_CACHE }, { "localStorage", WEBKIT_WEBSITE_DATA_LOCAL_STORAGE | WEBKIT_WEBSITE_DATA_SESSION_STORAGE },
        { "indexedDB", WEBKIT_WEBSITE_DATA_INDEXEDDB_DATABASES }, { "serviceWorkers", WEBKIT_WEBSITE_DATA_SERVICE_WORKER_REGISTRATIONS },
        { "cacheStorage", WEBKIT_WEBSITE_DATA_DOM_CACHE },
    };
    if (method == "settings") {
        // Form data is the form history (#149); passwords are removed in
        // Preferences only.
        json removable = json::object(), none = json::object();
        for (const char* type : { "appcache", "cache", "cacheStorage", "cookies", "downloads", "fileSystems", "formData", "history",
                 "indexedDB", "localStorage", "passwords", "pluginData", "serviceWorkers", "webSQL" }) {
            removable[type] = strcmp(type, "passwords") && strcmp(type, "pluginData")
                && strcmp(type, "fileSystems") && strcmp(type, "webSQL");
            none[type] = false;
        }
        respond("B_OK", json { { "options", { { "since", 0 } } }, { "dataToRemove", none }, { "dataRemovalPermitted", removable } }.dump(), { });
        return;
    }
    if (method != "remove") {
        respond("B_NOT_SUPPORTED", { }, "browsingData." + method + " is not supported.");
        return;
    }
    unsigned types = 0;
    bool history = false, downloads = false, formData = false;
    for (auto& type : arguments.value("types", json::array())) {
        std::string name = type.is_string() ? type.get<std::string>() : std::string();
        if (name == "passwords") {
            respond("B_BAD_VALUE", "null", "Summit for Linux keeps no passwords.");
            return;
        }
        if (auto found = kSiteData.find(name); found != kSiteData.end())
            types |= found->second;
        history |= name == "history";
        downloads |= name == "downloads";
        formData |= name == "formData";
    }
    std::vector<std::string> hosts, excluded;
    for (auto& host : arguments.value("hosts", json::array()))
        if (host.is_string()) hosts.push_back(host);
    for (auto& host : arguments.value("excludeHosts", json::array()))
        if (host.is_string()) excluded.push_back(host);
    bool filtered = !hosts.empty() || !excluded.empty();
    // Form history is kept by field, not by site.
    if (filtered && (history || downloads || formData)) {
        respond("B_BAD_VALUE", "null", "Origin filters only apply to cookies, caches and site storage.");
        return;
    }
    double since = arguments.contains("since") && arguments["since"].is_number() ? arguments["since"].get<double>() : 0;
    double now = static_cast<double>(g_get_real_time() / 1000);
    if (history) {
        DesktopProfileStore store(fBrowser);
        auto answer = since > 0 ? summit::ExtensionHistoryCommand(store, "deleteRange", json { { "startTime", since }, { "endTime", now } }.dump())
                                : summit::ExtensionHistoryCommand(store, "deleteAll", "{}");
        for (auto& [kind, info] : answer.historyEvents)
            call({ { "op", "historyChanged" }, { "event", kind }, { "json", info } });
        // The containers' own too, which no extension sees (deleteAll had them).
        if (since > 0)
            fBrowser.clearOwnHistories(static_cast<int64_t>(since / 1000), INT64_MAX);
    }
    if (downloads)
        fBrowser.downloads().clear();
    if (formData)
        fBrowser.clearFormHistory(static_cast<int64_t>(since / 1000));
    // Since Last Visit's pages are the sites' data, as their cookies are.
    if (types & WEBKIT_WEBSITE_DATA_COOKIES)
        fBrowser.sinceLastVisit().forgetSiteData(hosts, filtered ? 0 : static_cast<int64_t>(since / 1000), hosts.empty() ? excluded : std::vector<std::string>());
    auto clearBounces = [browser = &fBrowser, since = static_cast<int64_t>(since / 1000)] { browser->clearBounces(since, { }); };
    if (!types || since >= now) {
        if (history)
            clearBounces();
        respond("B_OK", "null", { });
        return;
    }
    // From the profile's session and every container's (#528): Firefox's
    // browsingData without a cookieStoreId clears all of them. The answer
    // comes once each has finished, with the first error.
    struct Answer {
        std::weak_ptr<bool> alive;
        Respond respond;
        size_t remaining = 0;
        std::string error;
        std::shared_ptr<void> held;
        void finished(bool done, const std::string& message)
        {
            if (!done && error.empty())
                error = message;
            if (--remaining)
                return;
            if (clearBounces)
                clearBounces();
            if (!alive.expired())
                respond(error.empty() ? "B_OK" : "B_ERROR", "null", error);
        }
        std::function<void()> clearBounces;
    };
    struct Removal {
        std::shared_ptr<Answer> answer;
        WebKitWebsiteDataTypes types;
        std::vector<std::string> hosts, excluded;
    };
    const auto sessions = fBrowser.sessionsForClearing();
    auto answer = std::make_shared<Answer>(Answer { fAlive, std::move(respond), sessions.size(), { }, fBrowser.holdQuit(), { } });
    if (!filtered && (history || (types & WEBKIT_WEBSITE_DATA_COOKIES)))
        answer->clearBounces = clearBounces;
    auto finished = [](GObject* object, GAsyncResult* result, gpointer data) {
        std::unique_ptr<Removal> removal(static_cast<Removal*>(data));
        GError* error = nullptr;
        // clear and remove finish alike.
        bool done = webkit_website_data_manager_clear_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, &error);
        std::string message = error && error->message ? error->message : "The data could not be removed.";
        g_clear_error(&error);
        removal->answer->finished(done, message);
    };
    for (auto* session : sessions) {
        auto* manager = webkit_network_session_get_website_data_manager(session);
        auto* removal = new Removal { answer, static_cast<WebKitWebsiteDataTypes>(types), hosts, excluded };
        if (types & WEBKIT_WEBSITE_DATA_DISK_CACHE) {
            // The compiled scripts, with the cache: whole, or by site.
            auto sitesOf = [](const std::vector<std::string>& list) {
                std::set<std::string> sites;
                for (const auto& entry : list)
                    sites.insert(summit::RegistrableDomain(entry));
                sites.erase("");
                return sites;
            };
            const auto only = sitesOf(hosts);
            if (hosts.empty() || !only.empty())
                scriptcache::Remove({ Browser::containerOf(session), only, sitesOf(excluded), 0 });
        }
        if (!filtered) {
            // The cache goes whole, as in Browser::clearBrowsingData.
            constexpr unsigned kCache = WEBKIT_WEBSITE_DATA_DISK_CACHE | WEBKIT_WEBSITE_DATA_MEMORY_CACHE;
            if (since > 0 && (removal->types & kCache)) {
                ++answer->remaining;
                webkit_website_data_manager_clear(manager, static_cast<WebKitWebsiteDataTypes>(removal->types & kCache), 0, nullptr, finished,
                    new Removal { answer, removal->types, { }, { } });
            }
            // Since a time: WebKit removes what changed in that span.
            GTimeSpan span = since > 0 ? std::max<GTimeSpan>(1, static_cast<GTimeSpan>((now - since) * 1000)) : 0;
            webkit_website_data_manager_clear(manager, removal->types, span, nullptr, finished, removal);
            continue;
        }
        // Only (or all but) these sites: WebKit names website data by domain.
        webkit_website_data_manager_fetch(manager, removal->types, nullptr, [](GObject* object, GAsyncResult* result, gpointer data) {
            auto* removal = static_cast<Removal*>(data);
            auto* manager = WEBKIT_WEBSITE_DATA_MANAGER(object);
            GList* records = webkit_website_data_manager_fetch_finish(manager, result, nullptr);
            auto matches = [](const std::string& domain, const std::vector<std::string>& list) {
                for (auto entry : list) {
                    if (auto scheme = entry.find("://"); scheme != std::string::npos)
                        entry = entry.substr(scheme + 3);
                    if (auto slash = entry.find_first_of("/:"); slash != std::string::npos)
                        entry = entry.substr(0, slash);
                    if (entry == domain || (entry.size() > domain.size() && entry.ends_with("." + domain))
                        || (domain.size() > entry.size() && domain.ends_with("." + entry)))
                        return true;
                }
                return false;
            };
            GList* chosen = nullptr;
            for (GList* item = records; item; item = item->next) {
                auto* record = static_cast<WebKitWebsiteData*>(item->data);
                std::string domain = webkit_website_data_get_name(record) ? webkit_website_data_get_name(record) : "";
                bool take = !removal->hosts.empty() ? matches(domain, removal->hosts) : !matches(domain, removal->excluded);
                if (take)
                    chosen = g_list_prepend(chosen, record);
            }
            auto removed = [](GObject* object, GAsyncResult* result, gpointer data) {
                std::unique_ptr<Removal> removal(static_cast<Removal*>(data));
                GError* error = nullptr;
                bool done = webkit_website_data_manager_remove_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, &error);
                std::string message = error && error->message ? error->message : "The data could not be removed.";
                g_clear_error(&error);
                removal->answer->finished(done, message);
            };
            if (chosen)
                webkit_website_data_manager_remove(manager, removal->types, chosen, nullptr, removed, removal);
            else {
                std::unique_ptr<Removal> owned(removal);
                owned->answer->finished(true, { });
            }
            g_list_free(chosen);
            g_list_free_full(records, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
        }, removal);
    }
}

// ---------------------------------------------------------------- chrome.management

json Extensions::managementInfo(const Installed& extension) const
{
    return summit::ExtensionManagementInfo(extension.entry, extension.path, extension.loaded, extension.loaded ? extension.baseURL : std::string());
}

void Extensions::reportExtensionChange(const char* event, const Installed& extension)
{
    if (fReady)
        call({ { "op", "extensionsChanged" }, { "event", event }, { "extension", extension.identifier }, { "json", managementInfo(extension).dump() } });
}

void Extensions::setEnabled(std::string identifier, bool enabled, std::function<void(bool)> done)
{
    auto* extension = findInstalled(identifier);
    std::string error;
    if (!extension || !fCatalog->SetEnabled(identifier, enabled, error)) {
        done(false);
        return;
    }
    if (!enabled) {
        fDownloadUIHidden.erase(identifier);
        call({ { "op", "unload" }, { "extension", identifier } }, [this, identifier, done](const json&) {
            reloadCatalog();
            if (auto* extension = findInstalled(identifier)) {
                extension->loaded = false;
                extension->error = "Turned off";
                fRulesPending.erase(identifier);
                fRulesFollowed.erase(identifier);
                reportExtensionChange("disabled", *extension);
            }
            notifyChanged();
            refreshActions();
            done(true);
        });
        return;
    }
    reloadCatalog();
    // The load may wait for hundreds of restored tabs to be named (#1311).
    // Count the wait from the switch, before even reading the package (#1072).
    if (auto* current = findInstalled(identifier)) {
        current->error.clear(); // "Turned off" would end the wait
        if (summit::MayHaveBlockingRules(current->entry.permissions) || HasKeptRules(fRoot / "storage" / identifier))
            expectRules(identifier, true);
    }
    loadInstalled(identifier, [this, identifier, done] {
        auto* extension = findInstalled(identifier);
        if (extension && extension->loaded)
            reportExtensionChange("enabled", *extension);
        syncTabs();
        done(extension && extension->loaded);
    });
}

void Extensions::setEnabledByPerson(const std::string& identifier, bool enabled)
{
    if (enabled && fCatalog) {
        std::string error;
        fCatalog->Modify(identifier, [](summit::InstalledExtension& record) {
            if (!record.blockReason.empty())
                record.blockOverridden = true;
        }, error);
    }
    auto* extension = findInstalled(identifier);
    const std::string name = extension && !extension->name.empty() ? extension->name : identifier;
    setEnabled(identifier, enabled, [this, name, enabled](bool done) {
        if (!done)
            setStatus("Could not turn " + std::string(enabled ? "on " : "off ") + name + ".");
        notifyChanged();
    });
}

// The MANAGEMENT browser command (WebKitContext.h): chrome.management and
// runtime's update and uninstall functions, from the catalog.
void Extensions::managementCommand(const json& fields, Respond respond)
{
    auto method = Text(fields, "method");
    auto caller = Text(fields, "extension_identifier");
    json arguments = json::parse(Text(fields, "arguments").empty() ? "{}" : Text(fields, "arguments"), nullptr, false);
    if (!arguments.is_object()) {
        respond("B_BAD_VALUE", { }, "Invalid arguments.");
        return;
    }
    auto notFound = [&](const std::string& id) { respond("B_ENTRY_NOT_FOUND", { }, "Failed to find extension with id " + id + "."); };
    if (method == "getSelf" || method == "get") {
        auto id = method == "getSelf" ? caller : OptionString(arguments, "id");
        if (auto* extension = findInstalled(id))
            respond("B_OK", managementInfo(*extension).dump(), { });
        else
            notFound(id);
        return;
    }
    if (method == "getAll") {
        json list = json::array();
        for (auto& extension : fInstalled)
            list.push_back(managementInfo(extension));
        respond("B_OK", list.dump(), { });
        return;
    }
    if (method == "setEnabled") {
        auto id = OptionString(arguments, "id");
        bool enabled = arguments.value("enabled", true);
        auto* extension = findInstalled(id);
        if (!extension) {
            notFound(id);
            return;
        }
        if (id == caller) {
            respond("B_NOT_ALLOWED", { }, "An extension cannot change its own enabled state.");
            return;
        }
        if (extension->entry.enabled == enabled && extension->loaded == enabled) {
            respond("B_OK", "null", { });
            return;
        }
        setEnabled(id, enabled, [respond](bool done) {
            if (done)
                respond("B_OK", "null", { });
            else
                respond("B_BUSY", { }, "The extensions are busy; try again.");
        });
        return;
    }
    if (method == "uninstall" || method == "uninstallSelf") {
        auto id = method == "uninstallSelf" ? caller : OptionString(arguments, "id");
        auto* extension = findInstalled(id);
        if (!extension) {
            notFound(id);
            return;
        }
        bool ask = method == "uninstall" || arguments.value("showConfirmDialog", false);
        if (!ask) {
            // Its pages go away with it: answer first.
            respond("B_OK", "null", { });
            remove(id);
            return;
        }
        auto* asking = findInstalled(caller);
        std::string question = method == "uninstall" && asking && asking != extension
            ? "“" + asking->name + "” would like to remove “" + extension->name + "”."
            : "Remove “" + extension->name + "”?";
        Window* window = currentWindow();
        if (!window || !window->delegate()) {
            respond("B_CANCELED", { }, "Extension " + id + " uninstall canceled by user.");
            return;
        }
        bool self = id == caller;
        std::weak_ptr<bool> alive = fAlive;
        window->delegate()->confirm("Remove extension", question, "Remove", [this, alive, id, self, respond](bool remove) {
            if (alive.expired())
                return;
            if (!remove) {
                respond("B_CANCELED", { }, "Extension " + id + " uninstall canceled by user.");
                return;
            }
            respond("B_OK", "null", { });
            (void)self;
            this->remove(id);
        });
        return;
    }
    if (method == "getPermissionWarningsById" || method == "getPermissionWarningsByManifest") {
        json manifest;
        if (method == "getPermissionWarningsById") {
            auto id = OptionString(arguments, "id");
            auto* extension = findInstalled(id);
            if (!extension) {
                notFound(id);
                return;
            }
            if (auto data = summit::ReadExtensionPackageFile(extension->path, "manifest.json"))
                manifest = json::parse(*data, nullptr, false);
        } else
            manifest = json::parse(OptionString(arguments, "manifest"), nullptr, false);
        if (!manifest.is_object()) {
            respond("B_BAD_VALUE", { }, "Manifest is not valid JSON.");
            return;
        }
        respond("B_OK", json(summit::ExtensionPermissionWarnings(manifest)).dump(), { });
        return;
    }
    if (method == "setUninstallURL") {
        auto url = OptionString(arguments, "url");
        std::string error;
        if (!findInstalled(caller) || !fCatalog->Modify(caller, [&](summit::InstalledExtension& record) { record.uninstallURL = url; }, error)) {
            respond("B_ENTRY_NOT_FOUND", { }, "The extension is not installed.");
            return;
        }
        if (auto* extension = findInstalled(caller))
            extension->entry.uninstallURL = url;
        respond("B_OK", "null", { });
        return;
    }
    if (method == "requestUpdateCheck") {
        // A look at its store now (#481), at most once a minute.
        auto* extension = findInstalled(caller);
        const int64_t now = g_get_monotonic_time() / 1000000;
        if (!extension || !extension->loaded || extension->entry.source.empty()) {
            respond("B_OK", json { { "status", "no_update" } }.dump(), { });
            return;
        }
        if (auto* waiting = waitingUpdate(caller)) {
            respond("B_OK", json { { "status", "update_available" }, { "version", waiting->version } }.dump(), { });
            return;
        }
        auto last = fUpdateRequested.find(caller);
        if (fUpdating || !fUpdateQueue.empty() || (last != fUpdateRequested.end() && now - last->second < 60)) {
            respond("B_OK", json { { "status", "throttled" } }.dump(), { });
            return;
        }
        fUpdateRequested[caller] = now;
        fUpdateAnswers[caller].push_back(respond);
        updateRound(true, caller);
        return;
    }
    respond("B_NOT_SUPPORTED", { }, "management." + method + " is not supported.");
}

// ---------------------------------------------------------------- notifications and proxy

void Extensions::notificationClosed(uint32_t id, uint32_t reason)
{
    auto it = fNotifications.find(id);
    if (it == fNotifications.end())
        return;
    auto [extension, notification] = it->second;
    fNotifications.erase(it);
    // 1: it expired, 2: the person dismissed it, 3: closed by CloseNotification
    // (the extension's clear(), which had its onClosed), 4: other.
    if (reason == 3 || !fReady)
        return;
    call({ { "op", "notificationClosed" }, { "extension", extension }, { "notification", notification }, { "byUser", reason == 2 } });
}

void Extensions::applyProxy(const json& fields)
{
    fProxyRegular = Text(fields, "regular");
    fProxyPrivate = Text(fields, "private");
    fBrowser.refreshNetworkSettings();
    if (!fProxyRegular.empty())
        g_message("Summit: the proxy is set by %s", log::Plain(Text(fields, "regular_extension")));
}

// ---------------------------------------------------------------- TABS

// The TABS browser command (WebKitContext.h): what extensions ask of tabs and
// windows beyond the basic commands, as far as the Linux interfaces have it.
void Extensions::tabGroupsCommand(const json& fields, Respond respond)
{
    auto method = Text(fields, "method");
    json arguments = json::parse(Text(fields, "arguments").empty() ? "{}" : Text(fields, "arguments"), nullptr, false);
    if (!arguments.is_object()) {
        respond("B_BAD_VALUE", { }, "The arguments are not an object.");
        return;
    }
    Window* window = windowNamed(fields, "window");
    auto tabs = tabsNamed(fields, "page_identifier");
    if (!window && !tabs.empty())
        window = &tabs.front()->window();
    if (!window) {
        respond("B_ENTRY_NOT_FOUND", { }, "No such window.");
        return;
    }
    for (Tab* tab : tabs)
        if (&tab->window() != window) {
            respond("B_ENTRY_NOT_FOUND", { }, "The tab is not open in this window.");
            return;
        }
    int64_t groupId = 0;
    if (auto found = arguments.find("groupId"); found != arguments.end()) {
        if (found->is_number())
            groupId = found->get<int64_t>();
        else if (found->is_string())
            groupId = static_cast<int64_t>(ParseUnsigned(found->get<std::string>()));
    }
    if (groupId && !window->group(groupId)) {
        respond("B_ENTRY_NOT_FOUND", { }, "No group with id: " + std::to_string(groupId) + ".");
        return;
    }
    if (method == "group") {
        if (tabs.empty()) {
            respond("B_BAD_VALUE", { }, "You must specify at least one tab.");
            return;
        }
        const int64_t result = window->groupTabs(tabs, groupId);
        if (!result) {
            respond("B_ERROR", { }, "The tabs could not be grouped.");
            return;
        }
        respond("B_OK", json { { "groupId", result } }.dump(), { });
        return;
    }
    if (method == "ungroup") {
        window->ungroupTabs(tabs, true);
        respond("B_OK", "null", { });
        return;
    }
    if (!groupId) {
        respond("B_BAD_VALUE", { }, "A group is needed.");
        return;
    }
    if (method == "update") {
        std::optional<std::string> title, color;
        std::optional<bool> collapsed;
        if (auto found = arguments.find("title"); found != arguments.end() && found->is_string())
            title = found->get<std::string>();
        if (auto found = arguments.find("color"); found != arguments.end() && found->is_string())
            color = found->get<std::string>();
        if (auto found = arguments.find("collapsed"); found != arguments.end() && found->is_boolean())
            collapsed = found->get<bool>();
        window->updateGroup(groupId, title, color, collapsed);
        respond("B_OK", "null", { });
        return;
    }
    if (method == "move") {
        const int index = arguments.value("index", -1);
        if (Window* target = windowNamed(fields, "target_window"); target && target != window) {
            window->sendGroup(groupId, *target, index);
            respond("B_OK", "null", { });
            return;
        }
        window->moveGroup(groupId, index);
        respond("B_OK", "null", { });
        return;
    }
    respond("B_NOT_SUPPORTED", { }, "Unknown tab group request.");
}

void Extensions::tabsCommand(const json& fields, Respond respond)
{
    auto method = Text(fields, "method");
    json arguments = json::parse(Text(fields, "arguments").empty() ? "{}" : Text(fields, "arguments"), nullptr, false);
    if (!arguments.is_object())
        arguments = json::object();
    auto views = tabsNamed(fields, "page_identifier");
    Window* window = windowNamed(fields, "window");
    if (!window && !views.empty())
        window = &views.front()->window();
    if (method == "autoDiscardable") {
        for (Tab* tab : views)
            tab->fAutoDiscardable = arguments.value("value", true);
        fBrowser.scheduleBudgetCheck();
        respond("B_OK", "null", { });
        return;
    }
    if (method == "successors") {
        // A parallel "successor" list: the page each view selects when it
        // closes while shown (0: none).
        auto successors = Strings(fields, "successor_page_identifier");
        for (size_t i = 0; i < views.size(); ++i) {
            Tab* successor = i < successors.size() ? tabForPage(ParseUnsigned(successors[i])) : nullptr;
            views[i]->fSuccessor = successor && &successor->window() == &views[i]->window() ? successor->id() : 0;
        }
        respond("B_OK", "null", { });
        return;
    }
    if (method == "zoomSettings") {
        auto mode = OptionString(arguments, "mode");
        if (mode != "automatic" && mode != "manual" && mode != "disabled") {
            respond("B_BAD_VALUE", { }, "Unknown zoom mode.");
            return;
        }
        for (Tab* tab : views)
            tab->fZoomMode = mode;
        respond("B_OK", "null", { });
        return;
    }
    if (method == "titlePreface" || method == "windowAttention" || method == "unfocus") {
        if (!window) {
            respond("B_ENTRY_NOT_FOUND", { }, "No such window.");
            return;
        }
        bool movingFocus = false;
        if (method == "unfocus") {
            for (auto& other : fBrowser.windows()) {
                if (other.get() != window && other->delegate()) {
                    other->delegate()->presentWindow();
                    movingFocus = true;
                    break;
                }
            }
        }
        if (arguments.contains("value"))
            window->setTitlePreface(OptionString(arguments, "value"));
        if (arguments.contains("drawAttention"))
            window->setAttention(arguments.value("drawAttention", false), movingFocus);
        respond("B_OK", "null", { });
        return;
    }
    if (method == "sessionValue") {
        // Kept by the engine while Summit runs; Summit for Linux does not
        // restore extensions' tab and window values after a restart yet.
        respond("B_OK", "null", { });
        return;
    }
    if (method == "hide" || method == "show") {
        respond("B_NOT_SUPPORTED", { }, "Summit for Linux cannot hide tabs.");
        return;
    }
    if (method == "print" || method == "printPreview") {
        // As air/OS's and Firefox's: the shown tab, in the print dialog (which previews it).
        Tab* tab = !views.empty() ? views.front() : window ? window->selected() : nullptr;
        if (!tab || !tab->window().delegate()) {
            respond("B_ENTRY_NOT_FOUND", { }, "No such tab.");
            return;
        }
        if (tab->window().selected() != tab)
            tab->window().select(*tab);
        fBrowser.printTab(*tab, 0);
        respond("B_OK", "null", { });
        return;
    }
    if (method == "saveAsPDF") {
        // Firefox's tabs.saveAsPDF(pageSettings): asks where, then answers
        // {status: saved, replaced, canceled, not_saved or not_replaced}.
        Tab* tab = !views.empty() ? views.front() : window ? window->selected() : nullptr;
        if (!tab || !tab->view() || !tab->window().delegate()) {
            respond("B_NOT_ALLOWED", { }, "The tab has no page to save.");
            return;
        }
        const json settings = arguments.contains("pageSettings") && arguments["pageSettings"].is_object() ? arguments["pageSettings"] : json::object();
        auto number = [&](const char* name, double fallback) {
            auto found = settings.find(name);
            return found != settings.end() && found->is_number() && std::isfinite(found->get<double>()) ? found->get<double>() : fallback;
        };
        // Inches (paperSizeUnit 0) or millimetres (1); margins in inches.
        const double unit = settings.value("paperSizeUnit", 0) == 1 ? 72.0 / 25.4 : 72.0;
        Browser::Paper paper = Browser::defaultPaper();
        if (const double width = number("paperWidth", 0) * unit; width >= 72 && width <= 14400)
            paper.width = width;
        if (const double height = number("paperHeight", 0) * unit; height >= 72 && height <= 14400)
            paper.height = height;
        if (settings.value("orientation", 0) == 1 && paper.width < paper.height)
            std::swap(paper.width, paper.height);
        auto margin = [&](const char* name) { return std::clamp(number(name, 0.5) * 72.0, 0.0, 720.0); };
        paper.top = margin("marginTop");
        paper.right = margin("marginRight");
        paper.bottom = margin("marginBottom");
        paper.left = margin("marginLeft");
        const bool backgrounds = settings.value("showBackgroundColors", false) || settings.value("showBackgroundImages", false);
        std::string name = tab->title().empty() ? std::string("page") : tab->title();
        for (char& c : name)
            if (c == '/' || c == '\\' || c == ':')
                c = '-';
        const uint64_t tabID = tab->id(), windowID = tab->window().id();
        auto& browser = fBrowser;
        tab->window().delegate()->chooseFile("Save as PDF", true, name.substr(0, 100) + ".pdf",
            [&browser, tabID, windowID, paper, backgrounds, respond](const std::string& path) {
                if (path.empty()) {
                    respond("B_OK", R"({"status":"canceled"})", { });
                    return;
                }
                Tab* tab = nullptr;
                for (auto& window : browser.windows())
                    if (window->id() == windowID)
                        tab = window->find(tabID);
                if (!tab) {
                    respond("B_OK", R"({"status":"not_saved"})", { });
                    return;
                }
                const bool replaces = g_file_test(path.c_str(), G_FILE_TEST_EXISTS);
                browser.printToPDF(*tab, 0, paper, backgrounds, [path, replaces, respond](std::string pdf, unsigned) {
                    bool saved = false;
                    if (!pdf.empty()) {
                        std::ofstream file(path, std::ios::binary | std::ios::trunc);
                        file << pdf;
                        saved = static_cast<bool>(file.flush());
                    }
                    const char* status = saved ? (replaces ? "replaced" : "saved") : (replaces ? "not_replaced" : "not_saved");
                    respond("B_OK", std::string(R"({"status":")") + status + "\"}", { });
                });
            }, tab->unrecorded());
        return;
    }
    if (method == "split" || method == "unsplit") {
        respond("B_NOT_SUPPORTED", { }, "Summit for Linux has no split view.");
        return;
    }
    respond("B_NOT_SUPPORTED", { }, "tabs." + method + " is not supported on Linux.");
}

} // namespace summit::desktop
