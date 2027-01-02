#include "Extensions.h"
#include "Downloads.h"
#include "ExtensionCommands.h"
#include "ExtensionAccess.h"
#include "ExtensionDesk.h"
#include "DialogLook.h"
#include "MenuLook.h"
#include "ExtensionSidebar.h"
#include "ExtensionsWin.h"
#include "core/BlockingRules.h"
#include "core/ExtensionArchiveInstall.h"
#include "core/ExtensionManagement.h"
#include "core/ExtensionPopup.h"
#include "core/ExtensionStoreDownload.h"
#include "core/ExtensionBlocklist.h"
#include "core/OwnConnections.h"
#include "core/StoreOffer.h"
#include "core/UpdateCheck.h"
#include "Containers.h"
#include "MainThread.h"
#include "Menu.h"
#include "Preferences.h"
#include "core/ExtensionPrivacy.h"
#include "Script.h"
#include <WebKit/WKMutableDictionary.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKPageNavigationClient.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURLRequest.h>
#include <WebKit/WKURL.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <future>
#include <map>
#include <openssl/rand.h>
#include <set>
#include <thread>
#include <utility>

extern "C" __declspec(dllimport) void WKSummitSetExtensionDownloadClient(uint64_t (*)(WKDownloadRef, WKWebsiteDataStoreRef, WKStringRef, bool));

namespace summit::win {
using nlohmann::json;

namespace {
constexpr unsigned managerID = 106, reviewID = 107, listID = 510, detailsID = 511,
    installID = 512, enableID = 513, updateID = 514, removeID = 515, statusID = 516, developerID = 517, linkID = 518,
    automaticID = 519, checkID = 520, accessID = 522, accessDialogID = 108, itemsID = 530, takeBackID = 531, userScriptsID = 532;
constexpr UINT_PTR stageTimer = 1;
// A browser window's, and the milliseconds for placeholder pages at a time.
constexpr UINT_PTR placeholderTimer = 14;
constexpr int placeholderTime = 8;

// The browser-command bridge uses four-character message codes on each port.
constexpr uint32_t code(const char (&name)[5])
{
    return (uint32_t(name[0]) << 24) | (uint32_t(name[1]) << 16) | (uint32_t(name[2]) << 8) | name[3];
}

std::string windowID(HWND window)
{
    return std::to_string(reinterpret_cast<uintptr_t>(window));
}

bool flag(const json& fields, const char* key, bool fallback = false)
{
    auto it = fields.find(key);
    if (it == fields.end() || !it->is_array() || it->empty() || !it->front().is_boolean()) return fallback;
    return it->front().get<bool>();
}

std::wstring line(const std::string& value)
{
    // Keep the package's text on one line, separate from the browser's
    // signature verdict and the list of permissions.
    auto text = wide(value);
    for (auto& c : text) {
        if (c < 32 || (c >= 0x7f && c <= 0x9f) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069))
            c = L' ';
    }
    return text;
}

std::wstring accessLabel(const std::string& item)
{
    if (item == "<all_urls>" || item == "*://*/*") return L"All websites";
    // Content script match paths restrict injection. WebKit persists the
    // approved host permission for the entire site, including other paths.
    auto scheme = item.find("://");
    if (scheme == std::string::npos) return line(item);
    return line(item.substr(0, item.find('/', scheme + 3)) + "/*");
}

std::wstring permissionLabel(const std::string& permission)
{
    // Show even the capabilities omitted from the usual warning list.
    static const std::map<std::string, const char*> additional {
        { "activeTab", "Access the current tab when you use the extension" },
        { "alarms", "Schedule background tasks" },
        { "clipboardWrite", "Change what you copied" },
        { "contextMenus", "Add items to the menu of a page" },
        { "contextualIdentities", "See, add, change and delete your containers" },
        { "fontSettings", "See the names of your fonts" },
        { "idle", "Know whether you are at the computer" },
        { "webRequestAuthProvider", "Answer when a site or a proxy asks for a name and password" },
        { "declarativeNetRequest", "Block or change network requests" },
        { "declarativeNetRequestFeedback", "See which requests matched the extension's rules" },
        { "declarativeNetRequestWithHostAccess", "Block or change requests to permitted sites" },
        { "menus", "Add items to the menu of a page" },
        { "offscreen", "Run a page in the background" },
        { "search", "Search with your search engine" },
        { "sidePanel", "A panel beside the page" },
        { "unlimitedStorage", "Store data beyond the normal extension quota" },
        { "webNavigation", "Observe page navigation" },
        { "webRequestBlocking", "Block or modify requests to permitted sites" }
    };
    auto* description = ExtensionPermissionDescription(permission.c_str());
    if (auto it = additional.find(permission); !description && it != additional.end()) description = it->second;
    return description ? wide(description) + L" (" + line(permission) + L")" : line(permission);
}

std::wstring access(const InstalledExtension& entry)
{
    auto result = line(entry.name) + L"  " + line(entry.version) + L"\r\n" + line(entry.identifier) + L"\r\n";
    if (entry.source == "chrome") result += L"Signed by the Chrome Web Store";
    else if (entry.source == "firefox") result += L"Signed by Mozilla";
    else result += L"Local package without a verified store signature";
    result += L"\r\n\r\nPermissions\r\n";
    if (entry.permissions.empty()) result += L"No additional permissions\r\n";
    std::wstring missing;
    for (const auto& permission : entry.permissions)
        (extensionPermissionState(permission) == ExtensionPermissionState::Works ? result : missing) += permissionLabel(permission) + L"\r\n";
    if (!missing.empty()) result += L"\r\nNot in Summit for Windows yet; what needs it will not work\r\n" + missing;
    result += L"\r\nSites it can read and change\r\n";
    if (entry.origins.empty()) result += L"No permanent site access requested\r\n";
    std::set<std::wstring> sites;
    for (const auto& origin : entry.origins) {
        auto label = accessLabel(origin);
        if (sites.insert(label).second) result += label + L"\r\n";
    }
    return result;
}

bool confirm(HWND owner, const ExtensionArchiveReview& review, const InstalledExtension* replaced)
{
    struct Prompt { bool update; std::wstring message, details; };
    Prompt prompt { !!replaced, replaced ? L"Update this extension and allow the requested access?" :
        L"Install this extension and allow the requested access?", access(review.entry) };
    if (replaced) {
        auto extra = ExtensionAccessBeyond(*replaced, review.entry.permissions, review.entry.origins);
        std::wstring summary = L"Installed version  " + line(replaced->version) + L"\r\n";
        if (!extra.empty()) {
            summary += L"New access requested\r\n";
            for (const auto& item : extra) summary += accessLabel(item) + L"\r\n";
        }
        prompt.details = summary + L"\r\n" + prompt.details;
    }
    if (!review.unrecognized.empty()) {
        prompt.details += L"\r\nUnknown to Summit; what needs it will not work\r\n";
        for (const auto& permission : review.unrecognized) prompt.details += line(permission) + L"\r\n";
    }
    if (review.asksForFiles) prompt.details += L"\r\nIt also asks for the files of this computer. It does not get them.\r\n";
    if (review.restrictedCSP) prompt.details += L"\r\nSummit restricted this package's remote code policy.";
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(reviewID), owner,
        [](HWND dialog, UINT msg, WPARAM w, LPARAM l) -> INT_PTR {
            if (msg == WM_INITDIALOG) {
                auto& prompt = *reinterpret_cast<const Prompt*>(l);
                SetDlgItemTextW(dialog, 520, prompt.message.c_str());
                SetDlgItemTextW(dialog, 521, prompt.details.c_str());
                if (prompt.update) SetDlgItemTextW(dialog, IDOK, L"&Update");
                followTheme(dialog);
                SetFocus(GetDlgItem(dialog, IDCANCEL));
                return FALSE;
            }
            if (msg == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
                EndDialog(dialog, LOWORD(w));
                return TRUE;
            }
            return FALSE;
        }, reinterpret_cast<LPARAM>(&prompt)) == IDOK;
}
}

struct WinExtensions::Impl {
    using Reply = std::function<void(const json&)>;
    using Done = std::function<void(std::string)>;

    Application& app;
    fs::path root;
    ExtensionCatalog catalog;
    std::vector<InstalledExtension> entries;
    std::set<std::string> running;
    std::map<std::string, std::string> failures;
    std::map<std::string, std::string> bases; // the addresses of the running ones' pages
    // Extensions whose blocking rules do not work yet (rulesPending()).
    struct AwaitedRules {
        ULONGLONG since = 0; // it began to load
        std::optional<RulesClock> clock; // since it runs; nothing while it is loading
        std::optional<bool> compiling; // nothing from an engine that does not say
        bool updating = false;
        bool kept = false; // a list from the last run was there at the start
        bool turned = false; // asked once more after its time, with no message left waiting
        bool said = false; // pages went without them
    };
    std::map<std::string, AwaitedRules> awaited;
    std::map<std::string, BlockingFault> blockingFaults;
    UINT_PTR rulesTimer = 0;
    bool rulesSaid = false; // to a screen reader
    HWND rulesFront = nullptr;
    ULONGLONG rulesFrontSince = 0;
    std::map<std::string, Reply> replies;
    uint64_t nextRequest = 0;
    // The tabs have waited for the extensions at the start: long enough, or all are there.
    bool waited = false;
    UINT_PTR waitTimer = 0;
    bool ready = false, starting = false, busy = false, turnedOn = false; // after Safe Mode
    std::wstring status;
    HWND manager = nullptr;
    std::optional<InstalledExtension> updating;
    struct Import {
        std::unique_ptr<StagedExtensionPackage> staged;
        std::string error, identity;
    };
    std::future<Import> future;
    std::unique_ptr<StagedExtensionPackage> staged;
    // From a store: the extension that its page is about. The package has to
    // be that one and to carry the store's signature.
    std::string storeIdentity;
    // While a package is on its way from a store.
    std::shared_ptr<std::atomic<bool>> download;
    // The offer on a store's page: the secret in its links, and what Mozilla
    // says of an add-on that its page names only by a short name.
    std::string offerToken;
    struct FirefoxItem { std::string identifier, name; bool extension = true; };
    std::map<std::string, std::optional<FirefoxItem>> firefoxItems; // Empty: asked, or no answer.
    std::set<std::string> firefoxFailed;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::unique_ptr<ExtensionCommands> commands; // of a started engine
    std::unique_ptr<ExtensionAccess> rights; // the same
    std::unique_ptr<ExtensionDesk> desk; // the same
    ExtensionSidebars sidebars { app, [this](json request) { return call(std::move(request)); } };
    // Updates from the stores: one round of questions at a time, then what it
    // found is installed one after the other. A version that wants more access
    // waits for the person's Review update.
    struct Found { std::string identifier; std::shared_ptr<ExtensionUpdateCheck> check; };
    std::vector<Found> found;
    std::map<std::string, std::shared_ptr<ExtensionUpdateCheck>> waiting;
    std::shared_ptr<std::atomic<bool>> stopping = std::make_shared<std::atomic<bool>>(false);
    bool checking = false, fetchingList = false;
    bool silent = false; // The update that is being installed asks nothing.

    struct Action {
        std::string extension, load, page;
        std::wstring label;
        bool enabled, pageAction;
    };
    std::map<HWND, std::vector<Action>> actions;
    std::set<uint64_t> pinned; // what the engine knows
    std::map<HWND, std::string> looks;
    std::map<HWND, json> orders, reportedGroups;
    HWND popup = nullptr;
    Owned<WKViewRef> popupView;
    json popupDetails;
    extensionpopup::Fitting popupFit;
    extensionpopup::Size popupSize;
    HWND popupNotice { nullptr };
    bool popupPreparing { false };
    POINT popupCorner {}; // its upper right one, on the screen
    bool popupRightwards = false; // its upper left one, from a button in the sidebar (#1036)
    HWND popupFocus = nullptr; // what had the focus before it
    unsigned popupAsked = 0; // the question about its size that counts

    explicit Impl(Application& application)
        : app(application), root(app.path.parent_path() / "Extensions"), catalog(root / "Installed")
    {
        std::string error;
        if (!WKSummitExtensionsInitialize(app.dataStore(false), utf8((root / "Storage").wstring()).c_str(), sink, this)) {
            status = L"WebKit could not start the extension service.";
            return;
        }
        ready = true;
        WKSummitSetExtensionDownloadClient([](WKDownloadRef download, WKWebsiteDataStoreRef store, WKStringRef name, bool saveAs) -> uint64_t {
            const auto* containers = Application::shared ? Application::shared->containers.get() : nullptr;
            return DownloadList::shared ? DownloadList::shared->fromExtension(download, name, saveAs, containers ? containers->of(store) : 0) : 0;
        });
        commands = std::make_unique<ExtensionCommands>(app, [this](json request, Reply reply) { return call(std::move(request), std::move(reply)); }, [this] {
            for (const auto& window : app.windows) sync(*window);
        });
        rights = std::make_unique<ExtensionAccess>(app, [this](json request, Reply reply) { return call(std::move(request), std::move(reply)); }, root);
        desk = std::make_unique<ExtensionDesk>([this](json request, Reply reply) { return call(std::move(request), std::move(reply)); });
        // Without this the engine refuses each permissions.request() by itself.
        call({ { "op", "askPermissions" } });
        if (!catalog.Load(entries, error)) {
            status = wide(error);
            ready = false;
            return;
        }
        for (const auto& entry : entries)
            if (entry.enabled && !Application::safeMode) expectRules(entry);
        starting = true;
        tabsWait();
        startNext(Application::safeMode ? entries.size() : 0);
        if (off()) status = L"Summit started in Safe Mode: no extension runs until you turn them back on or start Summit again.";
    }

    // The engine keeps an extension's compiled blocking rules between starts: a
    // list, and a description of it beside it (#1072).
    static bool hasKeptRules(const fs::path& storage)
    {
        std::error_code error;
        for (fs::directory_iterator entry(storage, error), end; !error && entry != end; entry.increment(error)) {
            const auto name = entry->path().filename().wstring();
            if (name.starts_with(L"DeclarativeNetRequestContentRuleList.data.") && name.ends_with(L".json")) return true;
        }
        return false;
    }

    bool rulesPending()
    {
        std::erase_if(awaited, [&](auto& rules) {
            const auto& identifier = rules.first;
            const auto entry = std::ranges::find(entries, identifier, &InstalledExtension::identifier);
            // Gone, turned off or not loadable.
            if (entry == entries.end() || !entry->enabled || failures.contains(identifier)) return true;
            const auto answer = call({ { "op", "rulesInForce" }, { "extension", identifier } });
            if (answer.contains("rulesCompiling")) rules.second.compiling = answer.value("rulesCompiling", false);
            auto fault = ParseRulesFault(answer.value("rulesFailed", ""));
            if (fault != RulesFault::None) {
                blockingFaults[identifier] = { DisplayText(entry->name, 60), fault, answer.value("earlierRulesApply", false) };
                return true;
            }
            blockingFaults.erase(identifier);
            rules.second.updating = answer.value("rulesInForce", false) && answer.value("rulesChanging", false);
            if (rules.second.updating) return false;
            // An older engine does not know the question.
            return answer.value("rulesInForce", false) || answer.contains("error");
        });
        return !awaited.empty();
    }

    static bool pagesWaitFor(AwaitedRules& rules)
    {
        const auto now = GetTickCount64();
        RulesProgress progress { .sinceStartMs = int64_t(now - rules.since), .compiling = rules.compiling };
        if (rules.clock) progress.sinceLoadedMs = rules.clock->Look(int64_t(now));
        // TEMPORARY (#1314), until the engine says "compiling" (#1072): a list
        // from the last run nearly always still fits.
        if (!rules.compiling && rules.kept) progress.compiling = false;
        return PagesWaitForRules(progress);
    }

    // Whether a page waits for the rules of an extension (#1314). The answer
    // that they work may still wait behind the message that asks here. Windows
    // sends a timer's message (inTimer) when no other is left, so only from
    // there a page goes because the time is over.
    bool pagesWait(bool inTimer)
    {
        if (awaited.empty() || !rulesPending()) return false;
        bool waits = false;
        for (auto& [identifier, rules] : awaited) {
            if (rules.updating) continue;
            if (pagesWaitFor(rules)) {
                waits = true;
                continue;
            }
            if (inTimer || rules.compiling.value_or(false)) rules.turned = true;
            if (!rules.turned) waits = true;
            else if (!std::exchange(rules.said, true)) {
                const auto entry = std::ranges::find(entries, identifier, &InstalledExtension::identifier);
                std::fprintf(stderr, "Summit: extensions: the blocking rules of %s do not work yet, %llu s after it began to load (%s); pages load without them\n",
                    entry == entries.end() ? identifier.c_str() : DisplayText(entry->name, 60).c_str(), (GetTickCount64() - rules.since) / 1000,
                    !rules.clock ? "still loading" : rules.compiling.value_or(false) ? "being compiled" : "loaded");
            }
        }
        return waits;
    }

    // The windows say so as long as an extension that blocks does not block
    // yet: without a list from the last run, compiling one can take minutes
    // (#1213).
    void expectRules(const InstalledExtension& entry)
    {
        // Installed before Summit noted permissions: by the list of the last run.
        const bool kept = hasKeptRules(root / "Storage" / entry.identifier);
        if (!MayHaveBlockingRules(entry.permissions) && !kept) return;
        const bool runs = running.contains(entry.identifier);
        awaited.insert_or_assign(entry.identifier, AwaitedRules { .since = GetTickCount64(), .kept = kept && !runs });
        if (runs) awaited[entry.identifier].clock.emplace(int64_t(GetTickCount64()));
        if (rulesTimer) return;
        rulesTimer = SetTimer(nullptr, 0, 500, [](HWND, UINT, UINT_PTR timer, DWORD) {
            auto* app = Application::shared;
            if (!app || !app->extensions || app->extensions->m_impl->rulesTimer != timer) {
                KillTimer(nullptr, timer);
                return;
            }
            auto& self = *app->extensions->m_impl;
            if (!self.rulesPending()) KillTimer(nullptr, std::exchange(self.rulesTimer, 0));
            // Their time runs on when no page asks.
            for (auto& rules : self.awaited) pagesWaitFor(rules.second);
            const auto text = self.rulesText();
            if (text.empty()) self.rulesSaid = false;
            const auto front = GetAncestor(GetForegroundWindow(), GA_ROOTOWNER);
            if (front != self.rulesFront) self.rulesFrontSince = GetTickCount64();
            self.rulesFront = front;
            for (const auto& window : app->windows) {
                if (window->privateMode || !window->tab()) continue;
                window->translationChanged(*window->tab());
                // Not at once at a start: a screen reader does not know a new
                // window's events yet, and reads its title and field first.
                if (!text.empty() && !self.rulesSaid && window->hwnd == front && window->accessNamed
                    && GetTickCount64() - self.rulesFrontSince >= 2000) {
                    self.rulesSaid = true;
                    window->announce(wide(text));
                }
            }
        });
    }

    std::string rulesText() const
    {
        std::vector<BlockingFault> faults;
        for (const auto& [id, fault] : blockingFaults) {
            if (running.contains(id))
                faults.push_back(fault);
        }
        if (!faults.empty())
            return BlockingFaultText(faults);
        std::vector<std::string> names;
        for (const auto& [identifier, rules] : awaited)
            if (!rules.updating && GetTickCount64() - rules.since >= ULONGLONG(kBlockingNoticeAfterMs))
                if (const auto entry = std::ranges::find(entries, identifier, &InstalledExtension::identifier); entry != entries.end())
                    names.push_back(DisplayText(entry->name, 60));
        return BlockingSoonText(names);
    }

    bool off() const { return Application::safeMode && !turnedOn && std::ranges::any_of(entries, &InstalledExtension::enabled); }
    void turnOn()
    {
        if (!ready || !off() || starting) return;
        turnedOn = starting = true;
        status.clear();
        for (const auto& entry : entries)
            if (entry.enabled) expectRules(entry);
        tabsWait();
        startNext(0);
    }

    ~Impl()
    {
        if (waitTimer) KillTimer(nullptr, waitTimer);
        if (rulesTimer) KillTimer(nullptr, rulesTimer);
        if (download) *download = true;
        *stopping = true;
        WKSummitExtensionsDisconnect();
        closePopup(false);
    }

    json call(json command, Reply reply = {})
    {
        if (!ready) return json::object();
        std::string id;
        if (reply) {
            command["id"] = id = std::to_string(++nextRequest);
            replies.emplace(id, std::move(reply));
        }
        auto response = adopt(WKSummitExtensionsCopyResponse(command.dump().c_str()));
        auto answer = response ? json::parse(utf8(string(response.get())), nullptr, false) : json();
        if (!answer.is_object()) answer = { { "error", "WebKit did not answer." } };
        if (answer.contains("error") && !id.empty()) {
            auto handler = replies.extract(id);
            if (!handler.empty()) handler.mapped()({ { "error", { -1 } }, { "description", { answer.at("error") } } });
        }
        return answer;
    }

    static void sink(const char* text, void* data)
    {
        if (!data || !text) return;
        auto& self = *static_cast<Impl*>(data);
        try {
            auto event = json::parse(text, nullptr, false);
            if (!event.is_object() || !event.contains("fields") || !event.at("fields").is_object()) return;
            auto target = event.value("target", "");
            auto what = event.value("what", 0u);
            const auto& fields = event.at("fields");
            if (target == "3") {
                auto reply = self.replies.extract(ExtensionField(fields, "identifier"));
                if (!reply.empty()) reply.mapped()(fields);
            } else if (target == "4" && what == code("wxdc")) {
                const auto id = std::strtoull(ExtensionField(fields, "download").c_str(), nullptr, 10);
                onMain([id] {
                    if (auto* downloads = DownloadList::shared)
                        if (auto* item = downloads->find(id); item && !item->isPrivate && !item->isTor && !item->visit)
                            downloads->cancel(id);
                });
            } else if (target == "2") {
                if (what == code("wxps")) self.showPopup(fields);
                else if (what == code("wxpc")) {
                    if (self.popup && self.popupDetails.value("context", "") == ExtensionField(fields, "context_identifier"))
                        self.closePopup(false);
                } else if (what == code("wxno")) {
                    // Not from inside the engine's call: an answer goes back to it.
                    onMain([fields, alive = std::weak_ptr(self.alive), &self] { if (!alive.expired()) self.desk->notify(fields); });
                } else self.refreshActions();
            } else if (target == "1" && what == code("wxct")) {
                // An extension changed a container (Containers.cpp). Not from
                // inside the engine: tabs may close.
                const auto id = fields.find("container");
                const auto number = id != fields.end() && id->is_array() && !id->empty() && id->front().is_number_integer() ? id->front().get<int64_t>() : 0;
                if (number > 0 && number <= UINT32_MAX)
                    onMain([event = ExtensionField(fields, "event"), number] {
                        if (Application::shared && Application::shared->containers) Application::shared->containers->changed(event, uint32_t(number));
                    });
            } else if (target == "1" || target == "5") { // 5: what an extension asks the person for
                // At once: its question may be open, which holds up what comes later.
                if (what == code("wepc")) return self.rights->cancelled(ExtensionField(fields, "identifier"));
                // Not from inside the engine's call: tabs and pages come and go.
                onMain([what, fields, alive = std::weak_ptr(self.alive), &self] {
                    if (alive.expired()) return;
                    if (what == code("wbcm")) self.commands->run(fields);
                    else if (what == code("wepr")) self.rights->ask(fields);
                    else if (what == code("wxpv")) {
                        SetExtensionPrivacyValues(ExtensionField(fields, "regular"), ExtensionField(fields, "private"));
                        self.app.applyPreferences();
                        self.app.applyTracking();
                        self.app.setBlocker();
                        refreshPreferences();
                    } else if (what == code("wexn")) self.leaveExtension(ExtensionField(fields, "page_identifier"), ExtensionField(fields, "url"));
                });
            }
        } catch (const std::exception& error) {
            // Never unwind across the WebKit DLL boundary.
            self.status = wide(error.what());
            self.redraw();
        }
    }

    void discard(const json& prepared)
    {
        auto token = ExtensionField(prepared, "token");
        if (!token.empty()) call({ { "op", "discard" }, { "token", token } });
    }

    void startNext(size_t index)
    {
        while (index < entries.size() && !entries[index].enabled) ++index;
        if (index < entries.size()) {
            restore(entries[index], [this, index](std::string error) {
                if (!error.empty()) failures[entries[index].identifier] = std::move(error);
                startNext(index + 1);
            });
            return;
        }
        starting = false;
        // Those installed before there were updates (#900): nobody has
        // chosen yet, and the other platforms look for them by themselves.
        for (auto& entry : entries) {
            std::string error;
            if (!entry.source.empty() && !entry.autoUpdate && !entry.checked
                && catalog.Modify(entry.identifier, [](InstalledExtension& record) { record.autoUpdate = true; }, error)) entry.autoUpdate = true;
        }
        tabsGo();
        redraw();
    }

    // Tabs that are shown now wait for the extensions, but not for ever.
    void tabsWait()
    {
        waited = false;
        if (waitTimer) KillTimer(nullptr, waitTimer);
        waitTimer = SetTimer(nullptr, 0, 20000, [](HWND, UINT, UINT_PTR timer, DWORD) {
            KillTimer(nullptr, timer);
            auto* app = Application::shared;
            if (!app || !app->extensions || app->extensions->m_impl->waitTimer != timer) return;
            app->extensions->m_impl->waitTimer = 0;
            app->extensions->m_impl->tabsGo();
        });
    }

    // The tabs that waited for the extensions load now.
    void tabsGo()
    {
        if (waitTimer) KillTimer(nullptr, std::exchange(waitTimer, 0));
        waited = true;
        for (const auto& window : app.windows) {
            if (window->privateMode || window->closing) continue;
            sync(*window);
            for (const auto& tab : window->tabs) tab->extensionsReady();
        }
    }

    void restore(const InstalledExtension& entry, Done done)
    {
        call({ { "op", "prepare" }, { "path", utf8(catalog.PackagePath(entry).wstring()) } },
            [this, entry, done](const json& prepared) {
                try {
                    auto snapshot = RestoreExtensionArchive(prepared, root, entry);
                    snapshot.entry.permissions = withoutWithheld(std::move(snapshot.entry.permissions));
                    call(snapshot.LoadRequest("startup"), [this, entry, done](const json& reply) {
                        if (!ExtensionReplySucceeded(reply)) return done(ExtensionReplyError(reply));
                        ran(entry.identifier, true);
                        bases[entry.identifier] = ExtensionField(reply, "base_url");
                        sidebars.loaded(entry.identifier, entry.name, reply);
                        failures.erase(entry.identifier);
                        done({});
                    });
                } catch (const std::exception& error) {
                    discard(prepared);
                    done(error.what());
                }
            });
    }

    void stop(const InstalledExtension& entry, Done done)
    {
        if (!running.contains(entry.identifier)) return done({});
        closePopup();
        call({ { "op", "unload" }, { "extension", entry.identifier } }, [this, entry, done](const json& reply) {
            if (!ExtensionReplySucceeded(reply)) return done(ExtensionReplyError(reply));
            ran(entry.identifier, false);
            done({});
        });
    }

    const InstalledExtension* selected() const
    {
        if (!manager) return nullptr;
        auto index = SendDlgItemMessageW(manager, listID, LB_GETCURSEL, 0, 0);
        return index >= 0 && size_t(index) < entries.size() ? &entries[index] : nullptr;
    }

    void details()
    {
        auto* entry = selected();
        auto available = ready && !busy && !starting;
        setEmptyText(GetDlgItem(manager, listID), available ? L"No extensions installed" : L"");
        bool enabled = entry && running.contains(entry->identifier);
        EnableWindow(GetDlgItem(manager, installID), available);
        EnableWindow(GetDlgItem(manager, developerID), available);
        EnableWindow(GetDlgItem(manager, enableID), available && entry);
        EnableWindow(GetDlgItem(manager, updateID), available && enabled);
        EnableWindow(GetDlgItem(manager, accessID), available && enabled);
        SetDlgItemTextW(manager, updateID, entry && waiting.contains(entry->identifier) ? L"Review &update…" : L"&Update from file…");
        const bool stores = std::ranges::any_of(entries, [](const auto& one) { return !one.source.empty(); });
        EnableWindow(GetDlgItem(manager, checkID), available && stores && !checking);
        ShowWindow(GetDlgItem(manager, automaticID), entry && !entry->source.empty() ? SW_SHOW : SW_HIDE);
        EnableWindow(GetDlgItem(manager, automaticID), available);
        CheckDlgButton(manager, automaticID, entry && entry->autoUpdate ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(manager, removeID), available && entry);
        EnableWindow(GetDlgItem(manager, linkID), available);
        EnableWindow(GetDlgItem(manager, IDCANCEL), !busy || (download && !*download));
        SetDlgItemTextW(manager, IDCANCEL, download ? L"Cancel" : L"Close");
        SetDlgItemTextW(manager, enableID, entry && entry->enabled ? L"&Disable" : L"&Enable");
        SetDlgItemTextW(manager, detailsID, entry ? access(*entry).c_str() :
            L"Open an extension’s page in the Chrome Web Store or on Firefox Add-ons and choose Install Extension, or choose an XPI, CRX3 or ZIP file here. Summit checks its signature and shows the access it requests before you decide whether to install it.");
        auto note = status;
        if (starting) note = L"Checking installed packages…";
        if (note.empty() && checking) note = L"Looking for updates…";
        if (note.empty() && entry && !entry->blockReason.empty()) note = L"Summit turned this extension off. " + wide(entry->blockReason);
        if (note.empty() && entry && told.contains(entry->identifier)) note = told.at(entry->identifier);
        if (note.empty() && entry && waiting.contains(entry->identifier))
            note = L"Version " + line(waiting.at(entry->identifier)->newVersion) + L" asks for more access. Choose Review update to see it.";
        if (note.empty() && entry && failures.contains(entry->identifier))
            note = L"Could not start this extension. " + wide(failures.at(entry->identifier));
        if (note.empty() && entry && failedUpdates.contains(entry->identifier))
            note = L"The last update could not be installed. " + wide(failedUpdates.at(entry->identifier));
        if (note.empty() && entry && !enabled)
            note = L"Enable this extension to run it or update it from a file.";
        if (note.empty()) note = L"Extensions run only in regular windows. Reload open tabs after making changes.";
        SetDlgItemTextW(manager, statusID, note.c_str());
        CheckDlgButton(manager, developerID, app.profile.extensionDeveloperMode ? BST_CHECKED : BST_UNCHECKED);
    }

    void redraw(const std::string& select = {})
    {
        if (!manager) return;
        HWND list = GetDlgItem(manager, listID);
        auto index = SendMessageW(list, LB_GETCURSEL, 0, 0);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        LONG extent = 0;
        auto dc = GetDC(list);
        auto previous = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(list, WM_GETFONT, 0, 0)));
        for (size_t i = 0; i < entries.size(); ++i) {
            const auto& entry = entries[i];
            if (entry.identifier == select) index = i;
            std::wstring text = running.contains(entry.identifier) ? L"On   " : entry.enabled ? L"Stopped   " : L"Off   ";
            text += line(entry.name);
            SIZE size {};
            GetTextExtentPoint32W(dc, text.c_str(), int(text.size()), &size);
            extent = std::max(extent, size.cx + 12);
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        }
        SelectObject(dc, previous);
        ReleaseDC(list, dc);
        SendMessageW(list, LB_SETHORIZONTALEXTENT, extent, 0);
        if (!entries.empty())
            SendMessageW(list, LB_SETCURSEL, std::clamp<LRESULT>(index, 0, entries.size() - 1), 0);
        details();
    }

    void finish(std::wstring message = {}, std::string id = {})
    {
        busy = false;
        const bool quiet = std::exchange(silent, false);
        staged.reset();
        updating.reset();
        current.reset();
        storeIdentity.clear();
        if (!found.empty())
            onMain([this, alive = std::weak_ptr<bool>(alive)] { if (!alive.expired()) nextUpdate(); });
        std::string error;
        if (!catalog.Load(entries, error)) {
            ready = false;
            message = wide(error);
        }
        watchIdle(); // one just installed is in the list only now
        status = std::move(message);
        redraw(id);
        for (const auto& window : app.windows) {
            sync(*window);
            for (const auto& tab : window->tabs) if (tab->storeOffer) offer(*tab);
        }
        // An update that came by itself leaves the keyboard where it is.
        if (manager && !quiet && IsWindowEnabled(GetDlgItem(manager, listID)))
            SetFocus(GetDlgItem(manager, entries.empty() ? installID : listID));
    }

    void fail(const std::string& reason)
    {
        if (silent) {
            const auto name = updating ? updating->name : std::string();
            if (updating) failedUpdates[updating->identifier] = reason;
            return finish(line(name) + L" was not updated. " + wide(reason));
        }
        finish(wide(reason));
        if (manager)
            showMessage(manager, wide(reason).c_str(), L"Summit extensions", MB_OK | MB_ICONWARNING);
    }

    void recover(InstalledExtension prior, std::string reason)
    {
        restore(prior, [this, prior, reason](std::string error) {
            if (!error.empty()) {
                failures[prior.identifier] = error;
                return fail(reason + " The previous version could not start. " + error);
            }
            fail(reason + " The previous version is running.");
        });
    }

    void apply(ExtensionArchiveReview review, std::optional<ExtensionUpdateGrants> grants)
    {
        auto load = review.LoadRequest(grants ? "extensionUpdate" : "approved", grants ? &*grants : nullptr);
        // Without userScripts too, which has a switch of its own (#446).
        load["permissions"] = withoutWithheld(grants ? grants->permissions : ExtensionStartupPermissions(review.entry.permissions));
        call(std::move(load), [this, entry = review.entry](const json& reply) {
            if (!ExtensionReplySucceeded(reply)) {
                if (updating) return recover(*updating, ExtensionReplyError(reply));
                return fail(ExtensionReplyError(reply));
            }
            ran(entry.identifier, true);
            bases[entry.identifier] = ExtensionField(reply, "base_url");
            sidebars.loaded(entry.identifier, entry.name, reply);
            std::string error;
            auto kept = entry;
            // From a store, updates come from there too, unless turned off.
            kept.autoUpdate = updating ? updating->autoUpdate : !entry.source.empty();
            if (updating) kept.checked = updating->checked;
            bool saved = updating ? catalog.Replace(*staged, kept, error) : catalog.Install(*staged, kept, error);
            if (!saved) {
                return stop(entry, [this, error](std::string problem) {
                    if (!problem.empty()) return fail(error + " Restart Summit to stop the unsaved version.");
                    if (updating) return recover(*updating, error);
                    fail(error);
                });
            }
            failures.erase(entry.identifier);
            expectRules(entry);
            waiting.erase(entry.identifier);
            failedUpdates.erase(entry.identifier);
            // User scripts have a switch of their own, off at first.
            const bool scripts = !updating && std::ranges::find(entry.permissions, "userScripts") != entry.permissions.end();
            if (scripts) rights->setUserScripts(entry.identifier, false);
            auto message = updating && silent ? line(entry.name) + L" was updated to version " + line(entry.version) + L". Reload open tabs to use it." : updating ? L"Updated. Reload open tabs to use this version." : scripts ? L"Installed. Reload open tabs to use the extension. It runs user scripts only after you allow them under Access."
                : L"Installed. Reload open tabs to use the extension.";
            if (updating && !catalog.RemovePackage(updating->package, error))
                return finish(L"Updated. Could not delete the previous package. " + wide(error), entry.identifier);
            finish(message, entry.identifier);
        });
    }

    void reviewPackage(const json& prepared)
    {
        ExtensionArchiveReview review;
        try {
            review = ReviewExtensionArchive(prepared, staged->Path(), root, app.profile.extensionDeveloperMode && storeIdentity.empty(),
                entries, updating ? &*updating : nullptr);
            if (!storeIdentity.empty() && review.entry.identifier != storeIdentity)
                throw std::runtime_error("The store sent a package of another extension.");
        } catch (const std::exception& problem) {
            discard(prepared);
            return fail(problem.what());
        }
        if (silent) {
            // As on the other platforms: only what asks for nothing new.
            if (!ExtensionAccessBeyond(*updating, review.entry.permissions, review.entry.origins).empty()) {
                discard(prepared);
                const auto name = line(updating->name);
                waiting[updating->identifier] = std::exchange(current, nullptr);
                waiting[updating->identifier]->package = std::move(staged);
                finish();
                for (const auto& window : app.windows)
                    if (!window->privateMode && !window->closing && window->hwnd == GetForegroundWindow())
                        window->showToast(L"The new version of " + name + L" asks for more access.", L"Review…", [this, id = window->id] {
                            for (const auto& window : app.windows) if (window->id == id) return manage(*window);
                        });
                return;
            }
        } else if (!manager || !confirm(manager, review, updating ? &*updating : nullptr)) {
            discard(prepared);
            // It can still be reviewed later.
            if (current) {
                current->package = std::move(staged);
                waiting[updating->identifier] = std::exchange(current, nullptr);
            }
            return finish(L"Cancelled. No changes were made.");
        }
        status = L"Starting the extension…";
        details();
        if (!updating) return apply(std::move(review), {});
        if (!silent) return replace(review, prepared);
        // It may save what it holds, as on the other platforms.
        call({ { "op", "extensionsChanged" }, { "event", "update_available" }, { "extension", review.entry.identifier },
            { "json", json { { "version", review.entry.version } }.dump() } });
        std::thread([this, alive = std::weak_ptr<bool>(alive), review = std::move(review), prepared] {
            Sleep(3000);
            onMain([this, alive, review, prepared] { if (!alive.expired()) replace(review, prepared); });
        }).detach();
    }

    // The new version in place of the running one, with the access it had.
    void replace(const ExtensionArchiveReview& review, const json& prepared)
    {
        call({ { "op", "setHostAccess" }, { "extension", updating->identifier }, { "changes", "{}" } },
            [this, review, prepared](const json& accessReply) {
                if (!ExtensionReplySucceeded(accessReply)) {
                    discard(prepared);
                    return fail(ExtensionReplyError(accessReply));
                }
                auto grants = ExtensionGrantsForUpdate(*updating, review.entry.permissions, review.entry.origins,
                    ExtensionGrantedSites(ExtensionField(accessReply, "json")));
                stop(*updating, [this, review, grants, prepared](std::string error) {
                    if (!error.empty()) {
                        discard(prepared);
                        return fail(error);
                    }
                    apply(review, grants);
                });
            });
    }

    // ---- Updates from the stores (#900) ----

    // manual: the person asked; every one, also those not due yet.
    void round(bool manual)
    {
        if (!ready || starting || busy || checking || !found.empty() || (!manual && ScheduledConnectionsWait())) return;
        const auto now = int64_t(std::time(nullptr));
        fetchList(now);
        auto checks = std::make_shared<std::vector<std::shared_ptr<ExtensionUpdateCheck>>>();
        const bool allowed = OwnConnectionAllowed("extension-updates");
        for (const auto& entry : entries) {
            if (!allowed || !running.contains(entry.identifier) || entry.source.empty() || waiting.contains(entry.identifier)) continue;
            if (!manual && (!entry.autoUpdate || !UpdateCheckDue(entry.checked, now))) continue;
            auto check = std::make_shared<ExtensionUpdateCheck>();
            check->identifier = entry.identifier;
            check->source = entry.source;
            check->version = entry.version;
            checks->push_back(std::move(check));
        }
        if (checks->empty()) {
            if (manual) {
                status = !allowed ? wide(OwnConnectionOffText("extension-updates"))
                    : waiting.empty() ? L"No running extension comes from the Chrome Web Store or Firefox Add-ons." : L"";
                details();
            }
            return;
        }
        checking = true;
        status.clear();
        if (manager) details();
        std::thread([this, manual, checks, catalog = catalog, folder = root / "Downloads", stop = stopping, alive = std::weak_ptr<bool>(alive)] {
            for (const auto& check : *checks)
                if (!*stop) CheckExtensionStoreUpdate(*check, catalog, folder, *stop);
            onMain([this, manual, checks, alive] {
                if (!alive.expired()) checked(manual, *checks);
            });
        }).detach();
    }

    void checked(bool manual, const std::vector<std::shared_ptr<ExtensionUpdateCheck>>& checks)
    {
        checking = false;
        const auto now = int64_t(std::time(nullptr));
        size_t failed = 0;
        for (const auto& check : checks) {
            const auto entry = std::ranges::find(entries, check->identifier, &InstalledExtension::identifier);
            if (entry == entries.end()) continue;
            std::string error;
            if (catalog.Modify(entry->identifier, [now](InstalledExtension& record) { record.checked = now; }, error)) entry->checked = now;
            if (!check->error.empty()) ++failed;
            if (check->verdict == "malware" || check->verdict == "disabled")
                told[entry->identifier] = check->verdict == "malware" ? L"The Chrome Web Store marks this extension as malware. Remove it."
                    : L"Mozilla has disabled this extension on Firefox Add-ons. Remove it unless you are sure it is safe.";
            else told.erase(entry->identifier);
            if (check->package) found.push_back({ check->identifier, check });
        }
        if (manual && found.empty())
            status = failed ? L"Some extensions could not be checked for updates." : L"All extensions are up to date.";
        if (manager) details();
        nextUpdate();
    }

    void nextUpdate()
    {
        // The person's own work in the manager goes first; the next one
        // starts when it is done (finish).
        if (busy || found.empty()) return;
        auto next = std::move(found.front());
        found.erase(found.begin());
        const auto entry = std::ranges::find(entries, next.identifier, &InstalledExtension::identifier);
        if (entry == entries.end() || !running.contains(next.identifier)) return nextUpdate();
        update(*entry, next.check, true);
    }

    void update(InstalledExtension entry, std::shared_ptr<ExtensionUpdateCheck> check, bool quiet)
    {
        busy = true;
        silent = quiet;
        updating = std::move(entry);
        storeIdentity = updating->identifier;
        staged = std::move(check->package);
        current = std::move(check);
        status = L"Updating " + line(updating->name) + L"…";
        if (manager) details();
        call({ { "op", "prepare" }, { "path", utf8(staged->Path().wstring()) } },
            [this](const json& reply) { reviewPackage(reply); });
    }

    // Summit's list of malicious extensions: one that is on it stops, and
    // does not start again (RestoreExtensionArchive).
    void fetchList(int64_t now)
    {
        if (fetchingList || entries.empty() || ScheduledConnectionsWait() || !OwnConnectionAllowed("extension-blocklist")
            || !ExtensionBlocklistDue(root, now)) return;
        fetchingList = true;
        std::thread([this, root = root, stop = stopping, alive = std::weak_ptr<bool>(alive)] {
            std::string text, error;
            const bool saved = FetchExtensionBlocklist(root, *stop, text, error) && SaveExtensionBlocklist(root, text, error);
            onMain([this, saved, alive] {
                if (alive.expired()) return;
                fetchingList = false;
                if (saved) stopListed();
            });
        }).detach();
    }

    void stopListed()
    {
        const auto list = LoadExtensionBlocklist(root);
        for (const auto& entry : entries) {
            const auto listed = list.find(entry.identifier);
            if (listed == list.end() || entry.blockOverridden || !running.contains(entry.identifier)) continue;
            stop(entry, [this, entry, why = ExtensionBlocklistReason(listed->second)](std::string error) {
                if (!error.empty()) return;
                catalog.Modify(entry.identifier, [&why](InstalledExtension& record) { record.blockReason = why; record.enabled = false; }, error);
                catalog.Load(entries, error);
                redraw();
                for (const auto& window : app.windows)
                    if (!window->privateMode && !window->closing && window->hwnd == GetForegroundWindow())
                        window->showToast(L"Summit turned off " + line(entry.name) + L": it is on a list of malicious extensions.");
            });
            return onMain([this, alive = std::weak_ptr<bool>(alive)] { if (!alive.expired()) stopListed(); });
        }
    }

    void setAutomatic(const InstalledExtension& entry)
    {
        const bool on = IsDlgButtonChecked(manager, automaticID) == BST_CHECKED;
        std::string error;
        // A choice was made: startNext does not make it again.
        if (!catalog.Modify(entry.identifier, [on](InstalledExtension& record) { record.autoUpdate = on; if (!record.checked) record.checked = 1; }, error))
            status = wide(error);
        const auto id = entry.identifier;
        catalog.Load(entries, error);
        redraw(id);
    }

    void choose(bool update)
    {
        if (update && (!selected() || !running.contains(selected()->identifier))) return;
        if (update)
            if (auto ready = waiting.extract(selected()->identifier); !ready.empty()) return this->update(*selected(), ready.mapped(), false);
        std::wstring path(32768, L'\0');
        OPENFILENAMEW file { sizeof(file) };
        file.hwndOwner = manager;
        file.lpstrTitle = update ? L"Choose an extension update" : L"Install an extension";
        file.lpstrFilter = L"Extension packages (*.xpi; *.crx; *.zip)\0*.xpi;*.crx;*.zip\0";
        file.lpstrFile = path.data();
        file.nMaxFile = DWORD(path.size());
        file.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        if (!GetOpenFileNameW(&file)) return;
        if (update) updating = *selected();
        stage(path.c_str());
    }

    void stage(const fs::path& package)
    {
        busy = true;
        status = L"Checking the extension package…";
        details();
        if (!SetTimer(manager, stageTimer, 50, nullptr)) return fail("Could not start the package check.");
        future = std::async(std::launch::async, [catalog = catalog, source = package] {
            Import result;
            result.staged = catalog.Stage(source, result.error);
            return result;
        });
    }

    void fetch(const ExtensionStoreItem& item)
    {
        busy = true;
        download = std::make_shared<std::atomic<bool>>(false);
        status = L"Downloading the extension…";
        details();
        if (!SetTimer(manager, stageTimer, 50, nullptr)) {
            download.reset();
            return fail("Could not start the download.");
        }
        future = std::async(std::launch::async, [catalog = catalog, folder = root / "Downloads", item, cancelled = download] {
            Import result;
            result.staged = DownloadStoreExtension(item, folder, catalog, *cancelled, result.identity, result.error);
            return result;
        });
    }

    void fromLink()
    {
        std::optional<ExtensionStoreItem> item;
        const auto done = askForm(manager, L"Install from a store", {
            { L"Address of the extension’s page in the Chrome Web Store or on Firefox Add-ons", L"", L"https://chromewebstore.google.com/detail/…" } }, L"Download", {}, nullptr,
            [&item](const std::vector<std::wstring>& values) -> FormProblem {
                auto address = Trim(utf8(values[0]));
                if (address.find("://") == address.npos) address = "https://" + address;
                item = ParseExtensionStoreURL(address);
                if (item) return {};
                return { 0, L"This is not the page of an extension in one of the two stores." };
            });
        if (done && item && manager) fetch(*item);
    }

    void stagedPackage()
    {
        if (!future.valid() || future.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        KillTimer(manager, stageTimer);
        auto result = future.get();
        if (const auto cancelled = std::exchange(download, nullptr); cancelled && *cancelled)
            return finish(L"Cancelled. No changes were made.");
        storeIdentity = std::move(result.identity);
        if (busy) {
            status = L"Checking the extension package…";
            details();
        }
        if (!result.staged) return fail(result.error);
        staged = std::move(result.staged);
        call({ { "op", "prepare" }, { "path", utf8(staged->Path().wstring()) } },
            [this](const json& reply) { reviewPackage(reply); });
    }

    void toggle(InstalledExtension entry)
    {
        busy = true;
        status = entry.enabled ? L"Stopping…" : L"Rechecking the installed package…";
        details();
        if (entry.enabled) {
            stop(entry, [this, entry](std::string error) {
                if (!error.empty()) return fail(error);
                if (!catalog.SetEnabled(entry.identifier, false, error)) return recover(entry, error);
                failures.erase(entry.identifier);
                finish(L"Disabled. Reload open tabs to clear existing page changes.");
            });
        } else {
            restore(entry, [this, entry](std::string error) {
                if (!error.empty()) return fail(error);
                if (!catalog.SetEnabled(entry.identifier, true, error))
                    return stop(entry, [this, error](std::string) { fail(error); });
                expectRules(entry);
                finish(L"Enabled. Reload open tabs to use the extension.");
            });
        }
    }

    void remove(InstalledExtension entry)
    {
        auto question = L"Remove " + line(entry.name) + L" and delete its saved settings?";
        if (showMessage(manager, question.c_str(), L"Remove extension", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION, L"&Remove", L"Cancel") != IDYES)
            return;
        busy = true;
        status = L"Removing the extension and its data…";
        details();
        stop(entry, [this, entry](std::string error) {
            if (!error.empty()) return fail(error);
            if (!catalog.Forget(entry.identifier, error)) {
                if (entry.enabled) return recover(entry, error);
                return fail(error);
            }
            failures.erase(entry.identifier);
            failedUpdates.erase(entry.identifier);
            waiting.erase(entry.identifier);
            told.erase(entry.identifier);
            rights->forget(entry.identifier);
            call({ { "op", "removeData" }, { "extension", entry.identifier },
                    { "package", utf8(catalog.PackagePath(entry).wstring()) } }, [this, entry](const json& reply) {
                std::string error;
                if (!catalog.RemovePackage(entry.package, error)) return fail("Could not delete the package. " + error);
                if (!ExtensionReplySucceeded(reply)) return fail("Removed. Some extension data could not be deleted.");
                finish(L"Removed. Reload open tabs to clear existing page changes.");
            });
        });
    }

    void developer()
    {
        bool enable = IsDlgButtonChecked(manager, developerID) == BST_CHECKED;
        if (enable && showMessage(manager,
            L"Unsigned packages have no verified store publisher. An extension can read or change data on sites you allow.\n\n"
            L"Allow local development packages in this profile?", L"Extension developer mode",
            MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING, L"&Allow", L"Cancel") != IDYES)
            enable = false;
        app.profile.extensionDeveloperMode = enable;
        app.schedule();
        status.clear();
        details();
    }

    // What it may do now, each to be taken back (#946).
    struct AccessList {
        Impl& self;
        InstalledExtension entry;
        std::vector<ExtensionAccess::Item> items;
        HWND hwnd = nullptr;
        std::shared_ptr<bool> alive = std::make_shared<bool>(true);

        void fill()
        {
            self.rights->list(entry.identifier, entry.permissions, [this, alive = std::weak_ptr<bool>(alive)](std::optional<ExtensionAccess::State> now) {
                if (alive.expired() || !hwnd) return;
                auto state = std::move(now).value_or(ExtensionAccess::State());
                items = std::move(state.items);
                const auto scripts = GetDlgItem(hwnd, userScriptsID);
                ShowWindow(scripts, state.userScripts ? SW_SHOW : SW_HIDE);
                EnableWindow(scripts, state.userScripts.has_value());
                CheckDlgButton(hwnd, userScriptsID, state.userScripts.value_or(false) ? BST_CHECKED : BST_UNCHECKED);
                const auto list = GetDlgItem(hwnd, itemsID);
                const auto index = std::max<LRESULT>(SendMessageW(list, LB_GETCURSEL, 0, 0), 0);
                SendMessageW(list, LB_RESETCONTENT, 0, 0);
                for (const auto& item : items) SendMessageW(list, LB_ADDSTRING, 0, LPARAM(item.text.c_str()));
                if (items.empty()) SendMessageW(list, LB_ADDSTRING, 0, LPARAM(L"Nothing beyond the permissions it was installed with"));
                else SendMessageW(list, LB_SETCURSEL, std::min<LRESULT>(index, items.size() - 1), 0);
                if (items.empty() && GetFocus() == GetDlgItem(hwnd, takeBackID)) SendMessageW(hwnd, WM_NEXTDLGCTL, WPARAM(GetDlgItem(hwnd, IDCANCEL)), TRUE);
                EnableWindow(GetDlgItem(hwnd, takeBackID), !items.empty());
            });
        }

        static INT_PTR CALLBACK dialog(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
        {
            auto* list = reinterpret_cast<AccessList*>(GetWindowLongPtrW(hwnd, DWLP_USER));
            if (msg == WM_INITDIALOG) {
                list = reinterpret_cast<AccessList*>(l);
                SetWindowLongPtrW(hwnd, DWLP_USER, l);
                list->hwnd = hwnd;
                SetWindowTextW(hwnd, (L"Access of " + line(list->entry.name)).c_str());
                followTheme(hwnd);
                list->fill();
                return TRUE;
            }
            if (!list || msg != WM_COMMAND) return FALSE;
            if (LOWORD(w) == IDCANCEL) {
                list->hwnd = nullptr;
                EndDialog(hwnd, 0);
                return TRUE;
            }
            const auto changed = [list, alive = std::weak_ptr<bool>(list->alive)](bool ok) {
                if (alive.expired() || !list->hwnd) return;
                if (!ok) showMessage(list->hwnd, L"This could not be changed.", L"Extensions", MB_ICONWARNING);
                list->fill();
            };
            if (LOWORD(w) == userScriptsID) {
                list->self.rights->setUserScripts(list->entry.identifier, IsDlgButtonChecked(hwnd, userScriptsID) == BST_CHECKED, changed);
                return TRUE;
            }
            const auto index = SendDlgItemMessageW(hwnd, itemsID, LB_GETCURSEL, 0, 0);
            if (LOWORD(w) != takeBackID || index < 0 || size_t(index) >= list->items.size()) return FALSE;
            EnableWindow(GetDlgItem(hwnd, takeBackID), FALSE);
            list->self.rights->takeBack(list->entry.identifier, list->items[index], changed);
            return TRUE;
        }
    };

    void showAccess(const InstalledExtension& entry)
    {
        AccessList list { *this, entry };
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(accessDialogID), manager, AccessList::dialog, reinterpret_cast<LPARAM>(&list));
    }

    static INT_PTR CALLBACK dialog(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
    {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<Impl*>(l);
            SetWindowLongPtrW(hwnd, DWLP_USER, l);
            self->manager = hwnd;
            followTheme(hwnd);
            self->redraw();
            const auto package = std::exchange(self->given, {});
            const auto item = std::exchange(self->wanted, std::nullopt);
            if (!package.empty() || item) {
                if (!self->ready || self->busy || self->starting) self->fail(self->busy ? "Another extension is being installed. Try again in a moment." : "Extensions are still starting. Try again in a moment.");
                else if (item) self->fetch(*item);
                else self->stage(package);
            }
            return TRUE;
        }
        if (!self) return FALSE;
        try {
            if (msg == WM_DESTROY) self->manager = nullptr;
            if (msg == WM_TIMER && w == stageTimer) {
                self->stagedPackage();
                return TRUE;
            }
            if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
                if (self->download) {
                    *self->download = true;
                    self->status = L"Cancelling…";
                    self->details();
                } else if (!self->busy) EndDialog(hwnd, 0);
                return TRUE;
            }
            if (msg != WM_COMMAND || !self->ready || self->busy || self->starting) return FALSE;
            auto* entry = self->selected();
            switch (LOWORD(w)) {
            case listID:
                if (HIWORD(w) != LBN_SELCHANGE) return FALSE;
                self->status.clear();
                self->details();
                break;
            case installID: self->choose(false); break;
            case linkID: self->fromLink(); break;
            case enableID: if (entry) self->toggle(*entry); break;
            case updateID: self->choose(true); break;
            case removeID: if (entry) self->remove(*entry); break;
            case developerID: self->developer(); break;
            case automaticID: if (entry) self->setAutomatic(*entry); break;
            case checkID: self->round(true); break;
            case accessID: if (entry) self->showAccess(*entry); break;
            default: return FALSE;
            }
        } catch (const std::exception& error) {
            KillTimer(hwnd, stageTimer);
            self->fail(error.what());
        }
        return TRUE;
    }

    std::string page(const Window& window) const
    {
        auto* active = window.tab();
        return active && active->page && !active->unrecorded() ? std::to_string(WKSummitExtensionsPageIdentifier(active->page)) : "0";
    }

    Window* find(HWND hwnd)
    {
        for (const auto& window : app.windows) {
            if (window->hwnd == hwnd && !window->privateMode && !window->closing) return window.get();
        }
        return nullptr;
    }

    void refresh(Window& window, std::function<void()> then = {})
    {
        auto owner = window.hwnd;
        auto active = page(window);
        if (running.empty() || active == "0") {
            actions.erase(owner);
            return;
        }
        call({ { "op", "actions" }, { "window", windowID(owner) } }, [this, owner, active, then = std::move(then)](const json& reply) {
            auto* window = find(owner);
            if (!window || active != page(*window)) return;
            auto& list = actions[owner];
            list.clear();
            if (!ExtensionReplySucceeded(reply) || !reply.contains("action")) return;
            for (const auto& message : reply.at("action")) {
                if (!message.contains("fields")) continue;
                const auto& fields = message.at("fields");
                auto extension = ExtensionField(fields, "extension_identifier");
                auto id = ExtensionField(fields, "page_identifier");
                if (!running.contains(extension) || active != id || !flag(fields, "shown", true)) continue;
                auto label = line(ExtensionField(fields, "title"));
                if (label.empty()) label = line(ExtensionField(fields, "name"));
                auto badge = line(ExtensionField(fields, "badge"));
                if (!badge.empty()) label += L"  [" + badge + L"]";
                for (size_t i = 0; (i = label.find(L'&', i)) != label.npos; i += 2) label.insert(i, 1, L'&');
                list.push_back({ extension, ExtensionField(fields, "load_identifier"), id, label,
                    flag(fields, "enabled"), flag(fields, "page_action") });
            }
            if (then) then();
        });
    }

    void watchIdle()
    {
        desk->watchIdle(std::ranges::any_of(entries, [this](const auto& entry) {
            return running.contains(entry.identifier) && std::ranges::find(entry.permissions, "idle") != entry.permissions.end();
        }));
    }

    void ran(const std::string& identifier, bool runs)
    {
        if (runs) {
            running.insert(identifier);
            if (const auto rules = awaited.find(identifier); rules != awaited.end() && !rules->second.clock) rules->second.clock.emplace(int64_t(GetTickCount64()));
        } else {
            running.erase(identifier);
            bases.erase(identifier);
            desk->forget(identifier);
            sidebars.unloaded(identifier);
        }
        watchIdle();
        commands->refreshKeys(refreshPreferences);
    }

    // A page made for an extension went to a web page: an ordinary one shows it.
    void leaveExtension(const std::string& id, const std::string& url)
    {
        if (popupView && std::to_string(WKSummitExtensionsPageIdentifier(WKViewGetPage(popupView.get()))) == id) {
            auto* owner = find(GetWindow(popup, GW_OWNER));
            closePopup();
            if (owner) owner->open({ url });
            return;
        }
        if (sidebars.leave(id, url)) return;
        for (const auto& window : app.windows)
            for (const auto& tab : window->tabs)
                if (tab->page && std::to_string(WKSummitExtensionsPageIdentifier(tab->page)) == id) return tab->navigate(url);
    }

    // The next page is made for this address: true when it is an extension's.
    bool prepare(const std::string& url)
    {
        return ready && call({ { "op", "pageFor" }, { "url", url }, { "purpose", "tab" } }).value("extension", "") != "";
    }

    void refreshActions()
    {
        for (const auto& window : app.windows) {
            if (!window->privateMode && !window->closing) refresh(*window);
        }
    }

    // Pages for the window's tabs that have none, while an extension runs. A
    // few at a time: a page takes milliseconds, and a window can have hundreds
    // of tabs. True when some are left; the window is told again then.
    bool placeholders(Window& window)
    {
        if (running.empty()) {
            for (const auto& tab : window.tabs) tab->dropPlaceholder();
            return false;
        }
        LARGE_INTEGER start, now, frequency;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);
        for (const auto& tab : window.tabs) {
            if (tab->mirror || tab->page || tab->placeholder.page || tab->unrecorded()) continue;
            QueryPerformanceCounter(&now);
            if ((now.QuadPart - start.QuadPart) * 1000 > frequency.QuadPart * placeholderTime) {
                // A timer lets the keyboard, the mouse and painting go first.
                SetTimer(window.hwnd, placeholderTimer, USER_TIMER_MINIMUM, [](HWND hwnd, UINT, UINT_PTR id, DWORD) {
                    KillTimer(hwnd, id);
                    if (!Application::shared || !Application::shared->extensions) return;
                    for (const auto& window : Application::shared->windows)
                        if (window->hwnd == hwnd) return Application::shared->extensions->moreUnloaded(*window);
                });
                return true;
            }
            tab->makePlaceholder();
        }
        return false;
    }

    void sync(Window& window)
    {
        if (!ready || window.privateMode || window.closing || !window.hwnd) return;
        if (entries.empty() && running.empty() && !busy) {
            placeholders(window);
            if (actions.erase(window.hwnd))
                call({ { "op", "setWindowTabs" }, { "window", windowID(window.hwnd) }, { "pages", json::array() } });
            return;
        }
        const bool more = placeholders(window);
        json pages = json::array();
        for (const auto& tab : window.tabs) {
            if (tab->mirror) continue;
            const auto id = tab->extensionID();
            // The unloaded tabs all at once, when each has its page.
            if (!id || (!tab->page && more && tab->toldUnloaded.empty())) continue;
            const auto& record = tab->record;
            if (const auto now = tab->page ? std::string() : std::to_string(id) + "\n" + record.url + "\n" + record.title; now != tab->toldUnloaded) {
                call({ { "op", "setTabDiscarded" }, { "page", std::to_string(id) }, { "discarded", !tab->page }, { "url", record.url }, { "title", record.title } });
                tab->toldUnloaded = now;
            }
            pages.push_back(std::to_string(id));
        }
        for (const auto& tab : window.tabs)
            if (const auto id = tab->extensionID()) {
                const bool on = window.strip.Find(tab->id) && window.strip.Find(tab->id)->pinned;
                if (on == pinned.contains(id)) continue;
                on ? void(pinned.insert(id)) : void(pinned.erase(id));
                call({ { "op", "setTabPinned" }, { "page", std::to_string(id) }, { "pinned", on } });
            }
        // The same tabs in another order: the one that moved, for tabs.onMoved.
        auto moved = json::array();
        if (auto& before = orders[window.hwnd]; before != pages) {
            if (!pages.empty() && before.size() == pages.size()) {
                size_t from = 0, to = pages.size() - 1;
                while (before[from] == pages[from]) ++from;
                while (before[to] == pages[to]) --to;
                const auto shifted = [&](const json& one, const json& other) { return std::equal(one.begin() + from + 1, one.begin() + to + 1, other.begin() + from); };
                if (before[from] == pages[to] && shifted(before, pages)) moved.push_back(pages[to]);
                else if (before[to] == pages[from] && shifted(pages, before)) moved.push_back(pages[from]);
            }
            before = pages;
        }
        const auto active = std::to_string(window.tab() && !window.tab()->unrecorded() ? window.tab()->extensionID() : 0);
        call({ { "op", "setWindowTabs" }, { "window", windowID(window.hwnd) }, { "pages", pages }, { "moved", moved },
            { "active", active }, { "focused", GetForegroundWindow() == window.hwnd } });
        // Report groups in strip order, and only members visible to extensions.
        json groups = json::array();
        std::map<int64_t, size_t> positions;
        for (const auto& tab : window.tabs) {
            const auto page = tab->extensionID();
            const auto* member = page ? window.strip.Find(tab->id) : nullptr;
            if (!member || !member->group) continue;
            const auto [at, added] = positions.emplace(member->group, groups.size());
            if (added) {
                const auto* group = window.strip.FindGroup(member->group);
                groups.push_back({ { "id", std::to_string(group->id) }, { "title", group->title }, { "color", group->color },
                    { "collapsed", group->collapsed }, { "pages", json::array() } });
            }
            groups[at->second]["pages"].push_back(std::to_string(page));
        }
        if (auto& before = reportedGroups[window.hwnd]; before != groups) {
            before = groups;
            call({ { "op", "setWindowTabGroups" }, { "window", windowID(window.hwnd) }, { "groups", groups } });
        }
        const auto look = std::string(window.compact ? "popup/" : "normal/") + (window.fullscreen ? "fullscreen" : IsIconic(window.hwnd) ? "minimized" : IsZoomed(window.hwnd) ? "maximized" : "normal");
        if (auto& told = looks[window.hwnd]; told != look) {
            told = look;
            call({ { "op", "setWindowProperties" }, { "window", windowID(window.hwnd) }, { "type", look.substr(0, look.find('/')) }, { "state", look.substr(look.find('/') + 1) } });
        }
        refresh(window);
    }

    // A package dropped on a window: for the manager when it opens.
    fs::path given;
    std::optional<ExtensionStoreItem> wanted;
    std::shared_ptr<ExtensionUpdateCheck> current; // The update being installed.
    std::map<std::string, std::string> failedUpdates;
    std::map<std::string, std::wstring> told; // A store's own warning.

    void installFromStore(Window& window, const ExtensionStoreItem& item)
    {
        if (window.privateMode) return;
        if (manager) {
            // Another window's page: this one's question comes first.
            SetForegroundWindow(manager);
            if (ready && !busy && !starting) fetch(item);
            return;
        }
        wanted = item;
        manage(window);
        wanted.reset();
    }

    void offer(Tab& tab)
    {
        // Never in the page's own world, where a page could read the secret.
        if (!ready || tab.unrecorded() || tab.window.closing || !tab.page || tab.failed || !ownWorlds()) return;
        const auto show = [&tab](const StoreOffer* offer) {
            tab.storeOffer = offer;
            askWorld(tab, L"summit-store-offer", StoreOfferScript(offer), {});
        };
        const auto url = tab.arrivedURL();
        const auto item = ParseExtensionStoreURL(url);
        if (!item || tab.storeOfferDismissed == url) {
            if (tab.storeOffer) show(nullptr);
            return;
        }
        // The page's own title: the tab's can still be that of the page before,
        // or of Summit's "Page unavailable".
        const auto title = utf8(string(adopt(WKPageCopyTitle(tab.page)).get()));
        if (title.empty()) return; // didChangeTitle comes back here.
        auto name = StoreItemNameFromTitle(title);
        auto identity = item->identifier;
        const bool firefox = item->store == ExtensionStoreItem::Store::Firefox;
        if (firefox) {
            const auto known = firefoxItems.find(identity);
            if (known == firefoxItems.end()) askMozilla(*item);
            if (known != firefoxItems.end() && known->second) {
                if (!known->second->extension) return;
                identity = known->second->identifier;
                if (!known->second->name.empty()) name = known->second->name;
            } else {
                // Until Mozilla answers, the title tells an extension from a
                // theme; an installed one of this name waits for the answer.
                const bool sameName = std::ranges::any_of(entries, [&](const auto& entry) { return !name.empty() && entry.name == name; });
                if (!StoreTitleShowsExtension(title) || (sameName && !firefoxFailed.contains(item->identifier))) return;
                identity.clear();
            }
        }
        const auto installed = std::ranges::find_if(entries, [&](const auto& entry) { return !identity.empty() && entry.identifier == identity; });
        StoreOffer offer;
        offer.item = item->identifier;
        offer.store = firefox ? kFirefoxStoreName : kChromeStoreName;
        offer.installed = installed != entries.end();
        offer.disabled = offer.installed && !installed->enabled;
        offer.name = name.empty() && offer.installed ? installed->name : name;
        if (offerToken.empty()) {
            unsigned char secret[16];
            if (RAND_bytes(secret, sizeof(secret)) != 1) return;
            for (auto byte : secret) {
                offerToken += "0123456789abcdef"[byte >> 4];
                offerToken += "0123456789abcdef"[byte & 15];
            }
        }
        offer.token = offerToken;
        show(&offer);
    }

    void askMozilla(const ExtensionStoreItem& item)
    {
        firefoxItems[item.identifier] = std::nullopt;
        std::thread([this, item, alive = std::weak_ptr<bool>(alive)] {
            FirefoxItem found;
            std::string error;
            const bool known = ResolveFirefoxStoreItem(item, found.identifier, found.name, found.extension, error);
            onMain([this, alive, slug = item.identifier, known, found] {
                if (alive.expired()) return;
                if (known) firefoxItems[slug] = found;
                else firefoxFailed.insert(slug);
                for (const auto& window : app.windows)
                    for (const auto& tab : window->tabs)
                        if (const auto item = ParseExtensionStoreURL(tab->arrivedURL()); item && item->identifier == slug) offer(*tab);
            });
        }).detach();
    }

    void offerChosen(Tab& tab, const std::string& link)
    {
        const auto choice = ParseStoreOfferLink(link);
        if (!choice || offerToken.empty() || choice->token != offerToken || !tab.storeOffer || tab.window.privateMode) return;
        if (choice->action == "dismiss") {
            tab.storeOfferDismissed = tab.arrivedURL();
            offer(tab);
        } else if (choice->action == "manage") manage(tab.window);
        else if (const auto item = ParseExtensionStoreURL(tab.arrivedURL())) installFromStore(tab.window, *item);
    }

    void manage(Window& window)
    {
        if (window.privateMode) return;
        if (manager) {
            SetForegroundWindow(manager);
            return;
        }
        if (ready) status.clear();
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(managerID), window.hwnd, dialog, reinterpret_cast<LPARAM>(this));
    }

    void menu(Window& window)
    {
        if (window.privateMode) return;
        auto owner = window.hwnd;
        auto active = page(window);
        auto menu = CreatePopupMenu();
        if (!menu) return;
        // Replies may arrive while TrackPopupMenuEx runs its nested loop.
        auto list = actions.contains(owner) ? actions.at(owner) : std::vector<Action>{};
        if (list.empty())
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"No actions for this page");
        for (size_t i = 0; i < list.size(); ++i) {
            bool enabled = list[i].enabled && list[i].page == active;
            AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_GRAYED), i + 1, list[i].label.c_str());
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, list.size() + 1, keyed(L"&Manage extensions", "extensions").c_str());
        AppendMenuW(menu, MF_STRING, list.size() + 2, L"&Chrome Web Store");
        AppendMenuW(menu, MF_STRING, list.size() + 3, L"&Firefox Add-ons");
        const size_t choice = trackAtButton(window, menu, ExtensionMenu);
        DestroyMenu(menu);
        if (!choice || !find(owner)) return;
        if (choice == list.size() + 1) return manage(window);
        if (choice > list.size() + 1) return void(window.open({ choice == list.size() + 2 ? kChromeExtensionStore : kFirefoxExtensionStore }));
        if (choice > list.size()) return;
        const auto& action = list[choice - 1];
        if (action.page != page(window) || !running.contains(action.extension)) return;
        // An extension that has reloaded itself meanwhile, as password managers do
        // when they log out, is known by another number.
        refresh(window, [this, owner, action] { activate(owner, action); });
    }

    void activate(HWND owner, const Action& chosen)
    {
        const auto& list = actions[owner];
        const auto now = std::ranges::find_if(list, [&](const Action& each) {
            return each.extension == chosen.extension && each.page == chosen.page && each.pageAction == chosen.pageAction && each.enabled;
        });
        if (now == list.end()) return;
        const auto& action = *now;
        call({ { "op", "activateAction" }, { "extension", action.extension }, { "window", windowID(owner) },
            { "load", action.load }, { "page", action.page }, { "pageAction", action.pageAction } },
            [this, owner](const json& reply) {
                if (find(owner) && !ExtensionReplySucceeded(reply))
                    showMessage(owner, wide(ExtensionReplyError(reply)).c_str(), L"Extension action", MB_ICONWARNING);
            });
    }

    void closePopup(bool notify = true)
    {
        auto hwnd = std::exchange(popup, nullptr);
        if (!hwnd) return;
        auto view = std::move(popupView);
        auto details = std::move(popupDetails);
        // By Escape or its page; a click elsewhere has chosen the focus itself.
        const auto back = GetForegroundWindow() == hwnd ? std::exchange(popupFocus, nullptr) : nullptr;
        if (view) {
            if (notify) call(std::move(details));
            WKViewSetIsInWindow(view.get(), false);
            auto child = WKViewGetWindow(view.get());
            if (IsWindow(child)) DestroyWindow(child);
        }
        if (IsWindow(hwnd)) DestroyWindow(hwnd);
        if (IsWindow(back) && IsWindowVisible(back)) SetFocus(back);
    }

    static constexpr int kPopupEdge = 1; // a line around the page

    // Its size in pixels, under its button and on the screen.
    void updatePopupNotice()
    {
        auto window = popup;
        const auto answer = call({ { "op", "rulesInForce" }, { "extension", popupDetails.at("extension") } });
        if (!popup || popup != window) return;
        const bool preparing = ShowPreparingRules(answer.value("rulesCompiling", false), answer.value("rulesChanging", false), answer.contains("rulesFailed"));
        if (std::exchange(popupPreparing, preparing) == preparing) return;
        placePopup(popupSize);
        ShowWindow(popupNotice, preparing ? SW_SHOWNA : SW_HIDE);
    }

    void placePopup(extensionpopup::Size size)
    {
        popupSize = size;
        MONITORINFO monitor { sizeof(monitor) };
        if (!GetMonitorInfoW(MonitorFromPoint(popupCorner, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const auto& area = monitor.rcWork;
        const auto dpi = GetDpiForWindow(popup);
        const auto pixels = [&](int length) { return LONG((length * dpi + 95) / 96) + 2 * kPopupEdge; };
        const LONG notice = popupPreparing ? pixels(28) : 0;
        const LONG width = std::min(pixels(popupPreparing ? std::max(size.width, 260) : size.width), area.right - area.left);
        const LONG height = std::min(pixels(size.height) + notice, area.bottom - area.top);
        if (notice) SetWindowPos(popupNotice, nullptr, kPopupEdge, kPopupEdge, width - 2 * kPopupEdge, notice, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(popup, nullptr, std::clamp(popupRightwards ? popupCorner.x : popupCorner.x - width, area.left, area.right - width), std::clamp(popupCorner.y, area.top, area.bottom - height),
            width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        if (popupView) SetWindowPos(WKViewGetWindow(popupView.get()), nullptr, kPopupEdge, kPopupEdge + notice, width - 2 * kPopupEdge, height - 2 * kPopupEdge - notice, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(popup, nullptr, TRUE);
    }

    // Answers when the page asks for another size than the last one, however late.
    void followPopup(const std::string& last)
    {
        struct Question { HWND popup; unsigned number; };
        auto values = adopt(WKMutableDictionaryCreate());
        WKDictionarySetItem(values.get(), wkString(L"last").get(), wkString(wide(last)).get());
        WKPageCallAsyncJavaScriptWithoutUserGesture(WKViewGetPage(popupView.get()), wkString(wide(extensionpopup::kFollowSize)).get(), values.get(), nullptr,
            new Question { popup, ++popupAsked }, [](WKTypeRef result, WKErrorRef error, void* data) {
                const std::unique_ptr<Question> question(static_cast<Question*>(data));
                if (error || !result || WKGetTypeID(result) != WKStringGetTypeID() || !IsWindow(question->popup)) return;
                auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(question->popup, GWLP_USERDATA));
                if (!self || self->popup != question->popup || self->popupAsked != question->number) return;
                const auto said = utf8(string(static_cast<WKStringRef>(result)));
                const auto size = json::parse(said, nullptr, false);
                if (!size.is_array() || size.size() != 5 || !std::ranges::all_of(size, [](const auto& each) { return each.is_number_integer() && each >= 0 && each < 1000000; })) return;
                self->placePopup(self->popupFit.next(size[0].get<int>(), size[1].get<int>(), size[2].get<int>(), size[3].get<int>(), size[4].get<int>(), int64_t(GetTickCount64())));
                self->followPopup(said);
            });
    }

    static LRESULT CALLBACK popupProc(HWND hwnd, UINT message, WPARAM w, LPARAM l)
    {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self && self->popup == hwnd) {
            if (message == WM_TIMER && w == 1) {
                self->updatePopupNotice();
                return 0;
            }
            if (message == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            if (message == WM_CLOSE) {
                self->closePopup();
                return 0;
            }
            if (auto* owner = message == WM_ERASEBKGND ? self->find(GetWindow(hwnd, GW_OWNER)) : nullptr) {
                RECT all;
                GetClientRect(hwnd, &all);
                const auto color = owner->colors();
                Painter { reinterpret_cast<HDC>(w) }.fill(all, owner->highContrast ? color.ink : mix(color.bar, color.ink, 22));
                return 1;
            }
        }
        return DefWindowProcW(hwnd, message, w, l);
    }

    void showPopup(const json& fields)
    {
        if (flag(fields, "private_split")) return;
        auto url = ExtensionField(fields, "url");
        auto extension = ExtensionField(fields, "extension_identifier");
        auto context = ExtensionField(fields, "context_identifier");
        auto opener = ExtensionField(fields, "page_identifier");
        if (!running.contains(extension) || context.empty() || url.empty() || opener.empty() || opener == "0") return;
        auto* owner = find(GetForegroundWindow());
        if (!owner || page(*owner) != opener) return;
        closePopup();
        WNDCLASSW type {};
        type.lpfnWndProc = popupProc;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"Summit.ExtensionPopup";
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.style = CS_DROPSHADOW;
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        const auto button = std::ranges::find(owner->buttons, unsigned(ExtensionMenu), &Button::id);
        popupCorner = button == owner->buttons.end() ? POINT { owner->tabRow.right - owner->px(85), owner->tabRow.top + owner->px(44) } : POINT { owner->addressInside() ? button->rect.left : button->rect.right, button->rect.bottom + owner->px(4) };
        popupRightwards = owner->addressInside() && button != owner->buttons.end();
        ClientToScreen(owner->hwnd, &popupCorner);
        popupFocus = GetFocus();
        popupFit = {};
        popupPreparing = false;
        popup = CreateWindowExW(WS_EX_TOOLWINDOW, type.lpszClassName, line(ExtensionField(fields, "title")).c_str(), WS_POPUP | WS_CLIPCHILDREN,
            popupCorner.x, popupCorner.y, 0, 0, owner->hwnd, nullptr, type.hInstance, this);
        if (!popup) return;
        const DWORD corner = 2; // DWMWCP_ROUND, Windows 11
        DwmSetWindowAttribute(popup, 33, &corner, sizeof(corner));
        placePopup({});
        RECT rect {};
        GetClientRect(popup, &rect);
        InflateRect(&rect, -kPopupEdge, -kPopupEdge);
        auto config = app.configuration(false);
        // Consume WebKit's one-use reservation immediately. The extension
        // context and store must match before this view receives a URL.
        auto reservation = call({ { "op", "pageFor" }, { "url", url }, { "purpose", "popup" } });
        if (reservation.value("extension", "") != extension) return closePopup(false);
        popupView = adopt(WKViewCreate(rect, config.get(), popup));
        auto target = WKViewGetPage(popupView.get());
        popupDetails = { { "op", "attachPopup" }, { "extension", extension }, { "context", context },
            { "page", std::to_string(WKSummitExtensionsPageIdentifier(target)) } };
        if (call(popupDetails).contains("error")) return closePopup(false);
        popupDetails["op"] = "popupClosed";
        popupNotice = CreateWindowExW(0, L"STATIC", wide(kPreparingRules).c_str(), WS_CHILD | SS_CENTER | SS_CENTERIMAGE,
            0, 0, 0, 0, popup, nullptr, type.hInstance, nullptr);
        if (popupNotice) SetTimer(popup, 1, 500, nullptr);
        WKPageUIClientV13 ui {};
        ui.base = { 13, popup };
        ui.close = [](WKPageRef, const void* data) {
            PostMessageW(static_cast<HWND>(const_cast<void*>(data)), WM_CLOSE, 0, 0);
        };
        // Escape closes it, unless the page used the key itself.
        ui.didNotHandleKeyEvent = [](WKPageRef, WKNativeEventPtr event, const void* data) {
            const auto* key = static_cast<const MSG*>(event);
            if (key && key->message == WM_KEYDOWN && key->wParam == VK_ESCAPE && GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0)
                PostMessageW(static_cast<HWND>(const_cast<void*>(data)), WM_CLOSE, 0, 0);
        };
        WKPageSetPageUIClient(target, &ui.base);
        WKPageNavigationClientV0 loads {};
        loads.base = { 0, popup };
        loads.didFinishDocumentLoad = [](WKPageRef, WKNavigationRef, WKTypeRef, const void* data) {
            const auto window = static_cast<HWND>(const_cast<void*>(data));
            auto* self = IsWindow(window) ? reinterpret_cast<Impl*>(GetWindowLongPtrW(window, GWLP_USERDATA)) : nullptr;
            if (self && self->popup == window && self->popupView) self->followPopup({});
        };
        WKPageSetPageNavigationClient(target, &loads.base);
        WKPageSetCustomBackingScaleFactor(target, owner->dpi / 96.);
        WKViewSetIsInWindow(popupView.get(), true);
        auto address = adopt(WKURLCreateWithUTF8CString(url.c_str()));
        WKPageLoadURL(target, address.get());
        ShowWindow(popup, SW_SHOW);
        SetFocus(WKViewGetWindow(popupView.get()));
    }
};

std::wstring extensionLine(const std::string& text) { return line(text); }
std::wstring extensionSite(const std::string& pattern) { return accessLabel(pattern); }
std::wstring extensionPermission(const std::string& name) { return permissionLabel(name); }

WinExtensions::WinExtensions(Application& app) : m_impl(std::make_unique<Impl>(app)) { }
WinExtensions::~WinExtensions() = default;
bool WinExtensions::starting() const { return m_impl->starting && !m_impl->waited; }
bool WinExtensions::offForSafeMode() const { return m_impl->off(); }
void WinExtensions::turnOnAfterSafeMode() { m_impl->turnOn(); }
bool WinExtensions::pagesWaitForRules(bool inTimer) { return m_impl->pagesWait(inTimer); }
std::string WinExtensions::blockingNotice() const { return m_impl->rulesText(); }
std::string WinExtensions::describe() const
{
    auto list = json::array();
    for (const auto& entry : m_impl->entries) {
        const auto failure = m_impl->failures.find(entry.identifier);
        list.push_back({ { "id", entry.identifier }, { "name", entry.name }, { "version", entry.version }, { "enabled", entry.enabled },
            { "loaded", m_impl->running.contains(entry.identifier) }, { "error", failure == m_impl->failures.end() ? std::string() : failure->second } });
    }
    return list.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string WinExtensions::management(const std::string& identifier) const
{
    auto list = json::array();
    for (const auto& entry : m_impl->entries) {
        if (!identifier.empty() && entry.identifier != identifier) continue;
        const auto base = m_impl->bases.find(entry.identifier);
        const bool runs = m_impl->running.contains(entry.identifier) && base != m_impl->bases.end() && !base->second.empty();
        list.push_back(ExtensionManagementInfo(entry, m_impl->catalog.PackagePath(entry), runs, runs ? base->second : std::string()));
    }
    if (!identifier.empty() && list.empty()) return {};
    return (identifier.empty() ? list : list[0]).dump(-1, ' ', false, json::error_handler_t::replace);
}

void WinExtensions::changed(Window& window)
{
    if (window.privateMode || window.closing || window.extensionRefresh || !window.hwnd) return;
    if (m_impl->entries.empty() && !m_impl->busy) return;
    window.extensionRefresh = PostMessageW(window.hwnd, syncExtensionTabs, 0, 0);
}

void WinExtensions::sync(Window& window) { m_impl->sync(window); }
// They are told of when all are there.
void WinExtensions::moreUnloaded(Window& window)
{
    if (!window.closing && !m_impl->placeholders(window)) changed(window);
}

void WinExtensions::pageDownload(const char* event, uint64_t id, const DownloadRecord& record)
{
    if (!m_impl->ready) return;
    using State = DownloadStatus::State;
    json request { { "op", "pageDownload" }, { "event", event }, { "download", std::to_string(id) }, { "url", record.requestURL },
        { "finalUrl", record.url }, { "path", record.path }, { "received", record.received }, { "total", record.expected } };
    if (std::string_view(event) == "finished") {
        request["result"] = record.state == State::Succeeded ? "succeeded" : record.state == State::Cancelled ? "cancelled" : "failed";
        request["error"] = record.error;
    }
    m_impl->call(std::move(request));
}

void WinExtensions::closed(Window& window)
{
    if (window.privateMode) return;
    if (m_impl->popup && GetWindow(m_impl->popup, GW_OWNER) == window.hwnd) m_impl->closePopup();
    m_impl->sidebars.closed(window);
    m_impl->actions.erase(window.hwnd);
    m_impl->looks.erase(window.hwnd);
    m_impl->orders.erase(window.hwnd);
    m_impl->reportedGroups.erase(window.hwnd);
    if (!m_impl->entries.empty())
        m_impl->call({ { "op", "setWindowTabs" }, { "window", windowID(window.hwnd) }, { "pages", json::array() } });
}

void WinExtensions::menu(Window& window) { m_impl->menu(window); }
bool WinExtensions::prepare(const std::string& url) { return m_impl->prepare(url); }
ExtensionSidebars& WinExtensions::sidebars() const { return m_impl->sidebars; }
ExtensionCommands* WinExtensions::commands() const { return m_impl->running.empty() ? nullptr : m_impl->commands.get(); }
void WinExtensions::manage(Window& window) { m_impl->manage(window); }
void WinExtensions::update() { if (!m_impl->off()) m_impl->round(false); }
void WinExtensions::offer(Tab& tab) { m_impl->offer(tab); }
void WinExtensions::offerChosen(Tab& tab, const std::string& link) { m_impl->offerChosen(tab, link); }

bool Tab::storeOfferChosen(WKNavigationActionRef action)
{
    auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    if (!url.starts_with(std::string(kStoreOfferScheme) + ":")) return false;
    // Not from inside the engine's call: a dialog follows.
    onMain([id = id, url = std::move(url)] {
        auto* tab = Application::shared ? Application::shared->findTab(id) : nullptr;
        if (tab && tab->window.app.extensions) tab->window.app.extensions->offerChosen(*tab, url);
    });
    return true;
}

void WinExtensions::install(Window& window, const fs::path& package)
{
    if (m_impl->manager) return;
    m_impl->given = package;
    m_impl->manage(window);
    m_impl->given.clear();
}
} // namespace summit::win
