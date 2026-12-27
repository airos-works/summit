#pragma once
#if SUMMIT_MODERN_WEBKIT
#include "core/BlockingRules.h"
#include "core/ExtensionCatalog.h"
#include <Handler.h>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class BMessageRunner;
class BWebKitContext;
namespace summit {
// {"colors": ...} with Firefox's theme colours of the browser's windows
// (theme.getCurrent), for NotifyExtensionUIEvent's "theme.changed".
std::string ExtensionThemeColorsJSON();
// Attach to BApplication. The controller serializes extension operations and
// retains its context until shutdown replies and preparation workers drain.
class ExtensionController final : public BHandler {
public:
    struct Entry {
        InstalledExtension installation;
        bool loaded = false;
        std::string baseURL;
        std::string error;
        bool installed = true;
        // chrome_url_overrides.newtab of the loaded extension, as an absolute URL.
        std::string newTabURL;
        // sidebar_action's (or side_panel's) page and title, for View › Sidebar.
        std::string sidebarURL, sidebarTitle;
        // How the engine started it again when its saved state was damaged.
        std::string notice;
        // options_ui (options_page) as an absolute URL, and whether it opens
        // in a tab (false: options_ui.open_in_tab is false).
        std::string optionsURL;
        bool optionsInTab = true;
        // The address bar keyword of its omnibox, or empty.
        std::string omniboxKeyword;
        std::string startupURL, defaultActionArea;
    };
    // The details of a LOADED message an entry keeps.
    static void ReadLoaded(Entry&, const BMessage& loaded);
    // A new version of an installed extension, downloaded, staged and
    // prepared (ExtensionUpdater).
    struct Update {
        std::string identifier, token, name, version, fingerprint, source, updateURL, startupURL, defaultActionArea;
        std::unique_ptr<StagedExtensionPackage> package;
        // Every required permission and site of the new version.
        std::vector<std::string> permissions, origins;
    };
    ExtensionController(std::shared_ptr<BWebKitContext>, std::filesystem::path catalogRoot,
        std::function<void()> changed = { });
    void Start();
    void Shutdown();
    bool HasPendingWork() const;
    void MessageReceived(BMessage*) override;
    const std::vector<Entry>& Entries() const { return fEntries; }
    const std::string& CatalogError() const { return fCatalogError; }
    bool IsReady() const;
    bool SetEnabled(const std::string& identifier, bool enabled);
    bool Remove(const std::string& identifier);
    // Lets the extension work in private windows (or stops it) at once, and
    // remembers the choice for the next start.
    bool SetAllowPrivateBrowsing(const std::string& identifier, bool allowed);
    // Runs the update in place of the installed version, which keeps its
    // settings and data; done hears whether it worked (with the reason).
    // False when busy or the extension is not running.
    bool ApplyUpdate(std::unique_ptr<Update>, std::function<void(bool, std::string)> done);
    // Change an installation's catalog record (update details) and the entry.
    bool ModifyInstallation(const std::string& identifier, const std::function<void(InstalledExtension&)>&);
    // Hears what the windows are to say about extensions whose blocking rules
    // do not work yet (#1213): in normal windows, and in private ones. Again
    // twice a second until they do (for windows opened meanwhile), then empty.
    void SetBlockingNoticeObserver(std::function<void(const std::string& normal, const std::string& inPrivate)> observer) { fBlockingNotice = std::move(observer); }
    // Hears what happened to an extension, for chrome.management's events:
    // "installed" (an update too), "enabled", "disabled" and "uninstalled"
    // (the entry as it was).
    void SetLifecycleObserver(std::function<void(const char* event, const Entry&)> observer) { fLifecycle = std::move(observer); }
    std::filesystem::path PackagePath(const InstalledExtension& installation) const { return fCatalog.PackagePath(installation); }
    // What went wrong when an extension was last removed, or empty.
    const std::string& RemovalError() const { return fRemovalError; }
    void AddLoaded(InstalledExtension, std::string baseURL, std::string error = {}, bool installed = true,
        std::string newTabURL = {}, std::string sidebarURL = {}, std::string sidebarTitle = {}, const BMessage* loaded = nullptr);
    ~ExtensionController() override;
private:
    void ExpectRules(const Entry&);
    void CheckRules();
    void AwaitRules();
    enum class Pending { None, Prepare, Load, Unload, RemoveData, SiteAccess };
    enum class Operation { None, Enable, Disable, Remove, Update };
    void Next();
    void Fail(const std::string&);
    void Changed();
    void DiscardToken();
    void Advance();
    void FinishRemovalOrDisable();
    void FinishRemoval(status_t);
    void RecordPackageDetails(Entry&, const BMessage& prepared);
    void LoadUpdate();
    void UnloadForUpdate();
    void UpdateFailed(const std::string&);
    // Give the prepared update up; the updater hears why.
    void DropUpdate(const std::string&);
    void CommitUpdate(const BMessage& loaded);
    std::shared_ptr<BWebKitContext> fContext;
    ExtensionCatalog fCatalog;
    std::function<void()> fChanged;
    std::function<void(const char*, const Entry&)> fLifecycle;
    std::function<void(const std::string&, const std::string&)> fBlockingNotice;
    // Extensions whose blocking rules are awaited: since when, and the time since they have loaded.
    struct AwaitedRules { bigtime_t since; std::optional<RulesClock> loaded; };
    std::map<std::string, AwaitedRules> fRulesPending;
    bool fSortEntries = false; // They are in the order for loading.
    std::unique_ptr<BMessageRunner> fRulesRunner;
    // SetEnabled(true) is running (not the restart of a failed update).
    bool fUserEnable = false;
    std::vector<Entry> fEntries;
    std::string fCatalogError, fToken, fRemovalError;
    std::unique_ptr<Update> fUpdate;
    // The sites the version being replaced may use (origin, expiry in ms or 0).
    std::vector<std::pair<std::string, double>> fUpdateSites;
    std::function<void(bool, std::string)> fUpdateDone;
    size_t fIndex = 0;
    uint64 fRequest = 0;
    Pending fPending = Pending::None;
    Operation fOperation = Operation::None;
    bool fStarted = false, fStopping = false;
};
}
#endif
