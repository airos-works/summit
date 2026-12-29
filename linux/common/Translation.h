// Summit for Linux: translating pages on this computer (#334), as air/OS's
// BrowserWindowTranslation and PageTranslator do it.
//
// After a page loads, a script in the isolated world "summit-translation"
// (resources/translation/document.js) samples its text; the shared detector
// (core/PageLanguage) names its language. When it is not the language pages
// go to (Preferences, else the system's), and the offer rules (core/Profile's
// DecideTranslation: the site's, the language's, whether pages are offered)
// allow, the tab offers to translate (notice()) and shows the translate
// button (button(), menu()).
//
// Translating downloads the language pair's models once (pinned in
// resources/translation/models.json, checked by size and SHA-256, kept in
// the data folder's TranslationModels), then runs Mozilla's Bergamot
// translator (WebAssembly) in a hidden page of Summit's own, with an
// ephemeral session, a random summit-translate: origin and a self-only
// content security policy. The page script hands it the page's text in
// batches and writes the translations back; Show Original restores the
// page's own text. No page text leaves the computer.
#pragma once

#include "core/TranslationModels.h"

#include <wpe/webkit.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;

class Translation {
public:
    explicit Translation(Browser&);
    ~Translation();

    // A load started (the page's translation is gone), finished (the page
    // is sampled), or the tab went.
    void tabLoadStarted(Tab&);
    void tabLoaded(Tab&);
    void tabRemoved(Tab&);
    // A page was made: its isolated world is kept for it (the engine
    // drops a named world nothing refers to, and the page script's state
    // with it).
    void pageCreated(WebKitWebView*);
    // The menu's Translate Page…: the page is sampled again and offered
    // whatever the rules say, or told why it cannot be.
    void translatePage(Tab&);

    // The translate button: whether it shows, whether the page is
    // translated, its tooltip.
    struct Button {
        bool visible = false, active = false;
        std::string tip;
    };
    Button button(const Tab&) const;

    // The line over the page: a text and its buttons, each a command for
    // command().
    struct Notice {
        std::string text;
        std::vector<std::pair<std::string, std::string>> buttons; // label, command
    };
    std::optional<Notice> notice(const Tab&) const;

    // The translate button's menu. An item with children is a submenu; one
    // with an empty label a separator; a disabled one a heading. Choosing
    // one calls command(tab, item.command, item.code).
    struct MenuItem {
        std::string label, command, code;
        bool checked = false, checkable = false, enabled = true;
        std::vector<MenuItem> children;
    };
    std::vector<MenuItem> menu(const Tab&) const;

    // "translate", "restore", "dismiss", "from"/"to" (code: the language),
    // "always", "never", "never-site", "offer".
    void command(Tab&, const std::string& command, const std::string& code = {});

    // Before Reader view takes the tab's article: a page translated only in
    // part gets its own text back (settle() in document.js). The page runs
    // this before the script that takes the article.
    void beforeReader(Tab&);

    // For Preferences: the languages there are models for (codes, by name),
    // and a code's name.
    static std::vector<std::string> languages();
    static std::string languageName(const std::string& code);

    // The language packs (#952), as air/OS's Preferences: got ahead of time
    // or removed. One download at a time; it goes on when Preferences close,
    // and what went wrong with the last stays until the next or a removal.
    struct PackDownload {
        std::string code; // the language, "" for none
        uint64_t bytes = 0, total = 0;
        std::string error;
    };
    std::vector<summit::LanguagePack> packs() const;
    const PackDownload& packDownload() const { return fPack; }
    void downloadPack(const std::string& code);
    void cancelPack();
    // The text to show: how much is free, or why it stays.
    std::string removePack(const std::string& code);

    // Translate Text… and Translate Selection (#334, as air/OS's
    // TranslateWindow): text translated on this computer with the same
    // models and translator as pages. from: the text's language, "" to
    // detect it; to: "" for the language pages go to. done gets the
    // translation and the languages used, or an error, once, on the main
    // thread. A newer request replaces an unfinished one (which gets no
    // answer), and a page translation in progress stops.
    struct TextResult {
        std::string translation, from, to, error;
    };
    void translateText(const std::string& text, const std::string& from, const std::string& to, std::function<void(const TextResult&)> done);
    // The language pages go to (Preferences, else the system's).
    std::string targetLanguage() const;

private:
    struct State {
        bool localOnly = false;
        // Bumped by each load: answers for an earlier page are dropped.
        uint64_t generation = 0;
        uint64_t request = 0;
        std::string action;
        std::string phase, message, from, to, pendingIDs;
        // #618: the next batch, read while the translator works on the one
        // in pendingIDs; translations waiting for the tab's script (values,
        // their ids).
        std::string aheadGroups, aheadIDs;
        std::vector<std::pair<std::string, std::string>> results;
        bool active = false, dismissed = false, truncated = false, probed = false;
        uint64_t epoch = 0, job = 0;
        int probeAttempts = 0;
        int64_t probeAfter = 0;
    };
    struct Work;

    Tab* findTab(uint64_t id) const;
    State& state(const Tab&);
    const State* existing(const Tab&) const;
    void changed(Tab&);
    void probe(Tab&, bool manual);
    void script(Tab&, const char* action, const std::string& expression, bool library = false);
    void scriptResult(Tab&, State&, const std::string& action, const std::string& text, bool failed);
    void start(Tab&, bool localOnly = false);
    void restore(Tab&);
    void cancel(Tab&, bool invalidated);
    void prepare(Tab&);
    void fail(Tab&, const std::string& text);
    bool applyNext(Tab&);
    void ensureTick();
    bool tick();

    // Translate Text (translateText): the request, and running it once the
    // translator has its models.
    struct TextJob {
        std::string text, from, to, key;
        std::function<void(const TextResult&)> done;
    };
    std::unique_ptr<TextJob> fText;
    std::string fRouteKey; // the models the translator has ("from>to")
    void runText();
    void finishText(const std::string& translation, const std::string& error);

    // The translator: the hidden page, its downloads, its answers.
    uint64_t prepareModels(const std::vector<summit::TranslationModel>& route, bool localOnly = false);
    static std::string Prepare(Work&, bool localOnly, const std::function<void(uint64_t bytes, uint64_t total)>& progress);
    void cancelTranslator();
    void startView();
    void configure();
    void translateGroups(uint64_t epoch, const std::string& groups);
    void report(const std::string& state, const std::string& text = {});
    void modelsProgress(uint64_t job, uint64_t bytes, uint64_t total);
    void modelsReady(uint64_t job, const std::string& error);
    void serve(WebKitURISchemeRequest*);
    void javascriptResult(uint64_t job, int kind, JSCValue*, GError*);

    Browser& fBrowser;
    std::shared_ptr<bool> fAlive;
    std::map<uint64_t, State> fStates;
    uint64_t fNextRequest = 0;
    guint fTick = 0;

    uint64_t fTranslationTab = 0;
    uint64_t fJob = 0;
    std::shared_ptr<Work> fWork;
    std::shared_ptr<Work> fPackWork;
    PackDownload fPack;
    WebKitWebView* fView = nullptr;
    WebKitNetworkSession* fSession = nullptr;
    std::string fOrigin;
    bool fReady = false, fBusy = false;
    int64_t fDeadline = 0, fLastWork = 0;
};

} // namespace summit::desktop
