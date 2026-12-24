#pragma once
#if SUMMIT_MODERN_WEBKIT
#include "core/TranslationModels.h"
#include <Handler.h>
#include <Messenger.h>
#include <filesystem>
#include <memory>
#include <string>

class BWindow;
class BMessageRunner;
class BWebKitView;
class BWebKitContext;

namespace summit {
constexpr uint32 kTranslationStatus = 'ptst';
constexpr uint32 kTranslatePage = 'ptgo';
constexpr uint32 kRestoreTranslation = 'ptre';
constexpr uint32 kDismissTranslation = 'ptdi';
constexpr uint32 kTranslationTick = 'pttk';

const std::string& TranslationDocumentScript();
const std::vector<TranslationModel>& AvailableTranslationModels();
std::string PreferredTranslationLanguage();
class SharedProfile;
// Where pages and text are translated to (#334): the profile's choice, or
// the system's first language.
std::string TranslationTarget(const SharedProfile&);
// The downloaded models' folder beside the profile.
std::filesystem::path TranslationCache(const SharedProfile&);
// Every language of the models, English included, by name.
std::vector<std::string> TranslationLanguages();
// A language's pack (#334): its models to and from English, their size,
// and whether all their files are downloaded.
struct LanguagePack {
    std::string code;
    std::vector<TranslationModel> models;
    uint64_t size = 0;
    bool downloaded = false;
};
std::vector<LanguagePack> LanguagePacks(const std::filesystem::path& cache);
// Removes a pack's files (those no other downloaded pack uses); the bytes
// freed.
uint64_t RemoveLanguagePack(const std::string& code, const std::filesystem::path& cache);
// Sent to a window by the translate button, the menu and the windows.
constexpr uint32 kTranslateButton = 'ptbn';
constexpr uint32 kTranslateMenuCommand = 'ptmc';
constexpr uint32 kTranslateSelection = 'ptsl';
constexpr uint32 kShowTranslateWindow = 'ptsw';
constexpr uint32 kShowLanguagePreferences = 'ptlp';
// Called by the application looper: WebKit contexts must be created there.
bool HandleTranslationContextMessage(BMessage*);
struct TranslationContextRequest;

// One local worker per browser window, in its own private WebKit context.
// All methods run on the owner window's looper. Downloads own their state
// independently and can finish cancellation after a window has closed.
class PageTranslator final : public BHandler {
public:
    // Reports go to target, or to the owner window.
    explicit PageTranslator(BWindow& owner, BMessenger target = BMessenger());
    ~PageTranslator() override;
    uint64 Prepare(const std::vector<TranslationModel>& route, const std::filesystem::path& cache, bool localOnly = false);
    // Only downloads and verifies the route's files (a language pack ahead
    // of time): "downloading" while it runs, then "downloaded" or "error".
    uint64 Download(const std::vector<TranslationModel>& route, const std::filesystem::path& cache);
    void Translate(uint64 epoch, const std::string& groups);
    // Plain text (#334): reported as "text" with the translation as text.
    void TranslateText(const std::string& text);
    // The models of the route last prepared.
    const std::vector<TranslationModel>& Route() const;
    // Releases the hidden view, its worker and the models after idle
    // seconds without work (0: never); the next Prepare loads them again.
    void SetIdleRelease(int seconds) { fIdleRelease = seconds * 1000000LL; }
    void Cancel();
    bool Busy() const { return fBusy; }
    bool Ready() const { return fReady; }
    uint64 Job() const { return fJob; }
    void MessageReceived(BMessage*) override;
private:
    struct Work;
    void RequestContext();
    void StartView();
    void Report(const char* state, const std::string& text = {});
    void Resource(const BMessage&);
    BWindow& fOwner;
    BMessenger fTarget;
    BWindow* fWindow = nullptr;
    BWebKitView* fView = nullptr;
    BMessenger fViewMessenger;
    std::shared_ptr<BWebKitContext> fContext;
    std::shared_ptr<Work> fWork;
    std::shared_ptr<TranslationContextRequest> fContextRequest;
    std::unique_ptr<BMessageRunner> fTimer;
    uint64 fJob = 0;
    bigtime_t fDeadline = 0;
    bigtime_t fIdleRelease = 0, fLastWork = 0;
    bool fBusy = false, fReady = false, fDownloadOnly = false;
    std::string fOrigin;
};
}
#endif
