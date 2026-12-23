#pragma once

#include "Browser.h"
#include "LoopbackServer.h"
#include "core/TranslationModels.h"
#include <atomic>
#include <nlohmann/json.hpp>

namespace summit::win {

// Translating pages on this computer (docs/page-translation.md), with the
// page script, the language detector, the offer rules and the pinned models
// of the other ports. A page's text goes to Mozilla's Bergamot translator in
// a hidden page of Summit's own: a session in memory, a content policy that
// lets it reach only its own files, which a server on this computer hands it
// at a secret address (Windows' engine has no URL schemes of an app's own).
// No page text leaves the computer.
class Translation {
public:
    explicit Translation(Application&);
    ~Translation();

    // The tab shows another page; its page is there (it is sampled when the
    // tab is the selected one); the tab or its page went.
    void committed(Tab&);
    void loaded(Tab&);
    void gone(Tab&);

    // Translate Page: the page is sampled again and offered whatever the
    // rules say, or the notice says why it cannot be.
    void translatePage(Tab&);

    // The button in the address field.
    bool offered(const Tab&) const;
    bool active(const Tab&) const;
    using Notice = TranslationNotice;
    std::optional<Notice> notice(const Tab&) const;
    // The button's menu.
    void menu(Tab&, POINT screen);
    // "translate", "restore", "dismiss", "from" and "to" (code: the
    // language), "always", "never", "never-site", "offer".
    void command(Tab&, const std::string& command, const std::string& code = {});

    // Before Reader view reads the page: a page that is translated in part
    // gets its own text back, so that an article is in one language.
    void beforeReader(Tab&);

    // Translate text and Translate selection: with the models and translator
    // of pages. from: "" to detect it. done gets the translation and its
    // languages, or an error, once; progress what is being prepared. A page
    // translation in progress stops. cancelText(): done is not called.
    struct TextResult {
        std::string translation, from, to, error;
    };
    void translateText(const std::string& text, const std::string& from, const std::string& to,
        std::function<void(const std::string&)> progress, std::function<void(const TextResult&)> done);
    void cancelText();
    // The language pages go to.
    std::string target() const;

    // The languages there are models for, by name.
    static std::vector<std::string> languages();

private:
    struct State {
        // Bumped by each page: answers for an earlier one are dropped.
        uint64_t generation = 0, request = 0;
        std::string action, phase, message, from, to;
        // Batches the translator has, the next one read meanwhile (#618),
        // and translations waiting for the page's script (values, ids).
        std::string pendingIDs, aheadGroups, aheadIDs;
        std::vector<std::pair<std::string, std::string>> results;
        bool active = false, dismissed = false, truncated = false, probed = false;
        uint64_t epoch = 0, job = 0;
        int probeAttempts = 0;
        int64_t probeAfter = 0;
    };
    struct Work;
    struct TextJob {
        std::string text, from, to;
        std::function<void(const std::string&)> progress;
        std::function<void(const TextResult&)> done;
    };
    enum class Call { Configure, Translate, Text };

    State& state(const Tab& tab) { return fStates[tab.id]; }
    const State* existing(const Tab&) const;
    void changed(Tab&);
    void probe(Tab&, bool manual);
    void script(Tab&, const char* action, const std::string& expression, bool library = false);
    void answered(Tab&, State&, const std::string& action, const std::string& text);
    void sampled(Tab&, State&, bool manual, const nlohmann::json& result);
    void collected(Tab&, State&, const nlohmann::json& result);
    void start(Tab&);
    void restore(Tab&);
    void cancel(Tab&, bool invalidated);
    void prepare(Tab&);
    void fail(Tab&, const std::string& text);
    bool applyNext(Tab&);
    void ensureTick();
    bool tick();

    // The translator: its models, its page and that page's answers.
    uint64_t prepareModels(const std::vector<TranslationModel>& route);
    void progressed(uint64_t job, uint64_t bytes, uint64_t total);
    void prepared(uint64_t job, const std::string& error);
    void startPage();
    void stopTranslator();
    void configure();
    void translateGroups(uint64_t epoch, const std::string& groups);
    void call(Call, const std::string& body);
    void result(uint64_t job, Call, const std::optional<std::string>& text);
    void report(const std::string& status, const std::string& text = {});
    void runText();
    void finishText(const std::string& translation, const std::string& error);

    Application& fApp;
    // Work on other threads and the engine's answers hold this weakly.
    std::shared_ptr<Translation*> fSelf;
    std::map<int64_t, State> fStates;
    uint64_t fNextRequest = 0;
    UINT_PTR fTick = 0;

    int64_t fTab = 0; // the tab the translator works for
    std::unique_ptr<TextJob> fText; // or the text it does
    std::string fRoute; // the languages it is prepared for
    uint64_t fJob = 0;
    std::shared_ptr<Work> fWork;
    std::unique_ptr<LoopbackServer> fServer;
    HWND fHost = nullptr;
    Owned<WKViewRef> fView;
    WKPageRef fPage = nullptr;
    bool fReady = false, fBusy = false;
    int64_t fDeadline = 0, fLastWork = 0;
};
}
