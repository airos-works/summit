#pragma once
#if SUMMIT_MODERN_WEBKIT
#include "core/ExtensionCatalog.h"
#include "core/ExtensionShortcut.h" // ExtensionDisplayText
#include "core/ExtensionStore.h"
#include <Handler.h>
#include <Message.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>

class BWebKitContext;
class BMessageRunner;
namespace summit {
class ExtensionInstaller final : public BHandler {
public:
    // entry, base URL, error, installed, new-tab override URL
    // The entry, base URL, error, installed, then the new tab page and the sidebar's page and title.
    using Loaded = std::function<void(InstalledExtension, std::string, std::string, bool, std::string, std::string, std::string, const BMessage*)>;
    ExtensionInstaller(std::shared_ptr<BWebKitContext>, std::filesystem::path, Loaded, std::function<void()> changed);
    // Whether extension developer mode is on (#443): without it, packages no
    // store signed are refused. The MCP server's installs count as developer
    // installs.
    void SetDeveloperMode(std::function<bool()> query) { fDeveloperMode = std::move(query); }
    ~ExtensionInstaller() override;
    void Start();
    bool Import(const std::filesystem::path&);
    // As Import, then approves the access itself when the review is ready
    // (the MCP install_extension tool, for tests; no prompt is shown).
    bool ImportApproved(const std::filesystem::path&, bool allowFiles, bool allowPrivate);
    bool ImportStoreURL(const std::string&);
    void Approve(uint64 generation, bool allowFiles, bool allowPrivate);
    void Cancel(uint64 generation);
    void Shutdown();
    bool IsBusy() const;
    bool HasPendingWork() const;
    uint64 Generation() const { return fGeneration; }
    BMessage Snapshot() const;
    void MessageReceived(BMessage*) override;
private:
    struct ImportWork;
    struct Draft;
    bool BeginImport(const std::filesystem::path&, std::optional<ExtensionStoreItem> = {});
    void Poll();
    void Changed();
    void Finish(std::string);
    void Rollback(std::string);
    void RetainUnsavedRuntime(std::string);
    // fPending is sent; Poll gives up on it after its deadline.
    void Await(uint32 operation);
    void PendingTimedOut();
    std::shared_ptr<BWebKitContext> fContext;
    ExtensionCatalog fCatalog;
    std::filesystem::path fDownloadRoot;
    Loaded fLoaded;
    std::function<void()> fChanged;
    std::shared_ptr<ImportWork> fWork;
    std::thread fThread;
    // Runs only while something is pending (kBusyPoll).
    std::unique_ptr<BMessageRunner> fTimer;
    bigtime_t fPollInterval = 0;
    bool fStarted = false;
    void SetPollInterval(bigtime_t interval);
    std::unique_ptr<Draft> fDraft;
    std::string fStatus;
    uint64 fGeneration = 0, fRequest = 0;
    uint32 fPending = 0;
    bigtime_t fPendingSince = 0;
    bool fStopping = false, fCancelled = false, fHadWork = false;
    std::optional<std::pair<bool, bool>> fAutoApprove;
    std::function<bool()> fDeveloperMode;
    bool fDeveloperImport = false;
};
}
#endif
