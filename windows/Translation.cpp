#include "Translation.h"
#include "MainThread.h"
#include "Menu.h"
#include "Preferences.h"
#include "Script.h"
#include "WindowsTrust.h"
#include "core/Address.h"
#include "core/NetworkSettings.h"
#include "core/OwnConnections.h"
#include "core/PageLanguage.h"
#include <WebKit/WKContextConfigurationRef.h>
#include <WebKit/WKFramePolicyListener.h>
#include <WebKit/WKMutableDictionary.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKPageConfigurationRef.h>
#include <WebKit/WKPageFullScreenClient.h>
#include <WebKit/WKPageNavigationClient.h>
#include <WebKit/WKPreferencesRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>
#include <WebKit/WKUserContentControllerRef.h>
#include <WebKit/WKWebsiteDataStoreRef.h>
#include <WebKit/WKWebsiteDataStoreRefCurl.h>
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <array>
#include <cstdio>
#include <fstream>
#include <set>
#include <thread>

// engine/windows/tor.patch: the store gets a network process of its own.
extern "C" __declspec(dllimport) bool WKSummitWebsiteDataStoreUseOwnNetworkProcess(WKWebsiteDataStoreRef);

namespace summit::win {
using json = nlohmann::json;

namespace {
constexpr wchar_t kWorld[] = L"summit-translation";
constexpr const char* kPolicy = "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; worker-src 'self'; connect-src 'self'; "
                                "base-uri 'none'; form-action 'none'; frame-src 'none'";
constexpr int64_t kSecond = 1000;
// The hidden page and its models (hundreds of MB for two of them) go after
// five minutes without new text.
constexpr int64_t kIdleRelease = 300 * kSecond;
constexpr size_t kMostAnswer = 1000000;

int64_t now() { return int64_t(GetTickCount64()); }

const std::vector<TranslationModel>& models()
{
    static const auto all = ReadTranslationModels(builtIn(L"TRANSLATIONMODELS"));
    return all;
}

bool web(const std::string& url) { return url.starts_with("https://") || url.starts_with("http://"); }

// The first of Windows' display languages.
std::string systemLanguage()
{
    ULONG count = 0, size = 0;
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &size) || !size) return {};
    std::wstring names(size, L'\0');
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, names.data(), &size)) return {};
    return PageLanguageKey(utf8(names.c_str()));
}

std::string targetOf(const Profile& profile)
{
    return profile.translation.target.empty() ? systemLanguage() : PageLanguageKey(profile.translation.target);
}

bool verified(const fs::path& path, const TranslationModelFile& expected, const std::atomic<bool>& cancelled)
{
    std::error_code error;
    if (fs::file_size(path, error) != expected.size || error) return false;
    std::ifstream file(path, std::ios::binary);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!file || !digest || EVP_DigestInit_ex(digest.get(), EVP_sha256(), nullptr) != 1) return false;
    std::vector<char> buffer(1 << 18);
    uint64_t read = 0;
    while (file && !cancelled) {
        file.read(buffer.data(), std::streamsize(buffer.size()));
        const auto count = file.gcount();
        read += uint64_t(count);
        if (count && EVP_DigestUpdate(digest.get(), buffer.data(), size_t(count)) != 1) return false;
    }
    if (cancelled || !file.eof() || read != expected.size) return false;
    std::array<unsigned char, EVP_MAX_MD_SIZE> hash;
    unsigned length = 0;
    if (EVP_DigestFinal_ex(digest.get(), hash.data(), &length) != 1 || length != 32) return false;
    std::string hex;
    for (unsigned i = 0; i < length; ++i) {
        hex += "0123456789abcdef"[hash[i] >> 4];
        hex += "0123456789abcdef"[hash[i] & 15];
    }
    return hex == expected.sha256;
}

struct Transfer {
    std::ofstream& file;
    const std::atomic<bool>& cancelled;
    uint64_t size, count = 0;
    std::function<void(uint64_t)> progress;
    int64_t told = 0;
};

void fetch(const TranslationModelFile& model, const fs::path& path, const std::atomic<bool>& cancelled, std::function<void(uint64_t)> progress)
{
    // One of Summit's own connections (#625), asked for by the person.
    if (!OwnConnectionAllowed("translation-models")) throw std::runtime_error(OwnConnectionOffText("translation-models"));
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error("Could not create the language cache file.");
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle) throw std::runtime_error("Could not start the language download.");
    auto* easy = handle.get();
    Transfer transfer { file, cancelled, model.size, 0, std::move(progress) };
    curl_easy_setopt(easy, CURLOPT_URL, model.url.c_str());
    network::ApplyToCurl(easy, model.url);
    curl_easy_setopt(easy, CURLOPT_USERAGENT, network::kBackgroundUserAgent);
    curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(easy, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
    curl_easy_setopt(easy, CURLOPT_SSL_CTX_FUNCTION, +[](CURL*, void* context, void*) {
        Summit::enableWindowsRootUpdates(static_cast<ssl_ctx_st*>(context));
        return CURLE_OK;
    });
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(easy, CURLOPT_TIMEOUT, 180L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(easy, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, +[](char* data, size_t width, size_t n, void* context) -> size_t {
        auto& transfer = *static_cast<Transfer*>(context);
        const size_t bytes = width * n;
        if (transfer.cancelled || bytes > transfer.size - transfer.count || !transfer.file.write(data, std::streamsize(bytes))) return 0;
        transfer.count += bytes;
        if (now() - transfer.told > kSecond / 4) {
            transfer.told = now();
            transfer.progress(transfer.count);
        }
        return bytes;
    });
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, +[](void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        return static_cast<Transfer*>(context)->cancelled ? 1 : 0;
    });
    const auto done = curl_easy_perform(easy);
    long status = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
    file.close();
    if (cancelled) return;
    if (done != CURLE_OK || status != 200) throw std::runtime_error("Could not download language files. Check your connection and try again.");
    if (!file || transfer.count != model.size || !verified(path, model, cancelled))
        throw std::runtime_error("The downloaded language file failed verification. Please try again.");
}

const wchar_t* resourceOf(std::string_view path)
{
    if (path == "index.html") return L"TRANSLATIONPAGE";
    if (path == "service.js") return L"TRANSLATIONSERVICE";
    if (path == "bergamot/translator-worker.js") return L"TRANSLATIONWORKER";
    if (path == "bergamot/bergamot-translator-worker.js") return L"BERGAMOTWORKER";
    if (path == "bergamot/bergamot-translator-worker.wasm") return L"BERGAMOTWASM";
    return nullptr;
}

// A resource where it is mapped: no copy.
std::string_view mapped(const wchar_t* name)
{
    auto found = FindResourceW(nullptr, name, RT_RCDATA);
    auto loaded = found ? LoadResource(nullptr, found) : nullptr;
    auto* data = loaded ? static_cast<const char*>(LockResource(loaded)) : nullptr;
    return data ? std::string_view(data, SizeofResource(nullptr, found)) : std::string_view();
}
}

// Shared with the thread that prepares the models and with the server.
struct Translation::Work {
    std::atomic<bool> cancelled { false };
    std::vector<TranslationModel> route;
    std::map<std::string, TranslationModelFile> files;
    fs::path cache;
    // "/<secret>/"; set before the server starts.
    std::string root;

    LoopbackResponse serve(const LoopbackRequest& request) const
    {
        if (cancelled || request.method != "GET" || !request.path.starts_with(root)) return {};
        const auto path = std::string_view(request.path).substr(root.size());
        LoopbackResponse response;
        const char* type = "application/octet-stream";
        if (const auto* name = resourceOf(path)) {
            response.fixed = mapped(name);
            if (response.fixed.empty()) return {};
            type = path.ends_with(".html") ? "text/html; charset=utf-8" : path.ends_with(".js") ? "text/javascript" : "application/wasm";
        } else if (path.starts_with("models/")) {
            // Verified when prepared; the size again here.
            const auto found = files.find(std::string(path.substr(7)));
            if (found == files.end()) return {};
            std::error_code error;
            response.file = cache / found->first;
            response.fileSize = fs::file_size(response.file, error);
            if (error || response.fileSize != found->second.size) return {};
        } else return {};
        response.status = 200;
        response.headers = { { "Content-Type", type }, { "Cache-Control", "no-store" }, { "X-Content-Type-Options", "nosniff" },
            { "Referrer-Policy", "no-referrer" }, { "Cross-Origin-Resource-Policy", "same-origin" }, { "Content-Security-Policy", kPolicy } };
        return response;
    }
};

Translation::Translation(Application& app) : fApp(app), fSelf(std::make_shared<Translation*>(this)) { }

Translation::~Translation()
{
    if (fTick) KillTimer(nullptr, fTick);
    stopTranslator();
}

std::vector<std::string> Translation::languages()
{
    std::set<std::string> codes;
    for (const auto& model : models()) {
        codes.insert(model.from);
        codes.insert(model.to);
    }
    std::vector<std::string> sorted(codes.begin(), codes.end());
    std::ranges::sort(sorted, {}, TranslationLanguageName);
    return sorted;
}

const Translation::State* Translation::existing(const Tab& tab) const
{
    const auto found = fStates.find(tab.id);
    return found == fStates.end() ? nullptr : &found->second;
}

void Translation::changed(Tab& tab) { tab.window.translationChanged(tab); }

void Translation::committed(Tab& tab)
{
    const auto found = fStates.find(tab.id);
    if (found == fStates.end()) return;
    if (fTab == tab.id) {
        stopTranslator();
        fTab = 0;
    }
    const auto generation = found->second.generation + 1;
    found->second = {};
    found->second.generation = generation;
}

void Translation::loaded(Tab& tab)
{
    if (tab.window.tab() == &tab) probe(tab, false);
}

void Translation::gone(Tab& tab)
{
    if (fTab == tab.id) {
        stopTranslator();
        fTab = 0;
    }
    fStates.erase(tab.id);
}

void Translation::translatePage(Tab& tab)
{
    // Not in Tor windows (#556): the models come over Summit's own connection.
    if (tab.window.tor) return;
    if (auto& state = this->state(tab); state.active) {
        state.dismissed = false;
        changed(tab);
        return;
    }
    probe(tab, true);
}

// ---- The page's side ----

void Translation::script(Tab& tab, const char* action, const std::string& expression, bool library)
{
    auto& state = this->state(tab);
    if (!tab.page || tab.loading || tab.failed) return;
    static const auto document = builtIn(L"TRANSLATIONDOCUMENT");
    state.request = ++fNextRequest;
    state.action = action;
    askWorld(tab, kWorld, (library ? document + "\n" : std::string()) + "JSON.stringify(" + expression + ")",
        [self = std::weak_ptr(fSelf), generation = state.generation, request = state.request](Tab& tab, std::optional<std::string> answer) {
            const auto alive = self.lock();
            if (!alive) return;
            auto& all = (*alive)->fStates;
            const auto found = all.find(tab.id);
            if (found == all.end() || found->second.request != request || found->second.generation != generation) return;
            auto& state = found->second;
            state.request = 0;
            const auto action = std::exchange(state.action, {});
            if (tab.loading || tab.failed) {
                // On its way to another page: this one is asked again if it stays.
                if (action == "begin") state.phase = "offered";
                else if (action == "probe") state.probed = false;
                return;
            }
            (*alive)->answered(tab, state, action, answer.value_or(std::string()));
        });
}

void Translation::probe(Tab& tab, bool manual)
{
    auto& state = this->state(tab);
    const auto& url = tab.record.url;
    if (!tab.page || tab.window.tor || tab.loading || tab.failed || tab.readerActive || state.request || (!manual && state.probed)
        || !web(url) || models().empty()) {
        if (manual && (tab.readerActive || !web(url))) {
            state.phase = "error";
            state.message = tab.readerActive ? "Leave Reader view to translate the page." : "Only web pages can be translated.";
            state.dismissed = false;
            changed(tab);
        }
        return;
    }
    state.probed = true;
    state.probeAfter = 0;
    ++state.probeAttempts;
    // A page that says it is in the language wanted is not read (#219).
    const auto target = manual ? std::string() : targetOf(fApp.profile);
    script(tab, manual ? "manual-probe" : "probe",
        target.empty() ? "__summitTranslation.sample()" : "__summitTranslation.sample(16384," + json(target).dump() + ")", true);
}

void Translation::fail(Tab& tab, const std::string& text)
{
    auto& state = this->state(tab);
    cancel(tab, false);
    state.phase = "error";
    state.message = text;
    state.dismissed = false;
    changed(tab);
}

void Translation::answered(Tab& tab, State& state, const std::string& action, const std::string& text)
{
    const auto result = text.size() <= kMostAnswer ? json::parse(text, nullptr, false) : json();
    if (!result.is_object()) {
        if (action != "probe") fail(tab, "Could not read this page for translation.");
        return;
    }
    try {
        if (action == "probe" || action == "manual-probe") sampled(tab, state, action == "manual-probe", result);
        else if (action == "begin") {
            state.epoch = result.at("epoch").get<uint64_t>();
            state.active = result.value("active", false);
            if (state.active) prepare(tab);
            else fail(tab, "This page could not start translation.");
            return;
        } else if (action == "settle" && result.value("active", false)) {
            // Translated as a whole: it stays so.
        } else if (action == "restore" || action == "settle") {
            state.active = false;
            state.epoch = result.value("epoch", uint64_t(0));
            state.phase = "offered";
            state.message.clear();
            state.dismissed = true;
        } else if (action == "collect") {
            if (!state.active || result.value("epoch", uint64_t(0)) != state.epoch) return;
            collected(tab, state, result);
            return;
        } else if (action == "apply") {
            state.truncated = result.value("truncated", false);
            // Then the next batch, ahead of the translator if it is busy.
            if (!applyNext(tab) && state.active && tab.window.tab() == &tab && state.aheadGroups.empty() && fTab == tab.id && fReady)
                script(tab, "collect", "__summitTranslation.collect()");
        }
    } catch (const std::exception&) {
        fail(tab, "Could not process this page for translation.");
        return;
    }
    changed(tab);
}

void Translation::sampled(Tab& tab, State& state, bool manual, const json& result)
{
    const auto& url = tab.record.url;
    if (result.value("url", "") != url) return;
    if (!manual && tab.window.tab() != &tab) {
        state.probed = false;
        return;
    }
    if (result.value("active", false)) {
        state.active = true;
        state.phase = "translated";
        state.epoch = result.value("epoch", uint64_t(0));
        state.from = PageLanguageKey(result.value("source", ""));
        state.to = PageLanguageKey(result.value("target", ""));
        state.truncated = result.value("truncated", false);
        ensureTick();
        return;
    }
    // Already in the language translations go to: nothing to offer.
    if (result.value("declaredTarget", false)) return;
    const auto detected = DetectPageLanguage(result.value("text", ""));
    auto target = targetOf(fApp.profile);
    if (target.empty() && result.contains("languages") && result["languages"].is_array())
        target = PreferredPageLanguage(result["languages"].get<std::vector<std::string>>());
    if (PageNeedsTranslation(detected, target) && !TranslationRoute(models(), detected.code, target).empty()) {
        state.from = detected.code;
        state.to = target;
        state.dismissed = false;
        // The rules (#334): the site's, then the language's, then whether
        // pages are offered. Asked for, it is offered whatever they say.
        const auto decision = manual ? TranslationOffer::Offer
            : DecideTranslation(fApp.profile.translation, PageLanguageKey(detected.code), CrossSiteCookieSite(url), false);
        state.phase = decision == TranslationOffer::None ? "available" : "offered";
        if (decision == TranslationOffer::Automatic) start(tab);
    } else if (manual) {
        state.from.clear();
        state.to.clear();
        state.phase = "error";
        state.dismissed = false;
        state.message = !detected.reliable ? "There is not enough text to determine this page’s language."
            : target.empty()               ? "Choose the language to translate to in Preferences first."
            : detected.code == target      ? "This page is already in " + TranslationLanguageName(target) + "."
                                           : "Translation from " + TranslationLanguageName(detected.code) + " to " + TranslationLanguageName(target)
                                                 + " is not available.";
    } else if (!detected.reliable && state.probeAttempts < 4) {
        // Some applications render their article after the load event: a few
        // more looks, no idle polling.
        state.probeAfter = now() + state.probeAttempts * 2 * kSecond;
        ensureTick();
    }
}

void Translation::collected(Tab& tab, State& state, const json& result)
{
    const auto& groups = result.at("groups");
    state.truncated = result.value("truncated", false);
    if (!groups.is_array() || groups.size() > 256) {
        fail(tab, "This page has too much text in one translation batch.");
        return;
    }
    // The translator still has a batch: this was read ahead of it.
    const bool translating = fTab == tab.id && fBusy;
    if (groups.empty()) {
        // Nothing more for now: done once the batches out have come back.
        if (!translating && state.pendingIDs.empty() && state.results.empty()) {
            if (!result.value("translated", uint64_t(0))) {
                fail(tab, "No translatable text was found on this page.");
                return;
            }
            state.phase = "translated";
            state.message.clear();
        }
    } else {
        json ids = json::array();
        for (const auto& group : groups)
            for (const auto& id : group.at("ids")) ids.push_back(id);
        state.phase = "working";
        state.message = "Translating to " + TranslationLanguageName(state.to) + "…";
        if (fTab != tab.id || !fReady) {
            state.aheadIDs = ids.dump(); // Released by the cancel.
            cancel(tab, false);
            prepare(tab);
            return;
        }
        if (translating) {
            state.aheadGroups = groups.dump();
            state.aheadIDs = ids.dump();
        } else {
            state.pendingIDs = ids.dump();
            translateGroups(state.epoch, groups.dump());
            // The next batch is read while the translator works on this one.
            if (tab.window.tab() == &tab) script(tab, "collect", "__summitTranslation.collect()");
        }
    }
    applyNext(tab);
    changed(tab);
}

// Puts the next translation that waits into the page (#618), unless a script
// of the tab's is out: one at a time, and this runs again when it answers.
bool Translation::applyNext(Tab& tab)
{
    auto& state = this->state(tab);
    if (state.request || !state.active || state.results.empty()) return false;
    const auto values = std::move(state.results.front().first);
    state.results.erase(state.results.begin());
    script(tab, "apply", "__summitTranslation.apply(" + std::to_string(state.epoch) + "," + values + ")");
    return true;
}

void Translation::start(Tab& tab)
{
    auto& state = this->state(tab);
    if (tab.loading || state.request || TranslationRoute(models(), state.from, state.to).empty()) return;
    cancel(tab, false);
    state.phase = "working";
    state.message = "Preparing page…";
    state.dismissed = false;
    script(tab, "begin", "__summitTranslation.begin(" + json(state.from).dump() + "," + json(state.to).dump() + ")", true);
    changed(tab);
}

void Translation::restore(Tab& tab)
{
    cancel(tab, false);
    state(tab).dismissed = false;
    script(tab, "restore", "globalThis.__summitTranslation?.restore() || {}");
}

void Translation::cancel(Tab& tab, bool invalidated)
{
    auto& state = this->state(tab);
    if (fTab == tab.id) {
        stopTranslator();
        fTab = 0;
    }
    state.request = state.job = 0;
    // The batches read and not yet in the page are read again later (an
    // apply already sent runs first and releases its own).
    json pending = json::array();
    std::vector<const std::string*> lists { &state.pendingIDs, &state.aheadIDs };
    for (const auto& one : state.results) lists.push_back(&one.second);
    for (const auto* one : lists)
        if (const auto ids = json::parse(*one, nullptr, false); ids.is_array()) pending.insert(pending.end(), ids.begin(), ids.end());
    if (!invalidated && !pending.empty() && tab.page)
        askWorld(tab, kWorld, "globalThis.__summitTranslation?.fail(" + std::to_string(state.epoch) + "," + pending.dump() + ")", {});
    state.pendingIDs.clear();
    state.aheadGroups.clear();
    state.aheadIDs.clear();
    state.results.clear();
    if (!invalidated && state.active && (state.phase == "working" || state.phase == "downloading")) state.phase = "translated";
}

void Translation::prepare(Tab& tab)
{
    // The translator is one: another tab's work stops.
    if (fTab && fTab != tab.id)
        if (auto* other = tabWithID(fTab)) {
            cancel(*other, false);
            changed(*other);
        }
    ensureTick();
    auto& state = this->state(tab);
    state.phase = "downloading";
    state.message = "Preparing language files…";
    fTab = tab.id;
    if (fText) finishText({}, "Stopped: a page is being translated.");
    fRoute = state.from + ">" + state.to;
    state.job = prepareModels(TranslationRoute(models(), state.from, state.to));
    if (!fWork) fail(tab, "This language pair is not available for local translation.");
    else changed(tab);
}

void Translation::ensureTick()
{
    if (fTick) return;
    fTick = SetTimer(nullptr, 0, 1000, [](HWND, UINT, UINT_PTR timer, DWORD) {
        auto* self = Application::shared ? Application::shared->translation.get() : nullptr;
        if (!self || self->fTick != timer || self->tick()) return;
        KillTimer(nullptr, timer);
        self->fTick = 0;
    });
}

// Once a second while a page is translated or to be looked at again: new text
// on the shown translated page, the translator's deadlines and its release.
bool Translation::tick()
{
    const auto time = now();
    if (fBusy && fDeadline && time > fDeadline) {
        if (auto* tab = tabWithID(fTab)) fail(*tab, "Local translation took too long. Please try again.");
        else {
            stopTranslator();
            if (fText) finishText({}, "Local translation took too long. Please try again.");
        }
    } else if (fReady && !fBusy && fLastWork && time - fLastWork > kIdleRelease) {
        stopTranslator();
        fTab = 0;
        fLastWork = 0;
    }
    bool needed = fPage || fWork;
    for (const auto& window : fApp.windows) {
        for (const auto& tab : window->tabs)
            if (const auto* state = existing(*tab); state && (state->active || state->probeAfter)) needed = true;
        auto* tab = window->closing ? nullptr : window->tab();
        if (!tab || !tab->page || tab->loading || tab->failed || !existing(*tab)) continue;
        auto& state = this->state(*tab);
        if (!state.active && state.probeAfter && time >= state.probeAfter && !state.request) {
            state.probed = false;
            probe(*tab, false);
            continue;
        }
        if (!state.active || state.request || (state.phase != "working" && state.phase != "translated")) continue;
        // A translated page whose translator was released looks for new text
        // first; only when there is some is the translator prepared again.
        if ((fTab != tab->id || !fReady) && state.phase == "working") {
            prepare(*tab);
            continue;
        }
        if (fBusy || (fTab && fTab != tab->id) || !state.aheadGroups.empty() || !state.results.empty()) continue;
        script(*tab, "collect", "__summitTranslation.collect()");
    }
    return needed;
}

// ---- What the window shows ----

bool Translation::offered(const Tab& tab) const
{
    const auto* state = existing(tab);
    return state && !tab.failed && !tab.readerActive && !state->from.empty() && !state->to.empty() && (state->active || !state->phase.empty());
}

bool Translation::active(const Tab& tab) const
{
    const auto* state = existing(tab);
    return state && state->active;
}

std::optional<Translation::Notice> Translation::notice(const Tab& tab) const
{
    const auto* state = existing(tab);
    if (!state || state->phase.empty() || state->dismissed || tab.failed) return std::nullopt;
    const auto from = TranslationLanguageName(state->from), to = TranslationLanguageName(state->to);
    if (state->phase == "offered")
        return Notice { "Translate " + from + " to " + to + "? It runs on this computer; the language files download once.",
            { { "Translate", "translate" }, { "Not now", "dismiss" } } };
    if (state->phase == "working" || state->phase == "downloading") return Notice { state->message, { { "Cancel", "restore" } } };
    if (state->phase == "translated")
        return Notice { (state->truncated ? "Part of this page was translated from " : "Translated from ") + from + " to " + to + ".",
            { { "Show original", "restore" }, { "Close", "dismiss" } } };
    if (state->phase != "error") return std::nullopt;
    Notice notice { state->message, {} };
    if (!state->from.empty() && !state->to.empty()) notice.buttons.emplace_back("Try again", "translate");
    if (state->active) notice.buttons.emplace_back("Show original", "restore");
    notice.buttons.emplace_back("Close", "dismiss");
    return notice;
}

void Translation::menu(Tab& tab, POINT screen)
{
    const auto* state = existing(tab);
    if (!state || state->from.empty()) return;
    const auto& choices = fApp.profile.translation;
    const auto language = PageLanguageKey(state->from), site = CrossSiteCookieSite(tab.record.url);
    const auto name = wide(TranslationLanguageName(state->from));
    // The tab may be gone when an item is chosen.
    auto run = [this, id = tab.id](const char* command, std::string code = {}) {
        return [this, id, command, code] {
            if (auto* tab = tabWithID(id)) this->command(*tab, command, code);
        };
    };
    PopupMenu menu;
    menu.add(L"This page is in " + name, {}, false);
    menu.separator();
    if (state->active) menu.add(L"&Show original", run("restore"));
    else menu.add(L"&Translate to " + wide(TranslationLanguageName(state->to)), run("translate"));
    auto from = menu.sub(L"Translate &from"), to = menu.sub(L"Translate t&o");
    for (const auto& code : languages()) {
        const auto label = wide(TranslationLanguageName(code));
        from.add(label, run("from", code), true, code == state->from, true);
        to.add(label, run("to", code), true, code == state->to, true);
    }
    menu.separator();
    // Private windows leave no rules behind.
    const bool kept = !tab.window.privateMode;
    menu.add(L"&Always translate " + name, run("always"), kept, choices.always.contains(language));
    menu.add(L"&Never translate " + name, run("never"), kept, choices.never.contains(language));
    if (!site.empty()) menu.add(L"Never translate " + PopupMenu::plain(wide(site)), run("never-site"), kept, choices.neverSites.contains(site));
    menu.add(L"Offer to translate &pages", run("offer"), kept, choices.offer);
    menu.separator();
    menu.add(L"Translate te&xt…", [id = tab.id] {
        if (auto* tab = tabWithID(id)) tab->window.translateText();
    });
    menu.show(tab.window.hwnd, screen);
}

void Translation::command(Tab& tab, const std::string& command, const std::string& code)
{
    auto& state = this->state(tab);
    auto& choices = fApp.profile.translation;
    // Turns one in a set of rules over; whether it is there now.
    auto flip = [&](std::set<std::string>& rules, const std::string& rule) {
        const bool on = !rules.contains(rule);
        if (on) rules.insert(rule);
        else rules.erase(rule);
        fApp.schedule();
        refreshPreferences();
        return on;
    };
    // The page is not translated any more and the notice goes.
    auto quiet = [&] {
        if (state.active) restore(tab);
        state.phase = "available";
        state.dismissed = true;
        changed(tab);
    };
    const auto language = PageLanguageKey(state.from), site = CrossSiteCookieSite(tab.record.url);
    if (command == "translate") start(tab);
    else if (command == "restore") {
        // Cancelled before the page had begun.
        if (!state.active) {
            cancel(tab, false);
            state.phase = "offered";
            state.dismissed = true;
        }
        restore(tab);
        changed(tab);
    } else if (command == "dismiss") {
        state.dismissed = true;
        if (state.phase == "error" && !state.active) state.phase = state.from.empty() ? "" : "available";
        changed(tab);
    } else if (command == "from" || command == "to") {
        (command == "from" ? state.from : state.to) = code;
        if (state.from == state.to) quiet();
        else if (TranslationRoute(models(), state.from, state.to).empty())
            fail(tab, "Translation from " + TranslationLanguageName(state.from) + " to " + TranslationLanguageName(state.to) + " is not available.");
        else start(tab);
    } else if (tab.window.privateMode) return;
    else if (command == "always") {
        choices.never.erase(language);
        if (flip(choices.always, language) && !state.active) start(tab);
    } else if (command == "never") {
        choices.always.erase(language);
        if (flip(choices.never, language)) quiet();
    } else if (command == "never-site" && !site.empty()) {
        if (flip(choices.neverSites, site)) quiet();
    } else if (command == "offer") {
        choices.offer = !choices.offer;
        fApp.schedule();
        refreshPreferences();
    }
}

// ---- The translator ----

void Translation::report(const std::string& status, const std::string& text)
{
    if (fText) {
        if (status == "downloading") fText->progress(text);
        else if (status == "ready") runText();
        else {
            stopTranslator();
            finishText({}, text.empty() ? "Could not translate this text." : text);
        }
        return;
    }
    auto* tab = tabWithID(fTab);
    if (!tab) return;
    auto& state = this->state(*tab);
    if (state.job != fJob || !state.job || tab->failed) return;
    if (status == "downloading") {
        state.phase = "downloading";
        state.message = text;
    } else if (status == "ready") {
        state.phase = "working";
        state.message = "Translating to " + TranslationLanguageName(state.to) + "…";
        script(*tab, "collect", "__summitTranslation.collect()");
    } else if (status == "result") {
        const auto result = text.size() <= kMostAnswer ? json::parse(text, nullptr, false) : json();
        if (!result.is_object() || !result.contains("values") || !result["values"].is_array() || !result.contains("epoch")
            || !result["epoch"].is_number_unsigned() || result["epoch"].get<uint64_t>() != state.epoch) {
            fail(*tab, "The local translator returned incomplete text.");
            return;
        }
        // Each batch is shown as soon as it is translated (#618); the batch
        // read ahead goes to the translator at once.
        state.results.emplace_back(result["values"].dump(), std::exchange(state.pendingIDs, {}));
        if (!state.aheadGroups.empty()) {
            state.pendingIDs = std::exchange(state.aheadIDs, {});
            translateGroups(state.epoch, std::exchange(state.aheadGroups, {}));
        }
        applyNext(*tab);
    } else {
        fail(*tab, text.empty() ? "Could not translate this page." : text);
        return;
    }
    changed(*tab);
}

void Translation::stopTranslator()
{
    if (fWork) fWork->cancelled = true;
    fWork.reset();
    fReady = fBusy = false;
    fDeadline = 0;
    if (fPage) {
        // Its process and the models in it go.
        WKPageSetPageNavigationClient(fPage, nullptr);
        fPage = nullptr;
        DestroyWindow(WKViewGetWindow(fView.get()));
        fView.reset();
    }
    if (fHost) DestroyWindow(std::exchange(fHost, nullptr));
    fServer.reset();
}

uint64_t Translation::prepareModels(const std::vector<TranslationModel>& route)
{
    stopTranslator();
    ++fJob;
    if (route.empty() || route.size() > 2) return fJob;
    fWork = std::make_shared<Work>();
    fWork->route = route;
    fWork->cache = fApp.path.parent_path() / L"TranslationModels";
    for (const auto& model : route)
        for (const auto& file : model.files) fWork->files.emplace(file.sha256, file);
    fBusy = true;
    fDeadline = now() + 240 * kSecond;
    std::thread([work = fWork, self = std::weak_ptr(fSelf), job = fJob] {
        auto tell = [&](uint64_t bytes, uint64_t total) {
            onMain([self, job, bytes, total] {
                if (const auto alive = self.lock()) (*alive)->progressed(job, bytes, total);
            });
        };
        std::string error;
        try {
            fs::create_directories(work->cache);
            uint64_t total = 0, before = 0;
            for (const auto& [hash, model] : work->files) total += model.size;
            for (const auto& [hash, model] : work->files) {
                if (work->cancelled) return;
                const auto path = work->cache / hash;
                if (!verified(path, model, work->cancelled)) {
                    if (work->cancelled) return;
                    // One of this process's own: another Summit profile or
                    // an earlier, cancelled download may still write its.
                    static std::atomic<unsigned> serial { 0 };
                    const auto part = work->cache / (hash + "." + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++serial) + ".part");
                    struct Remove {
                        const fs::path& path;
                        ~Remove() { std::error_code ignored; fs::remove(path, ignored); }
                    } remove { part };
                    fetch(model, part, work->cancelled, [&](uint64_t bytes) { tell(before + bytes, total); });
                    if (work->cancelled) return;
                    fs::rename(part, path);
                }
                before += model.size;
                tell(before, total);
            }
        } catch (const fs::filesystem_error&) {
            error = "Could not write the language files.";
        } catch (const std::exception& failure) {
            error = failure.what();
        }
        if (!work->cancelled)
            onMain([self, job, error] {
                if (const auto alive = self.lock()) (*alive)->prepared(job, error);
            });
    }).detach();
    return fJob;
}

void Translation::progressed(uint64_t job, uint64_t bytes, uint64_t total)
{
    if (!fWork || job != fJob || fReady || fPage) return;
    fDeadline = now() + 240 * kSecond;
    report("downloading", "Preparing language files: " + std::to_string(bytes / 1000000) + " of " + std::to_string((total + 999999) / 1000000) + " MB…");
}

void Translation::prepared(uint64_t job, const std::string& error)
{
    if (!fWork || job != fJob) return;
    if (error.empty()) startPage();
    else report("error", error);
}

void Translation::startPage()
{
    // A secret in the address: nothing else on this computer can read the
    // translator's files, or tell which languages they are.
    std::array<unsigned char, 32> random;
    if (RAND_bytes(random.data(), int(random.size())) != 1) return report("error", "Could not create a private translation session.");
    std::string secret;
    for (auto byte : random) {
        secret += "0123456789abcdef"[byte >> 4];
        secret += "0123456789abcdef"[byte & 15];
    }
    fWork->root = "/" + secret + "/";
    fServer = std::make_unique<LoopbackServer>([work = fWork](const LoopbackRequest& request) { return work->serve(request); });
    if (!fServer->port()) return report("error", "Could not start the local translator.");

    // Its own process, a session in memory without a proxy, and no scripts
    // or settings of other pages.
    auto config = adopt(WKPageConfigurationCreate());
    auto store = adopt(WKWebsiteDataStoreCreateNonPersistentDataStore());
    // A network process has one proxy for all its sessions: without one of its
    // own this would be every page's.
    WKSummitWebsiteDataStoreUseOwnNetworkProcess(store.get());
    WKWebsiteDataStoreDisableNetworkProxySettings(store.get());
    auto preferences = adopt(WKPreferencesCreate());
    WKPreferencesSetDeveloperExtrasEnabled(preferences.get(), false);
    WKPreferencesSetPeerConnectionEnabled(preferences.get(), false);
    WKPreferencesSetMediaDevicesEnabled(preferences.get(), false);
    auto scripts = adopt(WKUserContentControllerCreate());
    // The page has loaded and waits for its models. (The handler goes with
    // the page: no call without this object, which owns it.)
    WKUserContentControllerAddScriptMessageHandler(scripts.get(), wkString(L"summitTranslation").get(),
        [](WKScriptMessageRef, WKCompletionListenerRef listener, const void* context) {
            if (listener) WKCompletionListenerComplete(listener, wkString(L"ok").get());
            static_cast<Translation*>(const_cast<void*>(context))->configure();
        }, this);
    WKPageConfigurationSetContext(config.get(), fApp.context.get());
    WKPageConfigurationSetWebsiteDataStore(config.get(), store.get());
    WKPageConfigurationSetPreferences(config.get(), preferences.get());
    WKPageConfigurationSetUserContentController(config.get(), scripts.get());
    fHost = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    fView = adopt(WKViewCreate({ 0, 0, 16, 16 }, config.get(), fHost));
    fPage = WKViewGetPage(fView.get());
    WKPageNavigationClientV0 nav {};
    nav.base = { 0, this };
    // It goes nowhere but its own page.
    nav.decidePolicyForNavigationAction = [](WKPageRef, WKNavigationActionRef action, WKFramePolicyListenerRef listener, WKTypeRef, const void* info) {
        auto& self = *static_cast<Translation*>(const_cast<void*>(info));
        const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
        if (self.fServer && self.fWork && url == "http://127.0.0.1:" + std::to_string(self.fServer->port()) + self.fWork->root + "index.html")
            WKFramePolicyListenerUse(listener);
        else WKFramePolicyListenerIgnore(listener);
    };
    // Not inside the page's own callback: the page goes.
    nav.webProcessDidCrash = [](WKPageRef, const void* info) {
        auto& self = *static_cast<Translation*>(const_cast<void*>(info));
        onMain([self = std::weak_ptr(self.fSelf), job = self.fJob] {
            if (const auto alive = self.lock(); alive && (*alive)->fJob == job && (*alive)->fPage)
                (*alive)->report("error", "The local translation process stopped. Please try again.");
        });
    };
    WKPageSetPageNavigationClient(fPage, &nav.base);
    const auto url = "http://127.0.0.1:" + std::to_string(fServer->port()) + fWork->root + "index.html";
    WKPageLoadURL(fPage, adopt(WKURLCreateWithUTF8CString(url.c_str())).get());
    fDeadline = now() + 120 * kSecond;
    report("downloading", "Starting the local translator…");
}

void Translation::configure()
{
    if (!fWork || !fPage || fReady) return;
    call(Call::Configure, "summitTranslator.configure(" + TranslationSpecification(fWork->route) + ")");
}

void Translation::translateGroups(uint64_t epoch, const std::string& groups)
{
    if (!fReady || fBusy || !fPage || groups.size() > 500000) return report("error", "The local translator is not ready.");
    fBusy = true;
    fDeadline = now() + 150 * kSecond;
    fLastWork = now();
    call(Call::Translate, "summitTranslator.translate(" + std::to_string(epoch) + "," + groups + ")");
}

void Translation::call(Call kind, const std::string& body)
{
    struct Context {
        std::weak_ptr<Translation*> self;
        uint64_t job;
        Call kind;
    };
    WKPageCallAsyncJavaScriptWithoutUserGesture(fPage, wkString(wide("return JSON.stringify(await " + body + ");")).get(),
        adopt(WKMutableDictionaryCreate()).get(), nullptr, new Context { fSelf, fJob, kind }, [](WKTypeRef value, WKErrorRef error, void* data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            std::optional<std::string> text;
            if (!error && value && WKGetTypeID(value) == WKStringGetTypeID()) text = utf8(string(static_cast<WKStringRef>(value)));
            // Later: what follows may close the page that answers here.
            onMain([self = context->self, job = context->job, kind = context->kind, text = std::move(text)] {
                if (const auto alive = self.lock()) (*alive)->result(job, kind, text);
            });
        });
}

void Translation::result(uint64_t job, Call kind, const std::optional<std::string>& text)
{
    if (job != fJob || !fPage) return;
    if (!text) return report("error", fText ? "The local translator could not process this text. Please try again." : "The local translator could not process this page. Please try again.");
    fBusy = false;
    fDeadline = 0;
    fLastWork = now();
    if (kind == Call::Configure) {
        fReady = true;
        report("ready");
    } else if (kind == Call::Text) {
        const auto answer = text->size() <= kMostAnswer ? json::parse(*text, nullptr, false) : json();
        const bool good = answer.is_object() && answer.contains("text") && answer["text"].is_string();
        finishText(good ? answer["text"].get<std::string>() : std::string(), good ? "" : "The local translator returned incomplete text.");
    } else report("result", *text);
}

// ---- Text ----

std::string Translation::target() const
{
    const auto language = targetOf(fApp.profile);
    return language.empty() ? "en" : language;
}

void Translation::translateText(const std::string& text, const std::string& from, const std::string& to,
    std::function<void(const std::string&)> progress, std::function<void(const TextResult&)> done)
{
    cancelText();
    TextResult answer;
    answer.from = from.empty() ? std::string() : PageLanguageKey(from);
    answer.to = to.empty() ? target() : PageLanguageKey(to);
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) answer.error = "There is no text to translate.";
    else if (text.size() > 20000) answer.error = "The text is too long to translate at once (20,000 characters at most).";
    else if (answer.from.empty()) {
        // The best guess, for a short text too, if there are models for it.
        answer.from = DetectPageLanguage(text).code;
        if (answer.from.empty() || std::ranges::none_of(models(), [&](const auto& model) { return model.from == answer.from || model.to == answer.from; }))
            answer.error = "Could not tell which language the text is in. Choose it.";
    }
    if (answer.error.empty() && answer.from == answer.to) answer.error = "The text is already in " + TranslationLanguageName(answer.to) + ".";
    const auto route = answer.error.empty() ? TranslationRoute(models(), answer.from, answer.to) : std::vector<TranslationModel>();
    if (answer.error.empty() && route.empty())
        answer.error = "Translation from " + TranslationLanguageName(answer.from) + " to " + TranslationLanguageName(answer.to) + " is not available.";
    if (!answer.error.empty()) return done(answer);
    // The translator is one: a page's work stops. A page that is done keeps
    // its translation.
    const auto key = answer.from + ">" + answer.to;
    if (auto* tab = tabWithID(fTab); tab && (fBusy || this->state(*tab).phase != "translated" || fRoute != key)) {
        cancel(*tab, false);
        changed(*tab);
    }
    fTab = 0;
    fText = std::make_unique<TextJob>(TextJob { text, answer.from, answer.to, std::move(progress), std::move(done) });
    ensureTick();
    if (fReady && fPage && !fBusy && fRoute == key) return runText();
    fRoute = key;
    prepareModels(route);
}

void Translation::cancelText()
{
    if (!fText) return;
    fText.reset();
    stopTranslator();
}

void Translation::runText()
{
    fBusy = true;
    fDeadline = now() + 150 * kSecond;
    fLastWork = now();
    fText->progress("Translating…");
    call(Call::Text, "summitTranslator.translateText(" + json(fText->text).dump() + ")");
}

void Translation::finishText(const std::string& translation, const std::string& error)
{
    if (auto job = std::move(fText)) job->done({ translation, job->from, job->to, error });
}

// The article is read from the page's text: a page that is only partly
// translated gets its own back first. The page's script knows what is left.
void Translation::beforeReader(Tab& tab)
{
    const auto* state = existing(tab);
    if (!state || !state->active) return;
    cancel(tab, false);
    script(tab, "settle", "globalThis.__summitTranslation?.settle() || {}");
}
}
