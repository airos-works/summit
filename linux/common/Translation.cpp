// Summit for Linux: local page translation (Translation.h), after air/OS's
// src/ui/BrowserWindowTranslation.cpp and src/ui/PageTranslation.cpp.
#include "Translation.h"

#include "Browser.h"
#include "Protections.h"
#include "WorldScripts.h"
#include "core/LogText.h"
#include "core/OwnConnections.h"
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include "core/PageLanguage.h"
#include "core/Profile.h"
#include "core/ExtensionPrivacy.h"
#include "core/ScriptTask.h"
#include "core/TranslationModels.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include <unistd.h>

namespace summit::desktop {

using json = nlohmann::json;

namespace {

constexpr const char* kWorld = "summit-translation";
constexpr const char* kScheme = "summit-translate";
constexpr const char* kPolicy = "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; worker-src 'self'; connect-src 'self'; "
                                "base-uri 'none'; form-action 'none'; frame-src 'none'";
enum { kConfigure = 1, kTranslate = 2, kTranslateText = 3 };
// Microseconds (g_get_monotonic_time).
constexpr int64_t kSecond = 1000000;
// The hidden page, its worker and the models (hundreds of MB for a pivot)
// go after five minutes without new text.
constexpr int64_t kIdleRelease = 300 * kSecond;

const std::vector<summit::TranslationModel>& Models()
{
    static const auto models = summit::ReadTranslationModels(std::string(BuiltInResource("translation/models.json")));
    return models;
}

const std::string& DocumentScript()
{
    static const std::string source(BuiltInResource("translation/document.js"));
    return source;
}

std::string CurrentURL(const Tab& tab)
{
    return tab.url();
}

bool IsWeb(const std::string& url)
{
    return url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0;
}

// The system's first language ("de_DE.UTF-8" -> "de").
std::string SystemLanguage()
{
    const char* const* names = g_get_language_names();
    for (size_t i = 0; names && names[i]; ++i) {
        std::string name = names[i];
        if (name == "C" || name == "POSIX" || name.find('.') != std::string::npos || name.find('@') != std::string::npos)
            continue;
        return summit::PageLanguageKey(name);
    }
    return {};
}

std::string Target(const summit::Profile& profile)
{
    return profile.translation.target.empty() ? SystemLanguage() : summit::PageLanguageKey(profile.translation.target);
}

std::filesystem::path Cache(const Browser& browser)
{
    return browser.dataDirectory() / "TranslationModels";
}

// --------------------------------------------------------------- the models' downloads

bool VerifiedFile(const std::filesystem::path& path, const summit::TranslationModelFile& expected, const std::atomic<bool>& cancelled)
{
    std::error_code error;
    if (std::filesystem::file_size(path, error) != expected.size || error)
        return false;
    std::ifstream file(path, std::ios::binary);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!file || !digest || EVP_DigestInit_ex(digest.get(), EVP_sha256(), nullptr) != 1)
        return false;
    std::array<char, 65536> buffer;
    uint64_t read = 0;
    while (file && !cancelled) {
        file.read(buffer.data(), buffer.size());
        const auto count = file.gcount();
        read += count;
        if (count && EVP_DigestUpdate(digest.get(), buffer.data(), count) != 1)
            return false;
    }
    if (cancelled || !file.eof() || read != expected.size)
        return false;
    std::array<unsigned char, EVP_MAX_MD_SIZE> hash;
    unsigned length = 0;
    if (EVP_DigestFinal_ex(digest.get(), hash.data(), &length) != 1 || length != 32)
        return false;
    std::string hex;
    for (unsigned i = 0; i < length; ++i) {
        hex += "0123456789abcdef"[hash[i] >> 4];
        hex += "0123456789abcdef"[hash[i] & 15];
    }
    return hex == expected.sha256;
}

// Runs fn on the main loop, unless the Translation went.
void OnMain(std::weak_ptr<bool> alive, std::function<void()> fn)
{
    struct Call {
        std::weak_ptr<bool> alive;
        std::function<void()> fn;
    };
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        auto* call = static_cast<Call*>(data);
        if (auto alive = call->alive.lock(); alive && *alive)
            call->fn();
        return G_SOURCE_REMOVE;
    }, new Call { std::move(alive), std::move(fn) }, [](gpointer data) { delete static_cast<Call*>(data); });
}

} // namespace

struct Translation::Work {
    std::atomic<bool> cancelled { false };
    std::vector<summit::TranslationModel> route;
    std::map<std::string, summit::TranslationModelFile> files;
    std::filesystem::path cache;
};

namespace {

struct Transfer {
    FILE* file;
    const std::atomic<bool>& cancelled;
    uint64_t count = 0, size = 0, preceding = 0, total = 0;
    std::function<void(uint64_t bytes, uint64_t total)> progress;
    int64_t reported = 0;
};

size_t WriteModel(char* data, size_t size, size_t count, void* context)
{
    auto& transfer = *static_cast<Transfer*>(context);
    if (transfer.cancelled || (size && count > (transfer.size - transfer.count) / size))
        return 0;
    const size_t bytes = size * count;
    if (std::fwrite(data, 1, bytes, transfer.file) != bytes)
        return 0;
    transfer.count += bytes;
    if (g_get_monotonic_time() - transfer.reported > kSecond / 4) {
        transfer.reported = g_get_monotonic_time();
        transfer.progress(transfer.preceding + transfer.count, transfer.total);
    }
    return bytes;
}

int TransferProgress(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<Transfer*>(context)->cancelled ? 1 : 0;
}

void FetchModel(const summit::TranslationModelFile& model, const std::filesystem::path& path, Transfer& transfer)
{
    // Summit's own connections (#625): said where the download was asked for.
    if (!summit::OwnConnectionAllowed("translation-models"))
        throw std::runtime_error(summit::OwnConnectionOffText("translation-models"));
    summit::network::OwnRequest request(model.url);
    auto* handle = request.Handle();
    if (!handle)
        throw std::runtime_error("Could not start the language download.");
    request.Protocols("https", "https", 4);
    request.Body(WriteModel, &transfer);
    request.TimeLimit(std::chrono::seconds(180));
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(handle, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, TransferProgress);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    const auto result = request.Perform();
    if (transfer.cancelled)
        throw std::runtime_error("Translation cancelled.");
    if (result != CURLE_OK || request.Status() != 200)
        throw std::runtime_error("Could not download language files. Check your connection and try again.");
    if (transfer.count != model.size || std::fflush(transfer.file) || !VerifiedFile(path, model, transfer.cancelled))
        throw std::runtime_error("The downloaded language file failed verification. Please try again.");
}

} // namespace

// On a thread of its own: the work's files are there and right, downloaded
// where they are not. What went wrong, or "".
std::string Translation::Prepare(Work& work, bool localOnly, const std::function<void(uint64_t bytes, uint64_t total)>& progress)
{
    try {
        std::filesystem::create_directories(work.cache);
        uint64_t total = 0, preceding = 0;
        for (const auto& [hash, model] : work.files)
            total += model.size;
        for (const auto& [hash, model] : work.files) {
            if (work.cancelled)
                return {};
            const auto path = work.cache / hash;
            if (!VerifiedFile(path, model, work.cancelled)) {
                if (localOnly)
                    throw std::runtime_error("The language files need to be downloaded again. Choose Translate to continue.");
                auto temporary = (work.cache / (hash + ".part-XXXXXX")).string();
                const int fd = mkstemp(temporary.data());
                if (fd < 0)
                    throw std::runtime_error("Could not create the language cache file.");
                struct Remove {
                    const std::string& path;
                    ~Remove() { unlink(path.c_str()); }
                } remove { temporary };
                std::unique_ptr<FILE, decltype(&std::fclose)> file(fdopen(fd, "w+b"), std::fclose);
                if (!file) {
                    close(fd);
                    throw std::runtime_error("Could not write the language cache file.");
                }
                Transfer transfer { file.get(), work.cancelled, 0, model.size, preceding, total, progress };
                FetchModel(model, temporary, transfer);
                file.reset();
                if (work.cancelled)
                    return {};
                std::filesystem::rename(temporary, path);
            }
            preceding += model.size;
            progress(preceding, total);
        }
    } catch (const std::exception& exception) {
        return exception.what();
    }
    return {};
}

// ---------------------------------------------------------------- the browser's side

Translation::Translation(Browser& browser)
    : fBrowser(browser)
    , fAlive(std::make_shared<bool>(true))
{
    // The translator's own page and files. Only the translator's view, at
    // its random origin, is answered.
    webkit_web_context_register_uri_scheme(fBrowser.context(), kScheme, [](WebKitURISchemeRequest* request, gpointer data) {
        static_cast<Translation*>(data)->serve(request);
    }, this, nullptr);
    auto* security = webkit_web_context_get_security_manager(fBrowser.context());
    webkit_security_manager_register_uri_scheme_as_secure(security, kScheme);
    webkit_security_manager_register_uri_scheme_as_cors_enabled(security, kScheme);
}

Translation::~Translation()
{
    *fAlive = false;
    if (fTick)
        g_source_remove(fTick);
    cancelPack();
    cancelTranslator();
}

std::vector<std::string> Translation::languages()
{
    return summit::TranslationLanguages(Models());
}

std::vector<summit::LanguagePack> Translation::packs() const
{
    return summit::LanguagePacks(Models(), Cache(fBrowser));
}

void Translation::downloadPack(const std::string& code)
{
    if (fPackWork)
        return;
    const auto packs = this->packs();
    const auto pack = std::find_if(packs.begin(), packs.end(), [&](const auto& pack) { return pack.code == code; });
    if (pack == packs.end() || pack->downloaded || pack->models.empty())
        return;
    fPackWork = std::make_shared<Work>();
    fPackWork->cache = Cache(fBrowser);
    for (const auto& model : pack->models)
        for (const auto& file : model.files)
            fPackWork->files.emplace(file.sha256, file);
    fPack = { code, 0, pack->size, {} };
    std::weak_ptr<bool> alive = fAlive;
    std::thread([this, work = fPackWork, alive] {
        const auto error = Prepare(*work, false, [this, alive, work](uint64_t bytes, uint64_t total) {
            OnMain(alive, [this, work, bytes, total] {
                if (fPackWork == work)
                    fPack.bytes = bytes, fPack.total = total;
            });
        });
        OnMain(alive, [this, work, error] {
            if (fPackWork != work)
                return;
            fPackWork.reset();
            fPack = { {}, 0, 0, error };
        });
    }).detach();
}

void Translation::cancelPack()
{
    if (fPackWork)
        fPackWork->cancelled = true;
    fPackWork.reset();
    fPack = {};
}

std::string Translation::removePack(const std::string& code)
{
    // Not under a download, nor under a translator that may still read them.
    if (fPackWork)
        return "A language is still downloading.";
    if (fBusy)
        return "A page is being translated. Try again when it is done.";
    fPack.error.clear();
    const auto freed = summit::RemoveLanguagePack(Models(), code, Cache(fBrowser));
    return languageName(code) + " removed, " + std::to_string((freed + 500000) / 1000000) + " MB freed";
}

std::string Translation::languageName(const std::string& code)
{
    return summit::TranslationLanguageName(code);
}

Tab* Translation::findTab(uint64_t id) const
{
    for (const auto& window : fBrowser.windows())
        if (Tab* tab = window->find(id); tab && !tab->mirror())
            return tab;
    return nullptr;
}

Translation::State& Translation::state(const Tab& tab)
{
    return fStates[tab.id()];
}

const Translation::State* Translation::existing(const Tab& tab) const
{
    auto found = fStates.find(tab.id());
    return found == fStates.end() ? nullptr : &found->second;
}

void Translation::changed(Tab& tab)
{
    fBrowser.changed(tab, TranslationChanged);
}

void Translation::tabLoadStarted(Tab& tab)
{
    auto found = fStates.find(tab.id());
    if (found == fStates.end())
        return;
    if (fTranslationTab == tab.id()) {
        cancelTranslator();
        fTranslationTab = 0;
    }
    const uint64_t generation = found->second.generation + 1;
    const bool shown = !found->second.phase.empty() || !found->second.from.empty();
    found->second = State {};
    found->second.generation = generation;
    if (shown)
        changed(tab);
}

void Translation::tabLoaded(Tab& tab)
{
    if (tab.window().selected() == &tab)
        probe(tab, false);
}

void Translation::tabRemoved(Tab& tab)
{
    if (fTranslationTab == tab.id()) {
        cancelTranslator();
        fTranslationTab = 0;
    }
    fStates.erase(tab.id());
}

void Translation::pageCreated(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    // A page opened by another shares its manager.
    if (!manager || g_object_get_data(G_OBJECT(manager), kWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kWorld, GINT_TO_POINTER(1));
    // Never called: the page script posts nothing.
    webkit_user_content_manager_register_script_message_handler(manager, "summitTranslationWorld", kWorld);
}

void Translation::translatePage(Tab& tab)
{
    // Not in Tor windows (#556): the translator's models come over the
    // application's own connection.
    if (tab.isTor())
        return;
    auto& state = this->state(tab);
    if (state.active) {
        state.dismissed = false;
        changed(tab);
        return;
    }
    probe(tab, true);
}

void Translation::script(Tab& tab, const char* action, const std::string& expression, bool library)
{
    auto& state = this->state(tab);
    if (!tab.view() || tab.loading() || tab.crashed())
        return;
    state.request = ++fNextRequest;
    state.action = action;
    // It changes the page's text: in a task of its own.
    const auto source = summit::ScriptInOwnTask(library ? DocumentScript() : std::string(), "JSON.stringify(" + expression + ")");
    struct Context {
        std::weak_ptr<bool> alive;
        Translation* translation;
        uint64_t tab, generation, request;
    };
    auto* context = new Context { fAlive, this, tab.id(), state.generation, state.request };
    webkit_web_view_call_async_javascript_function(tab.view(), source.c_str(), source.size(), nullptr, HeldWorld(kWorld), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object), result, &error);
            auto alive = context->alive.lock();
            if (!alive || !*alive)
                return;
            auto* self = context->translation;
            Tab* tab = self->findTab(context->tab);
            if (!tab)
                return;
            auto& state = self->state(*tab);
            if (state.request != context->request || state.generation != context->generation)
                return;
            const auto action = std::exchange(state.action, {});
            state.request = 0;
            if (tab->loading() || tab->crashed())
                return;
            std::string text;
            if (value && jsc_value_is_string(value)) {
                g_autofree char* string = jsc_value_to_string(value);
                text = string ? string : "";
            }
            if (error && g_getenv("SUMMIT_TRACE_TRANSLATION"))
                g_printerr("Summit translation: %s failed: %s\n", log::Plain(action), log::Plain(error->message));
            self->scriptResult(*tab, state, action, text, !value || error);
        }, context);
}

void Translation::probe(Tab& tab, bool manual)
{
    auto& state = this->state(tab);
    const std::string url = CurrentURL(tab);
    if (!tab.view() || tab.isTor() || tab.loading() || tab.crashed() || tab.readerActive() || state.request || (!manual && state.probed)
        || !IsWeb(url) || DocumentScript().empty() || Models().empty()) {
        if (manual && !IsWeb(url)) {
            state.phase = "error";
            state.message = "Only web pages can be translated.";
            state.dismissed = false;
            changed(tab);
        }
        return;
    }
    state.probed = true;
    state.probeAfter = 0;
    ++state.probeAttempts;
    // An automatic probe names the language translations go to, so a page
    // that declares it (<html lang>) is not read (#219).
    const auto target = manual ? std::string() : Target(fBrowser.profile());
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

void Translation::scriptResult(Tab& tab, State& state, const std::string& action, const std::string& text, bool failed)
{
    const auto result = !failed && text.size() <= 1000000 ? json::parse(text, nullptr, false) : json();
    if (!result.is_object()) {
        if (action != "probe")
            fail(tab, "Could not read this page for translation.");
        return;
    }
    try {
        if (action == "probe" || action == "manual-probe") {
            if (result.value("url", "") != CurrentURL(tab))
                return;
            if (action == "probe" && tab.window().selected() != &tab) {
                state.probed = false;
                return;
            }
            if (result.value("active", false)) {
                state.active = true;
                state.phase = "translated";
                state.epoch = result.value("epoch", uint64_t(0));
                state.from = result.value("source", "");
                state.to = result.value("target", "");
                state.truncated = result.value("truncated", false);
                ensureTick();
            } else if (result.value("declaredTarget", false)) {
                // Already in the language translations go to: nothing to offer.
            } else {
                const auto detected = summit::DetectPageLanguage(result.value("text", ""));
                auto target = Target(fBrowser.profile());
                const bool blend = fBrowser.profile().fingerprintingBlendIn
                    && summit::FingerprintingProtectionInForce(fBrowser.profile(), tab.isPrivate());
                if (!blend && target.empty() && result.contains("languages") && result["languages"].is_array())
                    target = summit::PreferredPageLanguage(result["languages"].get<std::vector<std::string>>());
                const auto route = summit::TranslationRoute(Models(), detected.code, target);
                if (summit::PageNeedsTranslation(detected, target) && !route.empty()) {
                    state.from = detected.code;
                    state.to = target;
                    state.dismissed = false;
                    // The rules (#334): a site's, then the language's, then
                    // whether pages are offered. Asked from the menu, it is
                    // offered whatever they say. The button shows either way.
                    const bool cached = blend && fBrowser.profile().translation.autoBlendIn && action == "probe"
                        && summit::TranslationRouteCached(route, Cache(fBrowser));
                    const auto decision = action == "manual-probe" ? summit::TranslationOffer::Offer
                        : summit::DecideTranslation(fBrowser.profile().translation, summit::PageLanguageKey(detected.code),
                              summit::CrossSiteCookieSite(CurrentURL(tab)), cached);
                    state.phase = decision == summit::TranslationOffer::None ? "available" : "offered";
                    if (decision == summit::TranslationOffer::Automatic)
                        start(tab);
                    else if (decision == summit::TranslationOffer::AutomaticLocal)
                        start(tab, true);
                } else if (action == "manual-probe") {
                    state.from.clear();
                    state.to.clear();
                    state.phase = "error";
                    state.dismissed = false;
                    state.message = !detected.reliable ? "There is not enough text to determine this page's language."
                        : target.empty()               ? "Choose the language to translate to in Preferences first."
                        : detected.code == target      ? "This page is already in " + summit::TranslationLanguageName(target) + "."
                                                       : "Local translation from " + summit::TranslationLanguageName(detected.code) + " to "
                                + summit::TranslationLanguageName(target) + " is not available.";
                } else if (!detected.reliable && state.probeAttempts < 4) {
                    // Some applications render their article after the load
                    // event: a few more looks, no idle polling.
                    state.probeAfter = g_get_monotonic_time() + state.probeAttempts * 2 * kSecond;
                    ensureTick();
                }
            }
        } else if (action == "begin") {
            state.epoch = result.at("epoch").get<uint64_t>();
            state.active = result.value("active", false);
            if (!state.active) {
                fail(tab, "This page could not start translation.");
                return;
            }
            prepare(tab);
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
            if (!state.active || result.value("epoch", uint64_t(0)) != state.epoch)
                return;
            const auto& groups = result.at("groups");
            state.truncated = result.value("truncated", false);
            if (!groups.is_array() || groups.size() > 256) {
                fail(tab, "This page has too much text in one translation batch.");
                return;
            }
            // The translator still has a batch (this was read ahead of it).
            const bool translating = fTranslationTab == tab.id() && fBusy;
            if (groups.empty()) {
                // Nothing more for now: done once the batches out have come back.
                if (translating || !state.pendingIDs.empty() || !state.results.empty()) {
                } else if (result.value("translated", uint64_t(0))) {
                    state.phase = "translated";
                    state.message.clear();
                } else {
                    fail(tab, "No translatable text was found on this page.");
                    return;
                }
            } else {
                json ids = json::array();
                for (const auto& group : groups)
                    for (const auto& id : group.at("ids"))
                        ids.push_back(id);
                state.phase = "working";
                state.message = "Translating to " + summit::TranslationLanguageName(state.to) + "…";
                if (fTranslationTab != tab.id() || !fReady) {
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
                    if (tab.window().selected() == &tab)
                        script(tab, "collect", "__summitTranslation.collect()");
                }
            }
            applyNext(tab);
        } else if (action == "apply") {
            state.truncated = result.value("truncated", false);
            // Then the next batch, ahead of the translator if it is busy.
            if (!applyNext(tab) && state.active && tab.window().selected() == &tab && state.aheadGroups.empty()
                && fTranslationTab == tab.id() && fReady)
                script(tab, "collect", "__summitTranslation.collect()");
        }
    } catch (...) {
        fail(tab, "Could not process this page for translation.");
        return;
    }
    changed(tab);
}

// Puts the next translation waiting into the page (#618) unless a script
// of the tab's is out (one at a time; this runs again when it answers).
// True if it sent one.
bool Translation::applyNext(Tab& tab)
{
    auto& state = this->state(tab);
    if (state.request || !state.active || state.results.empty())
        return false;
    const auto values = std::move(state.results.front().first);
    state.results.erase(state.results.begin());
    script(tab, "apply", "__summitTranslation.apply(" + std::to_string(state.epoch) + "," + values + ")");
    return true;
}

void Translation::start(Tab& tab, bool localOnly)
{
    auto& state = this->state(tab);
    if (tab.loading() || state.request || state.from.empty() || state.to.empty()
        || summit::TranslationRoute(Models(), state.from, state.to).empty())
        return;
    cancel(tab, false);
    state.phase = "working";
    state.localOnly = localOnly;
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

void Translation::beforeReader(Tab& tab)
{
    const auto* state = existing(tab);
    if (!state || !state->active)
        return;
    cancel(tab, false);
    script(tab, "settle", "globalThis.__summitTranslation?.settle() || {}");
}

void Translation::cancel(Tab& tab, bool invalidated)
{
    auto& state = this->state(tab);
    if (fTranslationTab == tab.id()) {
        cancelTranslator();
        fTranslationTab = 0;
    }
    state.request = 0;
    state.job = 0;
    // The batches read and not yet applied (an apply already sent runs
    // first and releases its own) are read again later.
    json pending = json::array();
    std::vector<const std::string*> lists { &state.pendingIDs, &state.aheadIDs };
    for (const auto& result : state.results)
        lists.push_back(&result.second);
    for (const auto* list : lists) {
        const auto ids = json::parse(*list, nullptr, false);
        if (ids.is_array())
            pending.insert(pending.end(), ids.begin(), ids.end());
    }
    if (!invalidated && !pending.empty() && tab.view()) {
        const auto source = "globalThis.__summitTranslation?.fail(" + std::to_string(state.epoch) + "," + pending.dump() + ")";
        webkit_web_view_evaluate_javascript(tab.view(), source.c_str(), source.size(), HeldWorld(kWorld), nullptr, nullptr, nullptr, nullptr);
    }
    state.pendingIDs.clear();
    state.aheadGroups.clear();
    state.aheadIDs.clear();
    state.results.clear();
    if (!invalidated && state.active && (state.phase == "working" || state.phase == "downloading"))
        state.phase = "translated";
}

void Translation::prepare(Tab& tab)
{
    if (fTranslationTab && fTranslationTab != tab.id())
        if (Tab* other = findTab(fTranslationTab))
            cancel(*other, false), changed(*other);
    ensureTick();
    auto& state = this->state(tab);
    state.phase = "downloading";
    state.message = "Preparing language files…";
    fTranslationTab = tab.id();
    if (fText)
        finishText({ }, "Stopped: a page is being translated.");
    state.job = prepareModels(summit::TranslationRoute(Models(), state.from, state.to), state.localOnly);
    // (After: preparing drops the translator, and its key with it.)
    fRouteKey = state.from + ">" + state.to;
    if (!fWork) {
        fail(tab, "This language pair is not available for local translation.");
        return;
    }
    changed(tab);
}

void Translation::ensureTick()
{
    if (fTick)
        return;
    fTick = g_timeout_add_seconds(1, [](gpointer data) -> gboolean {
        auto* self = static_cast<Translation*>(data);
        if (self->tick())
            return G_SOURCE_CONTINUE;
        self->fTick = 0;
        return G_SOURCE_REMOVE;
    }, this);
}

// Once a second while a page is translated or to be looked at again: new
// text on the shown translated page is translated; the translator's
// deadlines and idle release.
bool Translation::tick()
{
    const int64_t now = g_get_monotonic_time();
    if (fBusy && fDeadline && now > fDeadline) {
        if (Tab* tab = findTab(fTranslationTab))
            fail(*tab, "Local translation took too long. Please try again.");
        else {
            cancelTranslator();
            if (fText)
                finishText({ }, "Local translation took too long. Please try again.");
        }
    } else if (fReady && !fBusy && fLastWork && now - fLastWork > kIdleRelease) {
        cancelTranslator();
        fTranslationTab = 0;
        fLastWork = 0;
    }
    bool needed = fView || fWork;
    for (const auto& window : fBrowser.windows()) {
        for (const auto& tab : window->tabs()) {
            auto found = fStates.find(tab->id());
            if (found != fStates.end() && (found->second.active || found->second.probeAfter))
                needed = true;
        }
        Tab* tab = window->selected();
        if (!tab || tab->loading() || tab->crashed())
            continue;
        auto found = fStates.find(tab->id());
        if (found == fStates.end())
            continue;
        auto& state = found->second;
        if (!state.active && state.probeAfter && now >= state.probeAfter && !state.request) {
            state.probed = false;
            probe(*tab, false);
            continue;
        }
        if (!state.active || state.request || (state.phase != "working" && state.phase != "translated"))
            continue;
        // A translated page whose translator was released looks for new
        // text first; the collect result prepares the translator again
        // only when there is some.
        if ((fTranslationTab != tab->id() || !fReady) && state.phase == "working") {
            prepare(*tab);
            continue;
        }
        if (fBusy || (fTranslationTab && fTranslationTab != tab->id()) || !state.aheadGroups.empty() || !state.results.empty())
            continue;
        script(*tab, "collect", "__summitTranslation.collect()");
    }
    return needed;
}

// ---------------------------------------------------------------- what the interfaces show

Translation::Button Translation::button(const Tab& tab) const
{
    Button button;
    const State* state = existing(tab);
    if (!state || tab.crashed() || tab.readerActive() || state->from.empty() || state->to.empty() || (!state->active && state->phase.empty()))
        return button;
    button.visible = true;
    button.active = state->active;
    button.tip = state->active ? "Translated from " + summit::TranslationLanguageName(state->from) + " — show the original or change languages"
                               : "Translate this page from " + summit::TranslationLanguageName(state->from);
    return button;
}

std::optional<Translation::Notice> Translation::notice(const Tab& tab) const
{
    const State* state = existing(tab);
    if (!state || state->phase.empty() || state->dismissed || tab.loading() || tab.crashed())
        return std::nullopt;
    Notice notice;
    const auto from = summit::TranslationLanguageName(state->from), to = summit::TranslationLanguageName(state->to);
    if (state->phase == "offered") {
        notice.text = "Translate " + from + " to " + to + "? It runs on this computer; the language files download once.";
        notice.buttons = { { "Translate", "translate" }, { "Not Now", "dismiss" } };
    } else if (state->phase == "working" || state->phase == "downloading") {
        notice.text = state->message;
        notice.buttons = { { "Cancel", "restore" } };
    } else if (state->phase == "translated") {
        notice.text = std::string(state->truncated ? "Part of this page was translated" : "Translated") + " from " + from + " to " + to + ".";
        notice.buttons = { { "Show Original", "restore" }, { "Close", "dismiss" } };
    } else if (state->phase == "error") {
        notice.text = state->message;
        if (!state->from.empty() && !state->to.empty())
            notice.buttons.emplace_back("Try Again", "translate");
        if (state->active)
            notice.buttons.emplace_back("Show Original", "restore");
        notice.buttons.emplace_back("Close", "dismiss");
    } else
        return std::nullopt;
    return notice;
}

std::vector<Translation::MenuItem> Translation::menu(const Tab& tab) const
{
    std::vector<MenuItem> items;
    const State* state = existing(tab);
    if (!state || state->from.empty())
        return items;
    const auto& preferences = fBrowser.profile().translation;
    const auto language = summit::PageLanguageKey(state->from);
    const auto site = summit::CrossSiteCookieSite(CurrentURL(tab));
    const auto name = summit::TranslationLanguageName(state->from);
    MenuItem heading { "This page is in " + name };
    heading.enabled = false;
    items.push_back(heading);
    items.push_back({});
    if (state->active)
        items.push_back({ "Show Original", "restore" });
    else
        items.push_back({ "Translate to " + summit::TranslationLanguageName(state->to), "translate" });
    MenuItem from { "Translate From" }, to { "Translate To" };
    for (const auto& code : languages()) {
        MenuItem source { summit::TranslationLanguageName(code), "from", code };
        source.checkable = true;
        source.checked = code == state->from;
        from.children.push_back(source);
        MenuItem target { summit::TranslationLanguageName(code), "to", code };
        target.checkable = true;
        target.checked = code == state->to;
        to.children.push_back(target);
    }
    items.push_back(from);
    items.push_back(to);
    items.push_back({});
    MenuItem always { "Always Translate " + name, "always" };
    always.checkable = true;
    always.checked = preferences.always.contains(language);
    items.push_back(always);
    MenuItem never { "Never Translate " + name, "never" };
    never.checkable = true;
    never.checked = preferences.never.contains(language);
    items.push_back(never);
    if (!site.empty()) {
        MenuItem neverSite { "Never Translate " + site, "never-site" };
        neverSite.checkable = true;
        neverSite.checked = preferences.neverSites.contains(site);
        items.push_back(neverSite);
    }
    MenuItem offer { "Offer to Translate Pages", "offer" };
    offer.checkable = true;
    offer.checked = preferences.offer;
    items.push_back(offer);
    return items;
}

void Translation::command(Tab& tab, const std::string& command, const std::string& code)
{
    auto& state = this->state(tab);
    const auto language = summit::PageLanguageKey(state.from);
    const auto site = summit::CrossSiteCookieSite(CurrentURL(tab));
    auto& preferences = fBrowser.profile().translation;
    // The page stops being translated and the notice goes.
    auto quiet = [&] {
        if (state.active)
            restore(tab);
        state.phase = "available";
        state.dismissed = true;
        changed(tab);
    };
    if (command == "translate")
        start(tab);
    else if (command == "restore")
        restore(tab);
    else if (command == "dismiss") {
        state.dismissed = true;
        if (state.phase == "error" && !state.active)
            state.phase = state.from.empty() ? "" : "available";
        changed(tab);
    } else if (command == "from" || command == "to") {
        (command == "from" ? state.from : state.to) = code;
        if (state.from == state.to) {
            quiet();
            return;
        }
        if (summit::TranslationRoute(Models(), state.from, state.to).empty()) {
            state.phase = "error";
            state.dismissed = false;
            state.message = "Translation from " + summit::TranslationLanguageName(state.from) + " to "
                + summit::TranslationLanguageName(state.to) + " is not available.";
            changed(tab);
            return;
        }
        start(tab);
    } else if (command == "always") {
        preferences.never.erase(language);
        const bool on = !preferences.always.contains(language);
        if (on)
            preferences.always.insert(language);
        else
            preferences.always.erase(language);
        fBrowser.saveSoon();
        if (on && !state.active)
            start(tab);
    } else if (command == "never") {
        preferences.always.erase(language);
        const bool on = !preferences.never.contains(language);
        if (on)
            preferences.never.insert(language);
        else
            preferences.never.erase(language);
        fBrowser.saveSoon();
        if (on)
            quiet();
    } else if (command == "never-site" && !site.empty()) {
        const bool on = !preferences.neverSites.contains(site);
        if (on)
            preferences.neverSites.insert(site);
        else
            preferences.neverSites.erase(site);
        fBrowser.saveSoon();
        if (on)
            quiet();
    } else if (command == "offer") {
        preferences.offer = !preferences.offer;
        fBrowser.saveSoon();
    }
}

// ---------------------------------------------------------------- the translator

void Translation::report(const std::string& status, const std::string& text)
{
    // Translate Text's request (translateText): its models are ready, or failed.
    if (fText && !fTranslationTab) {
        if (status == "ready")
            runText();
        else if (status == "error")
            finishText({ }, text.empty() ? "Could not translate the text." : text);
        return;
    }
    Tab* tab = findTab(fTranslationTab);
    if (!tab)
        return;
    auto& state = this->state(*tab);
    if (state.job != fJob || !state.job || tab->loading() || tab->crashed())
        return;
    if (status == "downloading") {
        state.phase = "downloading";
        state.message = text;
    } else if (status == "ready") {
        state.phase = "working";
        state.message = "Translating to " + summit::TranslationLanguageName(state.to) + "…";
        script(*tab, "collect", "__summitTranslation.collect()");
    } else if (status == "result") {
        const auto result = text.size() <= 1000000 ? json::parse(text, nullptr, false) : json();
        if (!result.is_object() || !result.contains("values") || !result["values"].is_array() || !result.contains("epoch")
            || !result["epoch"].is_number_unsigned() || result["epoch"].get<uint64_t>() != state.epoch) {
            cancel(*tab, false);
            state.phase = "error";
            state.message = "The local translator returned incomplete text.";
            state.dismissed = false;
        } else {
            // Each batch is shown as soon as it is translated (#618); the
            // batch read ahead goes to the translator at once.
            state.results.emplace_back(result["values"].dump(), std::exchange(state.pendingIDs, { }));
            if (!state.aheadGroups.empty()) {
                state.pendingIDs = std::exchange(state.aheadIDs, { });
                translateGroups(state.epoch, std::exchange(state.aheadGroups, { }));
            }
            applyNext(*tab);
        }
    } else if (status == "error") {
        cancel(*tab, false);
        state.phase = "error";
        state.message = text.empty() ? "Could not translate this page." : text;
        state.dismissed = false;
    }
    changed(*tab);
}

void Translation::cancelTranslator()
{
    fRouteKey.clear();
    if (fWork)
        fWork->cancelled = true;
    fWork.reset();
    fReady = false;
    fBusy = false;
    fDeadline = 0;
    if (fView) {
        // Its process and the models in it go.
        g_signal_handlers_disconnect_by_data(fView, this);
        g_clear_object(&fView);
    }
    g_clear_object(&fSession);
    fOrigin.clear();
}

uint64_t Translation::prepareModels(const std::vector<summit::TranslationModel>& route, bool localOnly)
{
    cancelTranslator();
    ++fJob;
    if (route.empty() || route.size() > 2) {
        report("error", "This language pair is not available for local translation.");
        return fJob;
    }
    fWork = std::make_shared<Work>();
    fWork->route = route;
    fWork->cache = Cache(fBrowser);
    for (const auto& model : route)
        for (const auto& file : model.files)
            fWork->files.emplace(file.sha256, file);
    fBusy = true;
    fDeadline = g_get_monotonic_time() + 240 * kSecond;
    const uint64_t job = fJob;
    std::weak_ptr<bool> alive = fAlive;
    std::thread([this, work = fWork, alive, job, localOnly] {
        const auto error = Prepare(*work, localOnly, [this, alive, job](uint64_t bytes, uint64_t total) {
            OnMain(alive, [this, job, bytes, total] { modelsProgress(job, bytes, total); });
        });
        if (!work->cancelled)
            OnMain(alive, [this, job, error] { modelsReady(job, error); });
    }).detach();
    report("downloading", "Preparing language files…");
    return fJob;
}

void Translation::modelsProgress(uint64_t job, uint64_t bytes, uint64_t total)
{
    if (!fWork || job != fJob || fReady || fView)
        return;
    fDeadline = g_get_monotonic_time() + 240 * kSecond;
    report("downloading", "Preparing language files: " + std::to_string(bytes / 1000000) + " of "
        + std::to_string((total + 999999) / 1000000) + " MB…");
}

void Translation::modelsReady(uint64_t job, const std::string& error)
{
    if (!fWork || job != fJob)
        return;
    if (!error.empty()) {
        cancelTranslator();
        report("error", error);
        return;
    }
    startView();
}

void Translation::startView()
{
    // A random origin of its own: nothing else can name its resources.
    std::array<unsigned char, 16> random;
    if (RAND_bytes(random.data(), random.size()) != 1) {
        cancelTranslator();
        report("error", "Could not create a private translation session.");
        return;
    }
    fOrigin = std::string(kScheme) + "://";
    for (unsigned char byte : random) {
        fOrigin += "0123456789abcdef"[byte >> 4];
        fOrigin += "0123456789abcdef"[byte & 15];
    }
    fOrigin += "/";
    fSession = fBrowser.makeSession(Browser::SessionKind::Offline);
    WebKitUserContentManager* manager = webkit_user_content_manager_new();
    webkit_user_content_manager_register_script_message_handler_with_reply(manager, "summitTranslation", nullptr);
    g_signal_connect(manager, "script-message-with-reply-received::summitTranslation",
        G_CALLBACK(+[](WebKitUserContentManager*, JSCValue* value, WebKitScriptMessageReply* reply, Translation* self) -> gboolean {
            g_autoptr(JSCValue) answer = jsc_value_new_string(jsc_value_get_context(value), "ok");
            webkit_script_message_reply_return_value(reply, answer);
            self->configure();
            return TRUE;
        }), this);
    WebKitSettings* settings = webkit_settings_new();
    webkit_settings_set_enable_developer_extras(settings, FALSE);
    webkit_settings_set_enable_webrtc(settings, FALSE);
    webkit_settings_set_enable_media(settings, FALSE);
    fView = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", fBrowser.display(), "web-context", fBrowser.context(),
        "network-session", fSession, "user-content-manager", manager, "settings", settings, nullptr));
    if (g_object_is_floating(fView)) // Not in WPE (Browser::makeView).
        g_object_ref_sink(fView);
    g_object_unref(manager);
    g_object_unref(settings);
    g_signal_connect(fView, "web-process-terminated", G_CALLBACK(+[](WebKitWebView*, WebKitWebProcessTerminationReason, Translation* self) {
        // Not inside the view's own signal: the view goes.
        const uint64_t job = self->fJob;
        OnMain(self->fAlive, [self, job] {
            if (job != self->fJob || !self->fView)
                return;
            self->cancelTranslator();
            self->report("error", "The local translation process stopped. Please try again.");
        });
    }), this);
    webkit_web_view_load_uri(fView, (fOrigin + "index.html").c_str());
    fDeadline = g_get_monotonic_time() + 120 * kSecond;
    report("downloading", "Loading local translator…");
}

void Translation::serve(WebKitURISchemeRequest* request)
{
    const std::string url = webkit_uri_scheme_request_get_uri(request);
    auto refuse = [&](const char* text) {
        g_autoptr(GError) error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, text);
        webkit_uri_scheme_request_finish_error(request, error);
    };
    if (!fWork || !fView || webkit_uri_scheme_request_get_web_view(request) != fView || fOrigin.empty()
        || url.compare(0, fOrigin.size(), fOrigin)) {
        refuse("This translation session has ended.");
        return;
    }
    const auto path = url.substr(fOrigin.size());
    if (g_getenv("SUMMIT_TRACE_TRANSLATION"))
        g_printerr("Summit translation resource: %s\n", log::Plain(path));
    static const std::map<std::string, std::pair<const char*, const char*>> resources {
        { "index.html", { "translation/index.html", "text/html; charset=utf-8" } },
        { "service.js", { "translation/service.js", "text/javascript" } },
        { "bergamot/translator-worker.js", { "translation/bergamot/translator-worker.js", "text/javascript" } },
        { "bergamot/bergamot-translator-worker.js", { "translation/bergamot/bergamot-translator-worker.js", "text/javascript" } },
        { "bergamot/bergamot-translator-worker.wasm", { "translation/bergamot/bergamot-translator-worker.wasm", "application/wasm" } },
    };
    g_autoptr(GInputStream) stream = nullptr;
    gint64 size = 0;
    const char* mime = "application/octet-stream";
    if (auto it = resources.find(path); it != resources.end()) {
        const auto bytes = BuiltInResource(it->second.first);
        if (!bytes.empty()) {
            // Built in: no copy.
            g_autoptr(GBytes) data = g_bytes_new_static(bytes.data(), bytes.size());
            stream = g_memory_input_stream_new_from_bytes(data);
            size = bytes.size();
            mime = it->second.second;
        }
    } else if (path.rfind("models/", 0) == 0 && fWork->files.contains(path.substr(7))) {
        // Verified when prepared; the size again here.
        const auto& model = fWork->files.at(path.substr(7));
        const auto file = fWork->cache / model.sha256;
        std::error_code error;
        if (std::filesystem::file_size(file, error) == model.size && !error) {
            g_autoptr(GFile) gfile = g_file_new_for_path(file.c_str());
            stream = G_INPUT_STREAM(g_file_read(gfile, nullptr, nullptr));
            size = model.size;
        }
    }
    if (!stream) {
        refuse("The translation resource is unavailable.");
        return;
    }
    WebKitURISchemeResponse* response = webkit_uri_scheme_response_new(stream, size);
    webkit_uri_scheme_response_set_content_type(response, mime);
    SoupMessageHeaders* headers = soup_message_headers_new(SOUP_MESSAGE_HEADERS_RESPONSE);
    // With headers given, the type is theirs (WebAssembly's streaming
    // compile checks it).
    soup_message_headers_append(headers, "Content-Type", mime);
    soup_message_headers_append(headers, "Cache-Control", "no-store");
    soup_message_headers_append(headers, "Content-Security-Policy", kPolicy);
    webkit_uri_scheme_response_set_http_headers(response, headers);
    webkit_uri_scheme_request_finish_with_response(request, response);
    g_object_unref(response);
}

void Translation::configure()
{
    if (!fWork || !fView || fReady)
        return;
    const auto body = "return JSON.stringify(await summitTranslator.configure(" + summit::TranslationSpecification(fWork->route) + "));";
    struct Context {
        std::weak_ptr<bool> alive;
        Translation* translation;
        uint64_t job;
        int kind;
    };
    webkit_web_view_call_async_javascript_function(fView, body.c_str(), body.size(), nullptr, nullptr, nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object), result, &error);
            if (auto alive = context->alive.lock(); alive && *alive)
                context->translation->javascriptResult(context->job, context->kind, value, error);
        }, new Context { fAlive, this, fJob, kConfigure });
}

void Translation::translateGroups(uint64_t epoch, const std::string& groups)
{
    if (!fReady || fBusy || !fView || groups.size() > 500000) {
        report("error", "The local translator is not ready.");
        return;
    }
    fBusy = true;
    fDeadline = g_get_monotonic_time() + 150 * kSecond;
    fLastWork = g_get_monotonic_time();
    const auto body = "return JSON.stringify(await summitTranslator.translate(" + std::to_string(epoch) + "," + groups + "));";
    struct Context {
        std::weak_ptr<bool> alive;
        Translation* translation;
        uint64_t job;
        int kind;
    };
    webkit_web_view_call_async_javascript_function(fView, body.c_str(), body.size(), nullptr, nullptr, nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object), result, &error);
            if (auto alive = context->alive.lock(); alive && *alive)
                context->translation->javascriptResult(context->job, context->kind, value, error);
        }, new Context { fAlive, this, fJob, kTranslate });
}

void Translation::javascriptResult(uint64_t job, int kind, JSCValue* value, GError* error)
{
    if (job != fJob || !fView)
        return;
    if (error || !value || !jsc_value_is_string(value)) {
        if (g_getenv("SUMMIT_TRACE_TRANSLATION"))
            g_printerr("Summit translation: translator failed: %s\n", error ? log::Private(error->message) : "no result");
        cancelTranslator();
        report("error", "The local translator could not process this page. Please try again.");
        return;
    }
    fBusy = false;
    fDeadline = 0;
    fLastWork = g_get_monotonic_time();
    g_autofree char* text = jsc_value_to_string(value);
    if (kind == kConfigure) {
        fReady = true;
        report("ready");
    } else if (kind == kTranslateText) {
        const auto result = text ? json::parse(text, nullptr, false) : json();
        if (result.is_object() && result.contains("text") && result["text"].is_string())
            finishText(result["text"].get<std::string>(), { });
        else
            finishText({ }, "The local translator returned incomplete text.");
    } else
        report("result", text ? text : "");
}

// ---------------------------------------------------------------- Translate Text

std::string Translation::targetLanguage() const
{
    // A system without a language (the C locale) translates to English.
    const auto target = Target(fBrowser.profile());
    return target.empty() ? "en" : target;
}

void Translation::translateText(const std::string& text, const std::string& from, const std::string& to, std::function<void(const TextResult&)> done)
{
    TextResult answer;
    std::string source = from.empty() ? std::string() : summit::PageLanguageKey(from);
    std::string target = to.empty() ? targetLanguage() : summit::PageLanguageKey(to);
    if (text.find_first_not_of(" \t\r\n") == std::string::npos)
        answer.error = "There is no text to translate.";
    else if (text.size() > 20000)
        answer.error = "The text is too long to translate at once (20,000 characters at most).";
    else if (source.empty()) {
        // As air/OS's: the detector's best guess, even for a short text,
        // when there are models for it.
        source = summit::DetectPageLanguage(text).code;
        const auto& models = Models();
        if (source.empty() || std::none_of(models.begin(), models.end(), [&](const auto& m) { return m.from == source || m.to == source; }))
            answer.error = "Could not tell which language the text is in: choose it.";
    }
    if (answer.error.empty() && target.empty())
        answer.error = "Choose the language to translate to.";
    else if (answer.error.empty() && source == target)
        answer.error = "The text is already in " + summit::TranslationLanguageName(target) + ".";
    else if (answer.error.empty() && summit::TranslationRoute(Models(), source, target).empty())
        answer.error = "Local translation from " + summit::TranslationLanguageName(source) + " to "
            + summit::TranslationLanguageName(target) + " is not available.";
    answer.from = source;
    answer.to = target;
    if (!answer.error.empty()) {
        done(answer);
        return;
    }
    // The translator is one: a page translation in progress stops.
    if (fTranslationTab) {
        if (Tab* tab = findTab(fTranslationTab)) {
            cancel(*tab, false);
            changed(*tab);
        }
        fTranslationTab = 0;
    }
    fText = std::make_unique<TextJob>(TextJob { text, source, target, source + ">" + target, std::move(done) });
    ensureTick();
    if (fReady && fView && !fBusy && fRouteKey == fText->key) {
        runText();
        return;
    }
    prepareModels(summit::TranslationRoute(Models(), source, target));
    if (fText)
        fRouteKey = fText->key;
}

void Translation::runText()
{
    if (!fText || !fReady || !fView || fBusy) {
        if (fText)
            finishText({ }, "The local translator is not ready.");
        return;
    }
    fBusy = true;
    fDeadline = g_get_monotonic_time() + 150 * kSecond;
    fLastWork = g_get_monotonic_time();
    const auto body = "return JSON.stringify(await summitTranslator.translateText(" + json(fText->text).dump() + "));";
    struct Context {
        std::weak_ptr<bool> alive;
        Translation* translation;
        uint64_t job;
    };
    webkit_web_view_call_async_javascript_function(fView, body.c_str(), body.size(), nullptr, nullptr, nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object), result, &error);
            if (auto alive = context->alive.lock(); alive && *alive)
                context->translation->javascriptResult(context->job, kTranslateText, value, error);
        }, new Context { fAlive, this, fJob });
}

void Translation::finishText(const std::string& translation, const std::string& error)
{
    auto job = std::move(fText);
    if (!job)
        return;
    TextResult answer { translation, job->from, job->to, error };
    job->done(answer);
}

} // namespace summit::desktop
