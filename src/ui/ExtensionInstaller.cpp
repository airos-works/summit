#include "ExtensionInstaller.h"
#if SUMMIT_MODERN_WEBKIT
#include "core/ExtensionBlocklist.h"
#include "core/ExtensionIdentity.h"
#include "core/ExtensionManagement.h"
#include "core/ExtensionPackage.h"
#include "core/Protocol.h"
#include "core/ExtensionUpdate.h"
#include "core/ExtensionStoreDownload.h"
#include <WebKit/WebKitContext.h>
#include <MessageRunner.h>
#include <OS.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <stdexcept>
#include <utility>

namespace summit {
namespace {
constexpr uint32 pollImport = 'exwk';
// The engine's limit on permissions plus origins for one installation.
constexpr size_t maximumRequirements = 4096;
// Longer lists of sites end with a count, so the review stays readable.
constexpr size_t listedRequirements = 40;
std::string field(const BMessage& message, const char* name)
{
    const char* value = nullptr;
    return message.FindString(name, &value) == B_OK && value ? value : "";
}
std::vector<std::string> values(const BMessage& message, const char* name)
{
    std::vector<std::string> result;
    const char* value = nullptr;
    for (int32 i = 0; message.FindString(name, i, &value) == B_OK; ++i) {
        if (i >= static_cast<int32>(maximumRequirements) || !value || !*value || std::strlen(value) > 4096)
            throw std::runtime_error("The package has too many or invalid permission requirements.");
        result.emplace_back(value);
    }
    return result;
}
}
std::string ExtensionDisplayText(std::string text)
{
    // Keep untrusted extension text from adding headings or directional controls.
    std::string result;
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c == 0x7f) { result += ' '; ++i; }
        else if (i + 1 < text.size() && ((c == 0xc2 && static_cast<unsigned char>(text[i + 1]) >= 0x80
            && static_cast<unsigned char>(text[i + 1]) <= 0x9f) || (c == 0xd8 && text[i + 1] == '\x9c'))) {
            result += ' '; i += 2;
        } else if (i + 2 < text.size() && c == 0xe2 && ((text[i + 1] == '\x80'
            && ((static_cast<unsigned char>(text[i + 2]) >= 0x8b && static_cast<unsigned char>(text[i + 2]) <= 0x8f)
                || (static_cast<unsigned char>(text[i + 2]) >= 0xa8 && static_cast<unsigned char>(text[i + 2]) <= 0xae)))
            || (text[i + 1] == '\x81' && static_cast<unsigned char>(text[i + 2]) >= 0xa6
                && static_cast<unsigned char>(text[i + 2]) <= 0xa9))) {
            result += ' '; i += 3;
        } else result += text[i++];
    }
    return result;
}
struct ExtensionInstaller::ImportWork {
    std::atomic<bool> finished { false }, cancelled { false };
    std::unique_ptr<StagedExtensionPackage> package;
    std::string error, expectedIdentity, storeName;
    bool unpacked = false;
};
struct ExtensionInstaller::Draft {
    std::unique_ptr<StagedExtensionPackage> package;
    InstalledExtension entry;
    std::string token, body, startupURL, defaultActionArea, baseURL, newTabURL, sidebarURL, sidebarTitle, rollbackError, expectedIdentity, storeName;
    std::vector<std::string> permissions, origins;
    bool ready = false, loaded = false;
    // The LOADED message (options page, omnibox keyword).
    BMessage loadedMessage;
};
ExtensionInstaller::ExtensionInstaller(std::shared_ptr<BWebKitContext> context, std::filesystem::path root,
    Loaded loaded, std::function<void()> changed)
    : BHandler("Summit extension installer"), fContext(std::move(context)), fCatalog(root), fDownloadRoot(root / "downloads")
    , fLoaded(std::move(loaded)), fChanged(std::move(changed)) { }
ExtensionInstaller::~ExtensionInstaller()
{
    if (fThread.joinable()) fThread.join();
}
// Ten times a second while something is pending, and not at all otherwise:
// the installer polled at 10 Hz for the application's whole life (#219),
// then once a second (#621). An import's thread and the engine's replies
// come as messages; the poll is left for their deadlines and for the
// engine's own preparations.
static constexpr bigtime_t kBusyPoll = 100000;
void ExtensionInstaller::Start()
{
    fStarted = true;
}
void ExtensionInstaller::SetPollInterval(bigtime_t interval)
{
    if (!fStarted || interval == fPollInterval) return;
    fPollInterval = interval;
    if (!interval) {
        fTimer.reset();
        return;
    }
    BMessage tick(pollImport);
    fTimer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, interval);
    if (fTimer->InitCheck() != B_OK) {
        fTimer.reset();
        fPollInterval = 0;
    }
}
void ExtensionInstaller::Changed() { if (fChanged) fChanged(); }
bool ExtensionInstaller::IsBusy() const { return fWork || fDraft || fPending; }
bool ExtensionInstaller::HasPendingWork() const { return IsBusy() || fContext->HasPendingExtensionPreparations(); }
BMessage ExtensionInstaller::Snapshot() const
{
    BMessage state;
    state.AddBool("import_busy", IsBusy());
    state.AddString("import_status", fStatus.c_str());
    state.AddUInt64("generation", fGeneration);
    state.AddBool("approval_ready", fDraft && fDraft->ready);
    if (fDraft) {
        state.AddString("draft_name", ExtensionDisplayText(fDraft->entry.name).c_str());
        state.AddString("draft_body", fDraft->body.c_str());
    }
    return state;
}
bool ExtensionInstaller::Import(const std::filesystem::path& source)
{
    fAutoApprove.reset();
    fDeveloperImport = fDeveloperMode && fDeveloperMode();
    return BeginImport(source);
}
bool ExtensionInstaller::ImportApproved(const std::filesystem::path& source, bool allowFiles, bool allowPrivate)
{
    fDeveloperImport = true;
    if (!BeginImport(source)) return false;
    fAutoApprove = std::make_pair(allowFiles, allowPrivate);
    return true;
}
bool ExtensionInstaller::ImportStoreURL(const std::string& url)
{
    if (fStopping || IsBusy()) return false;
    fAutoApprove.reset();
    auto item = ParseExtensionStoreURL(url);
    if (!item) {
        Finish("Enter an extension's detail-page link from the Chrome Web Store or Firefox Add-ons.");
        return false;
    }
    return BeginImport({}, std::move(item));
}
bool ExtensionInstaller::BeginImport(const std::filesystem::path& source, std::optional<ExtensionStoreItem> store)
{
    if (fStopping || IsBusy() || !fStarted) return false;
    ++fGeneration;
    fCancelled = false;
    fStatus = store ? "Downloading extension from the store…" : "Reading extension package…";
    fWork = std::make_shared<ImportWork>();
    try {
        fThread = std::thread([work = fWork, catalog = fCatalog, source, store, downloadRoot = fDownloadRoot, target = BMessenger(this)] {
            if (store) {
                work->storeName = store->store == ExtensionStoreItem::Store::Chrome ? "Chrome Web Store" : "Firefox Add-ons";
                work->package = DownloadStoreExtension(*store, downloadRoot, catalog, work->cancelled,
                    work->expectedIdentity, work->error);
            } else {
                std::error_code ignored;
                work->unpacked = std::filesystem::is_directory(source, ignored);
                work->package = catalog.Stage(source, work->error);
            }
            if (work->cancelled.load()) work->package.reset();
            work->finished.store(true, std::memory_order_release);
            BMessage ready(pollImport);
            target.SendMessage(&ready, static_cast<BHandler*>(nullptr), 0);
        });
    } catch (const std::exception& error) {
        fWork.reset();
        Finish(error.what());
        return false;
    }
    SetPollInterval(kBusyPoll);
    Changed();
    return true;
}
// Two minutes to check or start an extension, 30 s to stop one;
// SUMMIT_EXTENSION_REPLY_DEADLINE_MS overrides both (for tests).
static bigtime_t PendingDeadline(uint32 operation)
{
    if (const char* deadline = getenv("SUMMIT_EXTENSION_REPLY_DEADLINE_MS"); deadline && atoll(deadline) > 0)
        return atoll(deadline) * 1000;
    return operation == B_WEBKIT_EXTENSION_UNLOADED ? 30000000 : 120000000;
}
void ExtensionInstaller::Poll()
{
    if (fWork && fWork->finished.load(std::memory_order_acquire)) {
        fThread.join();
        auto work = std::exchange(fWork, {});
        if (fStopping || fCancelled) { Finish("Installation cancelled."); return; }
        if (!work->package) { Finish(work->error); return; }
        fDraft = std::make_unique<Draft>();
        fDraft->package = std::move(work->package);
        fDraft->expectedIdentity = std::move(work->expectedIdentity);
        fDraft->storeName = std::move(work->storeName);
        fDraft->entry.unpacked = work->unpacked;
        fStatus = "Checking extension requirements…";
        Await(B_WEBKIT_EXTENSION_PACKAGE_PREPARED);
        auto status = fContext->PrepareExtension(fDraft->package->Path().c_str(), BMessenger(this), ++fRequest);
        if (status != B_OK) Finish(std::strerror(status));
        else Changed();
    }
    if (fPending && system_time() - fPendingSince > PendingDeadline(fPending)) PendingTimedOut();
    bool pending = HasPendingWork();
    SetPollInterval(pending ? kBusyPoll : 0);
    if (pending != fHadWork) { fHadWork = pending; Changed(); }
}
void ExtensionInstaller::Await(uint32 operation)
{
    fPending = operation;
    fPendingSince = system_time();
    SetPollInterval(kBusyPoll);
}
void ExtensionInstaller::PendingTimedOut()
{
    // The engine never answered (a lost reply, a hung web process): give up
    // as a failure would, so the manager is usable again. A late answer no
    // longer matches fPending and is ignored.
    const auto operation = std::exchange(fPending, 0);
    constexpr const char* lost = "The browser engine did not answer in time.";
    if (operation == B_WEBKIT_EXTENSION_PACKAGE_PREPARED) {
        fContext->CancelExtensionPreparation(fRequest);
        Finish(fCancelled ? "Installation cancelled." : lost);
    } else if (operation == B_WEBKIT_EXTENSION_LOADED)
        Rollback(fCancelled ? "Installation cancelled." : lost);   // it may have loaded after all
    else
        RetainUnsavedRuntime(fDraft->rollbackError + " The temporary runtime could not be stopped: " + lost);
}
void ExtensionInstaller::Finish(std::string status)
{
    fAutoApprove.reset();
    if (fDraft && !fDraft->token.empty()) fContext->DiscardPreparedExtension(fDraft->token.c_str());
    fDraft.reset();
    fPending = 0;
    fStatus = std::move(status);
    Changed();
}
void ExtensionInstaller::Cancel(uint64 generation)
{
    if (generation != fGeneration || !IsBusy()) return;
    fCancelled = true;
    fStatus = "Cancelling installation…";
    if (fDraft) fDraft->ready = false;
    if (fWork) fWork->cancelled.store(true);
    if (fPending == B_WEBKIT_EXTENSION_PACKAGE_PREPARED) fContext->CancelExtensionPreparation(fRequest);
    if (!fWork && !fPending) Finish("Installation cancelled.");
    else Changed();
}
void ExtensionInstaller::Shutdown()
{
    fStopping = true;
    Cancel(fGeneration);
}
void ExtensionInstaller::Approve(uint64 generation, bool allowFiles, bool allowPrivate)
{
    if (fStopping || fCancelled || generation != fGeneration || !fDraft || !fDraft->ready || fPending) return;
    fDraft->ready = false;
    fDraft->entry.allowFileURLs = allowFiles;
    fDraft->entry.allowPrivateBrowsing = allowPrivate;
    fDraft->entry.ReadPrivateBrowsingMode(fDraft->package->Path());
    BWebKitExtensionLoadOptions options;
    options.uniqueIdentifier = fDraft->entry.identifier;
    options.expectedFingerprint = fDraft->entry.fingerprint;
    BWebKitExtensionInstallation installation { fDraft->entry.package, fDraft->entry.installationOrder };
    // userScripts has its own switch in the Extensions window, off at first,
    // as in Chrome and Firefox (#446): it is turned off once loaded.
    for (const auto& permission : fDraft->permissions)
        if (permission != "userScripts") options.permissions.push_back(permission);
    // Content scripts and host permissions commonly list file:///* next to web
    // origins (Bitwarden, Vimium). Local-file access is a separate opt-in, as in
    // Chrome: without it, install the extension and leave those origins
    // ungranted. The engine rejects a load whose grants name file:// origins
    // without allowFileURLs, which used to fail the whole installation with
    // "Operation not allowed".
    for (const auto& origin : fDraft->origins)
        if (allowFiles || origin.compare(0, 5, "file:") != 0) options.origins.push_back(origin);
    options.allowFileURLs = allowFiles;
    options.allowPrivateBrowsing = fDraft->entry.allowPrivateBrowsing;
    options.unpacked = fDraft->entry.unpacked;
    Await(B_WEBKIT_EXTENSION_LOADED);
    fStatus = "Installing extension…";
    auto status = fContext->LoadPreparedExtension(fDraft->token.c_str(), options, installation, BMessenger(this), ++fRequest);
    if (status != B_OK) Finish(std::strerror(status));
    else Changed();
}
void ExtensionInstaller::RetainUnsavedRuntime(std::string reason)
{
    // An unload failure must remain visible and owned by normal app shutdown.
    if (fLoaded) fLoaded(fDraft->entry, fDraft->baseURL, reason, false, fDraft->newTabURL, fDraft->sidebarURL, fDraft->sidebarTitle,
        &fDraft->loadedMessage);
    Finish(std::move(reason));
}
void ExtensionInstaller::Rollback(std::string reason)
{
    fDraft->rollbackError = std::move(reason);
    Await(B_WEBKIT_EXTENSION_UNLOADED);
    auto status = fContext->UnloadExtension(fDraft->entry.identifier.c_str(), BMessenger(this), ++fRequest);
    if (status != B_OK) RetainUnsavedRuntime(fDraft->rollbackError + " Could not stop the temporary runtime: " + std::strerror(status));
}
void ExtensionInstaller::MessageReceived(BMessage* message)
{
    if (message->what == pollImport) { Poll(); return; }
    uint64 request = 0;
    int32 error = B_ERROR;
    if (!fPending || message->what != fPending || !fDraft
        || message->FindUInt64("identifier", &request) != B_OK || request != fRequest
        || message->FindInt32("error", &error) != B_OK) { BHandler::MessageReceived(message); return; }
    const auto operation = std::exchange(fPending, 0);
    if (operation == B_WEBKIT_EXTENSION_UNLOADED) {
        if (error != B_OK && error != B_NAME_NOT_FOUND)
            RetainUnsavedRuntime(fDraft->rollbackError + " The temporary runtime could not be stopped.");
        else Finish(fDraft->rollbackError);
        return;
    }
    if (operation == B_WEBKIT_EXTENSION_PACKAGE_PREPARED && error == B_OK) fDraft->token = field(*message, "token");
    if (error != B_OK) { Finish(fCancelled ? "Installation cancelled." : field(*message, "description").empty()
        ? std::strerror(error) : field(*message, "description")); return; }
    if (operation == B_WEBKIT_EXTENSION_LOADED) {
        fDraft->loaded = true;
        fDraft->token.clear();
        fDraft->baseURL = field(*message, "base_url");
        fDraft->newTabURL = field(*message, "new_tab_url");
        fDraft->sidebarURL = field(*message, "sidebar_url");
        fDraft->sidebarTitle = field(*message, "sidebar_title");
        fDraft->loadedMessage = *message;
        fDraft->loadedMessage.AddString("startup_url", fDraft->startupURL.c_str());
        fDraft->loadedMessage.AddString("default_action_area", fDraft->defaultActionArea.c_str());
        uint64 installationOrder = 0;
        if (field(*message, "extension_identifier") != fDraft->entry.identifier
            || field(*message, "fingerprint") != fDraft->entry.fingerprint
            || field(*message, "installation_identifier") != fDraft->entry.package
            || message->FindUInt64("installation_order", &installationOrder) != B_OK
            || installationOrder != fDraft->entry.installationOrder
            || !summit::IsExtensionPageURL(fDraft->baseURL)) {
            Rollback("The loaded extension did not match the approved package.");
            return;
        }
        if (fStopping || fCancelled) { Rollback("Installation cancelled."); return; }
        std::string error;
        if (!fCatalog.Install(*fDraft->package, fDraft->entry, error)) { Rollback("Could not save the installation: " + error); return; }
        if (std::find(fDraft->permissions.begin(), fDraft->permissions.end(), "userScripts") != fDraft->permissions.end())
            fContext->SetExtensionHostAccess(fDraft->entry.identifier.c_str(), R"({"revokePermissions":["userScripts"]})", BMessenger(this), ++fRequest);
        if (fLoaded) fLoaded(fDraft->entry, fDraft->baseURL, {}, true, fDraft->newTabURL, fDraft->sidebarURL, fDraft->sidebarTitle,
            &fDraft->loadedMessage);
        Finish("Extension installed.");
        return;
    }
    if (fStopping || fCancelled) { Finish("Installation cancelled."); return; }
    try {
        auto& draft = *fDraft;
        draft.entry.name = field(*message, "name");
        draft.entry.version = field(*message, "version");
        draft.entry.fingerprint = field(*message, "fingerprint");
        draft.entry.package = draft.package->Path().parent_path().filename().string();
        draft.entry.identifier = "summit-" + draft.entry.package;
        const auto manifestText = field(*message, "manifest_json");
        if (draft.token.empty() || draft.entry.name.empty() || draft.entry.name.size() > 4096
            || draft.entry.version.empty() || draft.entry.version.size() > 4096 || draft.entry.fingerprint.size() != 64
            || manifestText.empty() || manifestText.size() > 1024 * 1024) throw std::runtime_error("Incomplete or oversized extension metadata.");
        auto manifest = nlohmann::json::parse(manifestText);
        draft.startupURL = ExtensionStartupURL(manifest);
        draft.defaultActionArea = ExtensionDefaultActionArea(manifest);
        const auto verifiedCRXIdentity = field(*message, "verified_crx_id");
        draft.entry.identifier = ExtensionIdentity(manifest, draft.entry.identifier, verifiedCRXIdentity);
        if (!draft.expectedIdentity.empty() && draft.entry.identifier != draft.expectedIdentity)
            throw std::runtime_error("The downloaded extension's identity does not match the selected store item.");
        // The engine verified every proof; one by the store's publisher key
        // shows it came from the Chrome Web Store, which Chrome requires of
        // the store's packages. Store packages carry their store's
        // signature for this identity, as Chrome and Firefox require (#443).
        std::string header;
        if (!verifiedCRXIdentity.empty()) {
            std::ifstream crx(draft.package->Path(), std::ios::binary);
            header.assign(12 + 1024 * 1024, '\0');
            crx.read(header.data(), static_cast<std::streamsize>(header.size()));
            header.resize(static_cast<size_t>(crx.gcount()));
        }
        const bool webStorePublished = !header.empty() && CRXHasWebStorePublisherProof(header);
        const auto xpiSignature = field(*message, "xpi_signature"), xpiSigner = field(*message, "xpi_signer");
        const bool mozillaSigned = xpiSignature == "verified";
        ExtensionPackageFacts facts;
        facts.store = draft.storeName == "Chrome Web Store" ? "chrome" : draft.storeName == "Firefox Add-ons" ? "firefox" : "";
        facts.identity = draft.entry.identifier;
        facts.verifiedCRX = verifiedCRXIdentity;
        facts.crxHeader = header;
        facts.xpiSignature = xpiSignature;
        facts.xpiSigner = xpiSigner;
        facts.xpiError = field(*message, "xpi_signature_error");
        facts.storeSignatureRequired = !fDeveloperImport;
        if (auto problem = ExtensionPackageProblem(facts); !problem.empty()) throw std::runtime_error(problem);
        // Known-malicious extensions are not installed (#447).
        if (LoadExtensionBlocklist(fDownloadRoot.parent_path()).contains(draft.entry.identifier))
            throw std::runtime_error("Summit will not install this extension: it is on " + std::string(kExtensionBlocklistCredit)
                + ". Such extensions steal data, inject ads or take over searches.");
        std::vector<InstalledExtension> entries;
        std::string error;
        if (!fCatalog.Load(entries, error)) throw std::runtime_error(error);
        draft.entry.installationOrder = ExtensionCatalog::NextInstallationOrder(entries);
        if (std::any_of(entries.begin(), entries.end(), [&](const auto& entry) { return entry.identifier == draft.entry.identifier; }))
            throw std::runtime_error("An extension with this identity is already installed. Remove it before installing a replacement.");
        draft.permissions = values(*message, "permission");
        draft.origins = values(*message, "origin");
        // What was approved, and where updates come from (ExtensionUpdater).
        draft.entry.permissions = draft.permissions;
        draft.entry.origins = draft.origins;
        draft.entry.source = ExtensionUpdateSource(manifest, draft.entry.identifier, verifiedCRXIdentity);
        if (manifest.contains("update_url") && manifest["update_url"].is_string() && manifest["update_url"].get<std::string>().size() <= 4096)
            draft.entry.updateURL = manifest["update_url"].get<std::string>();
        std::set<std::string> requested, optional;
        auto collect = [&](const char* name, std::set<std::string>& target) {
            if (!manifest.contains(name)) return;
            if (!manifest[name].is_array()) throw std::runtime_error("Invalid extension permission list.");
            for (const auto& value : manifest[name]) {
                auto text = value.get<std::string>();
                if (text.empty() || text.size() > 4096 || target.size() >= maximumRequirements) throw std::runtime_error("Too many or invalid extension requirements.");
                target.insert(std::move(text));
            }
        };
        collect("permissions", requested);
        collect("host_permissions", requested);
        collect("optional_permissions", optional);
        collect("optional_host_permissions", optional);
        requested.insert(draft.permissions.begin(), draft.permissions.end());
        requested.insert(draft.origins.begin(), draft.origins.end());
        draft.body = ExtensionDisplayText(draft.entry.name) + "\nVersion " + ExtensionDisplayText(draft.entry.version);
        if (auto publisher = ExtensionPublisher(manifest); !publisher.empty())
            draft.body += "\nBy " + ExtensionDisplayText(publisher) + " (as the extension says)";
        if (!draft.storeName.empty()) draft.body += "\nDownloaded from " + draft.storeName + " over HTTPS.";
        draft.body += webStorePublished ? "\n\nPackage signature verified; published by the Chrome Web Store."
            : !verifiedCRXIdentity.empty() ? "\n\nPackage signature verified. It was not published by the Chrome Web Store."
            : mozillaSigned ? "\n\nSigned by Mozilla (Firefox Add-ons) for " + ExtensionDisplayText(xpiSigner) + "; signature verified."
            : "\n\nNo store signed this package (developer mode). Install only packages you trust.";
        if (!field(*message, "csp_restricted").empty())
            draft.body += "\nIts pages' security policy allowed code from elsewhere: Summit runs only the package's own scripts (Manifest V3).";
        draft.body += "\nCompatibility with this extension has not been verified.\n\nIt will be able to:\n";
        // In plain words, the riskiest first (#446).
        const auto warnings = ExtensionPermissionWarnings(manifest);
        for (const auto& warning : warnings) draft.body += "  • " + ExtensionDisplayText(warning) + "\n";
        if (warnings.empty()) draft.body += "  Nothing that needs your permission.\n";
        if (requested.count("userScripts"))
            draft.body += "User scripts stay off until you allow them in the Extensions window.\n";
        if (!draft.origins.empty())
            draft.body += "You can limit its sites afterwards (Extensions window, or its toolbar button's menu): "
                "only when you click it, on some sites, for one day.\n";
        draft.body += "\nRequested permissions, as the extension names them:\n";
        if (requested.empty()) draft.body += "  No additional permissions requested.\n";
        // Every API permission is listed; long lists of sites end with a count.
        auto isSite = [](const std::string& value) { return value == "<all_urls>" || value.find("://") != std::string::npos; };
        auto list = [&](const std::set<std::string>& values) {
            size_t sites = 0, hidden = 0;
            for (const auto& value : values) {
                if (!isSite(value)) draft.body += "  • " + ExtensionDisplayText(value) + "\n";
            }
            for (const auto& value : values) {
                if (!isSite(value)) continue;
                if (sites++ < listedRequirements) draft.body += "  • " + ExtensionDisplayText(value) + "\n";
                else ++hidden;
            }
            if (hidden) draft.body += "  … and " + std::to_string(hidden) + " more sites\n";
        };
        list(requested);
        if (!draft.origins.empty()) draft.body += "\nWebsite permissions allow access to data on the listed sites.\n";
        if (std::any_of(draft.origins.begin(), draft.origins.end(), [](const auto& origin) { return origin.compare(0, 5, "file:") == 0; }))
            draft.body += "Local files are only included when \"Allow access to local files\" is checked.\n";
        if (!optional.empty()) {
            draft.body += "\nOptional access (not granted by this installation):\n";
            list(optional);
        }
        draft.body += "\nSome requested APIs may not be available in this Summit build.";
        if (draft.body.size() > 65536) throw std::runtime_error("The permission summary is too large to display.");
        draft.ready = true;
        fStatus = "Review the requested access before installing.";
        Changed();
        if (auto approve = std::exchange(fAutoApprove, std::nullopt)) Approve(fGeneration, approve->first, approve->second);
    } catch (const std::exception& error) { Finish(error.what()); }
}
}
#endif
