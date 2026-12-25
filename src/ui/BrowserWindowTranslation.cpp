#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "PageTranslation.h"
#include "TranslateWindow.h"
#include "NoticeBar.h"
#include "SharedProfile.h"
#include "Chrome.h"
#include "core/PageLanguage.h"
#include "core/Profile.h"
#include "core/ExtensionPrivacy.h"
#include <MenuItem.h>
#include <MessageRunner.h>
#include <WebKit/WebKitEmbedding.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <utility>

namespace summit {
using json = nlohmann::json;

void BrowserWindow::TranslationScript(Tab& tab, const char* action, const std::string& expression, bool library)
{
    auto& state = tab.translation;
    if (tab.loading || tab.processExited || fClosingWindow || tab.closeQueued || tab.closeRequested || tab.closeApproved) return;
    state.request = ++fReaderRequest; state.generation = tab.loadGeneration; state.action = action;
    const auto source = (library ? TranslationDocumentScript() + "\n" : std::string()) + "JSON.stringify(" + expression + ")";
    tab.view->EvaluateJavaScriptIsolated(source.c_str(), BMessenger(this), state.request, state.generation, true);
}
void BrowserWindow::ProbeTranslation(Tab& tab, bool manual)
{
    auto& state = tab.translation;
    // Not in a Tor window: the language models download over the profile's
    // network.
    if (fTor) return;
    if (fClosingWindow || tab.closeQueued || tab.closeRequested || tab.closeApproved || tab.loading || tab.processExited
        || !tab.loadError.empty() || tab.readerActive || tab.loadOutcome != "succeeded" || !tab.loadGeneration
        || state.request || (!manual && state.probed == tab.loadGeneration)
        || !(tab.url.starts_with("https://") || tab.url.starts_with("http://")) || TranslationDocumentScript().empty()) return;
    state.probed = tab.loadGeneration;
    state.probeAfter = 0; ++state.probeAttempts;
    // An automatic probe names the language translations go to, so a page
    // that declares it (<html lang>) is not read (#219).
    const auto target = manual ? std::string() : TranslationTarget(*fShared);
    TranslationScript(tab, manual ? "manual-probe" : "probe",
        target.empty() ? "__summitTranslation.sample()" : "__summitTranslation.sample(16384," + json(target).dump() + ")", true);
}
void BrowserWindow::CancelTranslation(Tab& tab, bool invalidated)
{
    auto& state = tab.translation;
    if (fTranslationTab == tab.id) {
        if (fTranslator) fTranslator->Cancel();
        fTranslationTab = 0;
    }
    state.request = 0; state.job = 0;
    // The batches read and not yet applied (an apply already sent runs
    // first and releases its own) are read again later.
    json pending = json::array();
    std::vector<const std::string*> lists {&state.pendingIDs, &state.aheadIDs};
    for (const auto& result : state.results) lists.push_back(&result.second);
    for (const auto* list : lists) {
        const auto ids = json::parse(*list, nullptr, false);
        if (ids.is_array()) pending.insert(pending.end(), ids.begin(), ids.end());
    }
    if (!invalidated && !pending.empty() && state.generation == tab.loadGeneration) {
        const auto script = "globalThis.__summitTranslation?.fail(" + std::to_string(state.epoch) + "," + pending.dump() + ")";
        tab.view->EvaluateJavaScriptIsolated(script.c_str(), BMessenger(this), ++fReaderRequest, tab.loadGeneration, true);
    }
    state.pendingIDs.clear(); state.aheadGroups.clear(); state.aheadIDs.clear(); state.results.clear();
    if (!invalidated && state.active && (state.phase == "working" || state.phase == "downloading")) state.phase = "translated";
}
void BrowserWindow::StartTranslation(Tab& tab, bool localOnly)
{
    auto& state = tab.translation;
    if (fTor || tab.loading || state.request || state.from.empty() || state.to.empty()
        || TranslationRoute(AvailableTranslationModels(), state.from, state.to).empty()) return;
    CancelTranslation(tab, false);
    state.localOnly = localOnly;
    state.phase = "working"; state.message = "Preparing page…"; state.dismissed = false;
    TranslationScript(tab, "begin", "__summitTranslation.begin(" + json(state.from).dump() + "," + json(state.to).dump() + ")");
    RefreshNoticeBar();
}
void BrowserWindow::RestoreTranslation(Tab& tab)
{
    CancelTranslation(tab, false);
    tab.translation.dismissed = false;
    TranslationScript(tab, "restore", "globalThis.__summitTranslation?.restore() || {}");
}
// Reader view takes the article from the page's text: a page translated only in
// part gets its own text back first. The page's script knows what is left.
void BrowserWindow::SettleTranslation(Tab& tab)
{
    if (!tab.translation.active) return;
    CancelTranslation(tab, false);
    TranslationScript(tab, "settle", "globalThis.__summitTranslation?.settle() || {}");
}
void BrowserWindow::PrepareTranslation(Tab& tab)
{
    if (fTranslationTab && fTranslationTab != tab.id) {
        if (auto* other = FindTabByID(fTranslationTab)) CancelTranslation(*other, false);
    }
    if (!fTranslator) {
        fTranslator = std::make_unique<PageTranslator>(*this);
        // The hidden view, its worker and the models (hundreds of MB for a
        // pivot) go after five minutes without new text (#334).
        fTranslator->SetIdleRelease(300);
    }
    ScheduleTranslationTick();
    fTranslationTab = tab.id;
    auto& state = tab.translation;
    state.phase = "downloading"; state.message = "Preparing language files…";
    state.job = fTranslator->Prepare(TranslationRoute(AvailableTranslationModels(), state.from, state.to),
        TranslationCache(*fShared), state.localOnly);
    RefreshNoticeBar();
}
void BrowserWindow::ScheduleTranslationTick()
{
    if (fTranslationTimer) return;
    BMessage tick(kTranslationTick);
    fTranslationTimer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, 1000000);
}
void BrowserWindow::TranslationTick()
{
    if (std::none_of(fTabs.begin(), fTabs.end(), [](const Tab& tab) {
        return tab.translation.active || tab.translation.probeAfter;
    })) { fTranslationTimer.reset(); return; }
    auto* tab = ActiveTab();
    if (!tab || tab->loading || tab->processExited || fClosingWindow || tab->closeQueued
        || tab->closeRequested || tab->closeApproved) return;
    auto& state = tab->translation;
    if (!state.active && state.probeAfter && system_time() >= state.probeAfter && !state.request) {
        state.probed = 0;
        ProbeTranslation(*tab);
        return;
    }
    if (!state.active || state.request || (state.phase != "working" && state.phase != "translated")) return;
    // A translated page whose translator was released when idle looks for
    // new text first; the collect result prepares the translator again only
    // when there is some.
    if ((fTranslationTab != tab->id || !fTranslator || !fTranslator->Ready()) && state.phase == "working") {
        PrepareTranslation(*tab); return;
    }
    if ((fTranslator && fTranslator->Busy()) || !state.aheadGroups.empty() || !state.results.empty()) return;
    TranslationScript(*tab, "collect", "__summitTranslation.collect()");
}

// Puts the next translation waiting into the page (#618) unless a script
// of the tab's is out (one at a time; this runs again when it answers).
// True if it sent one.
bool BrowserWindow::ApplyTranslation(Tab& tab)
{
    auto& state = tab.translation;
    if (state.request || !state.active || state.results.empty()) return false;
    const auto values = std::move(state.results.front().first);
    state.results.erase(state.results.begin());
    TranslationScript(tab, "apply", "__summitTranslation.apply(" + std::to_string(state.epoch) + "," + values + ")");
    return true;
}

bool BrowserWindow::TranslationResult(const BMessage& message)
{
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK) return false;
    auto* tab = FindTab(view);
    if (!tab || !tab->translation.request || tab->translation.request != message.GetUInt64("identifier", 0)) return false;
    auto& state = tab->translation;
    const auto action = std::exchange(state.action, {});
    state.request = 0;
    if (fClosingWindow || tab->closeQueued || tab->closeRequested || tab->closeApproved || tab->loading || tab->processExited
        || state.generation != tab->loadGeneration || state.generation != message.GetUInt64("generation", 0)) return true;
    auto fail = [&](const std::string& text) {
        CancelTranslation(*tab, false);
        state.phase = "error"; state.message = text; state.dismissed = false;
        RefreshNoticeBar();
    };
    const std::string text = message.GetString("result", "");
    const auto result = text.size() <= 1000000 ? json::parse(text, nullptr, false) : json();
    if (message.HasString("error") || !result.is_object()) {
        if (action != "probe") fail("Could not read this page for translation.");
        return true;
    }
    try {
        if (action == "probe" || action == "manual-probe") {
            if (result.value("url", "") != tab->url) return true;
            if (action == "probe" && tab->id != fSelected) {
                state.probed = 0; // Recheck on selection, before starting a worker.
                return true;
            }
            if (result.value("active", false)) {
                state.active = true; state.phase = "translated"; state.epoch = result.value("epoch", uint64(0));
                state.from = result.value("source", ""); state.to = result.value("target", "");
                state.truncated = result.value("truncated", false);
                ScheduleTranslationTick();
            } else if (result.value("declaredTarget", false)) {
                // Already in the language translations go to: nothing to offer.
            } else {
                const auto detected = DetectPageLanguage(result.value("text", ""));
                auto target = TranslationTarget(*fShared);
                const auto [blend, automatic] = fShared->Read([&](const Profile& profile) {
                    return std::pair { profile.fingerprintingBlendIn && FingerprintingProtectionInForce(profile, Unrecorded(tab)),
                        profile.translation.autoBlendIn };
                });
                if (!blend && target.empty() && result.contains("languages") && result["languages"].is_array())
                    target = PreferredPageLanguage(result["languages"].get<std::vector<std::string>>());
                const auto route = TranslationRoute(AvailableTranslationModels(), detected.code, target);
                if (PageNeedsTranslation(detected, target) && !route.empty()) {
                    state.from = detected.code; state.to = target; state.dismissed = false;
                    // The rules (#334): a site's, then the language's, then
                    // whether pages are offered. Asked from the menu, it is
                    // offered whatever they say. The button shows either way.
                    const bool cached = blend && automatic && action == "probe" && TranslationRouteCached(route, TranslationCache(*fShared));
                    const auto decision = action == "manual-probe" ? TranslationOffer::Offer
                        : fShared->Read([&](const Profile& profile) {
                              return DecideTranslation(profile.translation, PageLanguageKey(detected.code), CrossSiteCookieSite(tab->url), cached);
                          });
                    state.phase = decision == TranslationOffer::None ? "available" : "offered";
                    if (decision == TranslationOffer::Automatic) StartTranslation(*tab);
                    else if (decision == TranslationOffer::AutomaticLocal) StartTranslation(*tab, true);
                } else if (action == "manual-probe") {
                    state.from.clear(); state.to.clear();
                    state.phase = "error";
                    state.message = !detected.reliable ? "There is not enough text to determine this page's language."
                        : target.empty() ? "Choose a language in the system Locale preferences first."
                        : detected.code == target ? "This page is already in " + TranslationLanguageName(target) + "."
                        : "Local translation from " + TranslationLanguageName(detected.code) + " to " + TranslationLanguageName(target) + " is not available.";
                } else if (!detected.reliable && state.probeAttempts < 4) {
                    // Some applications render their article after the load
                    // event. Retry a few times, with no ongoing idle polling.
                    state.probeAfter = system_time() + state.probeAttempts * 2000000;
                    ScheduleTranslationTick();
                }
            }
        } else if (action == "begin") {
            state.epoch = result.at("epoch").get<uint64>(); state.active = result.value("active", false);
            if (!state.active) { fail("This page could not start translation."); return true; }
            PrepareTranslation(*tab); return true;
        } else if (action == "settle" && result.value("active", false)) {
            // Translated as a whole: it stays so.
        } else if (action == "restore" || action == "settle") {
            state.active = false; state.epoch = result.value("epoch", uint64(0));
            state.phase = "offered"; state.message.clear(); state.dismissed = true;
        } else if (action == "collect") {
            if (!state.active || result.value("epoch", uint64(0)) != state.epoch) return true;
            const auto& groups = result.at("groups");
            state.truncated = result.value("truncated", false);
            if (!groups.is_array() || groups.size() > 256) { fail("This page has too much text in one translation batch."); return true; }
            // The translator still has a batch (this was read ahead of it).
            const bool translating = fTranslationTab == tab->id && fTranslator && fTranslator->Busy();
            if (groups.empty()) {
                // Nothing more for now: done once the batches out have come back.
                if (translating || !state.pendingIDs.empty() || !state.results.empty()) {}
                else if (result.value("translated", uint64(0))) { state.phase = "translated"; state.message.clear(); }
                else { fail("No translatable text was found on this page."); return true; }
            } else {
                json ids = json::array();
                for (const auto& group : groups) for (const auto& id : group.at("ids")) ids.push_back(id);
                state.phase = "working"; state.message = "Translating to " + TranslationLanguageName(state.to) + "…";
                if (fTranslationTab != tab->id || !fTranslator || !fTranslator->Ready()) {
                    state.aheadIDs = ids.dump(); // Released by the cancel.
                    CancelTranslation(*tab, false); PrepareTranslation(*tab); return true;
                }
                if (translating) { state.aheadGroups = groups.dump(); state.aheadIDs = ids.dump(); }
                else {
                    state.pendingIDs = ids.dump();
                    fTranslator->Translate(state.epoch, groups.dump());
                    // The next batch is read while the translator works on this one.
                    if (tab->id == fSelected) TranslationScript(*tab, "collect", "__summitTranslation.collect()");
                }
            }
            ApplyTranslation(*tab);
        } else if (action == "apply") {
            state.truncated = result.value("truncated", false);
            // Then the next batch, ahead of the translator if it is busy.
            if (!ApplyTranslation(*tab) && state.active && tab->id == fSelected && state.aheadGroups.empty()
                && fTranslationTab == tab->id && fTranslator && fTranslator->Ready())
                TranslationScript(*tab, "collect", "__summitTranslation.collect()");
        }
    } catch (...) { fail("Could not process this page for translation."); return true; }
    if (tab->id == fSelected) RefreshNoticeBar();
    return true;
}

void BrowserWindow::TranslationStatus(const BMessage& message)
{
    auto* tab = FindTabByID(fTranslationTab);
    if (!tab || tab->translation.job != message.GetUInt64("job", 0) || !tab->translation.job
        || tab->translation.generation != tab->loadGeneration || tab->loading || tab->processExited) return;
    auto& state = tab->translation;
    const std::string status = message.GetString("state", "");
    if (status == "downloading") {
        state.phase = "downloading"; state.message = message.GetString("text", "");
    } else if (status == "ready") {
        state.phase = "working"; state.message = "Translating to " + TranslationLanguageName(state.to) + "…";
        TranslationScript(*tab, "collect", "__summitTranslation.collect()");
    } else if (status == "result") {
        const std::string text = message.GetString("text", "");
        const auto result = text.size() <= 1000000 ? json::parse(text, nullptr, false) : json();
        if (!result.is_object() || !result.contains("values") || !result["values"].is_array()
            || !result.contains("epoch") || !result["epoch"].is_number_unsigned() || result["epoch"].get<uint64>() != state.epoch) {
            CancelTranslation(*tab, false); state.phase = "error"; state.message = "The local translator returned incomplete text.";
        } else {
            // Each batch is shown as soon as it is translated (#618); the
            // batch read ahead goes to the translator at once.
            state.results.emplace_back(result["values"].dump(), std::exchange(state.pendingIDs, {}));
            if (!state.aheadGroups.empty()) {
                state.pendingIDs = std::exchange(state.aheadIDs, {});
                fTranslator->Translate(state.epoch, std::exchange(state.aheadGroups, {}));
            }
            ApplyTranslation(*tab);
        }
    } else if (status == "error") {
        CancelTranslation(*tab, false); state.phase = "error"; state.message = message.GetString("text", "Could not translate this page.");
    }
    if (tab->id == fSelected) RefreshNoticeBar();
}

bool BrowserWindow::TranslationNotice(Tab& tab)
{
    const auto& state = tab.translation;
    if (state.phase.empty() || state.dismissed || tab.loading || tab.processExited) return false;
    auto button = [&](uint32 what) { auto* message = new BMessage(what); message->AddInt64("tab", tab.id); return message; };
    if (state.phase == "offered") {
        fNoticeBar->SetNotice("Translate " + TranslationLanguageName(state.from) + " to "
            + TranslationLanguageName(state.to) + "? Runs locally; language files download once.",
            {{"Translate", button(kTranslatePage)}, {"Not now", button(kDismissTranslation)}});
    } else if (state.phase == "working" || state.phase == "downloading") {
        fNoticeBar->SetNotice(state.message, {{"Cancel", button(kRestoreTranslation)}});
    } else if (state.phase == "translated") {
        fNoticeBar->SetNotice(std::string(state.truncated ? "Part of this page was translated" : "Translated") + " from "
            + TranslationLanguageName(state.from) + " to " + TranslationLanguageName(state.to) + ".",
            {{"Show original", button(kRestoreTranslation)}, {"Close", button(kDismissTranslation)}});
    } else if (state.phase == "error") {
        std::vector<std::pair<std::string, BMessage*>> buttons;
        if (!state.from.empty() && !state.to.empty()) buttons.emplace_back("Try again", button(kTranslatePage));
        if (state.active) buttons.emplace_back("Show original", button(kRestoreTranslation));
        buttons.emplace_back("Close", button(kDismissTranslation));
        fNoticeBar->SetNotice(state.message, std::move(buttons));
    } else return false;
    return true;
}

void BrowserWindow::RefreshTranslateButton()
{
    auto* tab = ActiveTab();
    const bool visible = tab && !tab->processExited && tab->loadError.empty() && !tab->readerActive
        && !tab->translation.from.empty() && !tab->translation.to.empty()
        && (tab->translation.active || !tab->translation.phase.empty());
    std::string tip;
    if (visible) {
        const auto& state = tab->translation;
        tip = state.active ? "Translated from " + TranslationLanguageName(state.from) + " — show the original or change languages"
            : "Translate this page from " + TranslationLanguageName(state.from);
    }
    SetTranslateButton(visible, visible && tab->translation.active, tip);
}

void BrowserWindow::ShowTranslateMenu()
{
    auto* tab = ActiveTab();
    const BRect frame = TranslateButtonFrame();
    if (!tab || !frame.IsValid()) return;
    const auto& state = tab->translation;
    const auto language = PageLanguageKey(state.from);
    const auto site = CrossSiteCookieSite(tab->url);
    const auto preferences = fShared->Read([](const Profile& profile) { return profile.translation; });
    auto* menu = new CancellableMenu("translate", fMenusCancelled);
    auto command = [&](const std::string& label, const char* action, const std::string& code = {}) {
        auto* message = new BMessage(kTranslateMenuCommand);
        message->AddString("action", action);
        message->AddInt64("tab", tab->id);
        if (!code.empty()) message->AddString("code", code.c_str());
        auto* item = new BMenuItem(label.c_str(), message);
        item->SetTarget(this);
        return item;
    };
    auto* heading = new BMenuItem(("This page is in " + TranslationLanguageName(state.from)).c_str(), nullptr);
    heading->SetEnabled(false);
    menu->AddItem(heading);
    menu->AddSeparatorItem();
    if (state.active) menu->AddItem(command("Show original", "restore"));
    else menu->AddItem(command("Translate to " + TranslationLanguageName(state.to), "translate"));
    auto* from = new BMenu("Translate from");
    auto* to = new BMenu("Translate to");
    for (const auto& code : TranslationLanguages()) {
        auto* source = command(TranslationLanguageName(code), "from", code);
        source->SetMarked(code == state.from);
        from->AddItem(source);
        auto* target = command(TranslationLanguageName(code), "to", code);
        target->SetMarked(code == state.to);
        to->AddItem(target);
    }
    menu->AddItem(from);
    menu->AddItem(to);
    menu->AddSeparatorItem();
    auto* always = command("Always translate " + TranslationLanguageName(state.from), "always");
    always->SetMarked(preferences.always.contains(language));
    menu->AddItem(always);
    auto* never = command("Never translate " + TranslationLanguageName(state.from), "never");
    never->SetMarked(preferences.never.contains(language));
    menu->AddItem(never);
    if (!site.empty()) {
        auto* neverSite = command("Never translate " + site, "never-site");
        neverSite->SetMarked(preferences.neverSites.contains(site));
        menu->AddItem(neverSite);
    }
    auto* offer = command("Offer to translate pages", "offer");
    offer->SetMarked(preferences.offer);
    menu->AddItem(offer);
    menu->AddSeparatorItem();
    menu->AddItem(command("Translate text…", "text"));
    menu->AddItem(command("Language settings…", "settings"));
    menu->SetAsyncAutoDestruct(true);
    menu->Go(frame.LeftBottom() + BPoint(0, 2), true, false, frame, true);
}

void BrowserWindow::TranslateMenuCommand(const BMessage& message)
{
    // Without "tab": the selected tab.
    auto* tab = message.HasInt64("tab") ? FindTabByID(message.GetInt64("tab", 0)) : ActiveTab();
    if (!tab) return;
    auto& state = tab->translation;
    const std::string action = message.GetString("action", ""), code = message.GetString("code", "");
    const auto language = PageLanguageKey(state.from);
    const auto site = CrossSiteCookieSite(tab->url);
    auto change = [&](const std::function<bool(TranslationPreferences&)>& function) {
        fShared->Change([&](Profile& profile) -> uint32 {
            return function(profile.translation) ? SharedProfile::kSettingsChanged : 0;
        }, BMessenger(this));
    };
    // The page stops being translated and the notice goes.
    auto quiet = [&] {
        if (state.active) RestoreTranslation(*tab);
        state.phase = "available";
        state.dismissed = true;
        RefreshNoticeBar();
    };
    if (action == "translate") StartTranslation(*tab);
    else if (action == "restore") RestoreTranslation(*tab);
    else if (action == "from" || action == "to") {
        (action == "from" ? state.from : state.to) = code;
        if (state.from == state.to) { quiet(); return; }
        if (TranslationRoute(AvailableTranslationModels(), state.from, state.to).empty()) {
            state.phase = "error"; state.dismissed = false;
            state.message = "Translation from " + TranslationLanguageName(state.from) + " to "
                + TranslationLanguageName(state.to) + " is not available.";
            RefreshNoticeBar();
            return;
        }
        StartTranslation(*tab);
    } else if (action == "always") {
        bool on = false;
        change([&](TranslationPreferences& preferences) {
            preferences.never.erase(language);
            on = !preferences.always.contains(language);
            if (on) preferences.always.insert(language); else preferences.always.erase(language);
            return true;
        });
        if (on && !state.active) StartTranslation(*tab);
    } else if (action == "never") {
        bool on = false;
        change([&](TranslationPreferences& preferences) {
            preferences.always.erase(language);
            on = !preferences.never.contains(language);
            if (on) preferences.never.insert(language); else preferences.never.erase(language);
            return true;
        });
        if (on) quiet();
    } else if (action == "never-site") {
        bool on = false;
        change([&](TranslationPreferences& preferences) {
            on = !preferences.neverSites.contains(site);
            if (on) preferences.neverSites.insert(site); else preferences.neverSites.erase(site);
            return true;
        });
        if (on) quiet();
    } else if (action == "offer") {
        change([](TranslationPreferences& preferences) { preferences.offer = !preferences.offer; return true; });
    } else if (action == "text") ShowTranslateWindow(fShared, Unrecorded(tab), "");
    else if (action == "settings") PostMessage(kShowLanguagePreferences);
}
}
#endif
