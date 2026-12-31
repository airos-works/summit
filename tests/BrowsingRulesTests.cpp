// Mouse gestures, Memory Saver, closing questions and defaults for sites
// (#717, #729, #730, #735), and their saved form.
#include "core/CloseQuestions.h"
#include "core/Commands.h"
#include "core/FrequentSites.h"
#include "core/HistoryVisits.h"
#include "core/MemorySaver.h"
#include "core/MouseGestures.h"
#include "core/SiteDefaults.h"
#include "core/Wording.h"
#include <iostream>

using namespace summit;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
std::optional<std::string> Draw(const std::vector<std::pair<double, double>>& path, const mouse::Settings& settings, bool* gesture = nullptr)
{
    mouse::Recognizer recognizer;
    recognizer.Begin(500, 500);
    double x = 500, y = 500;
    for (auto [dx, dy] : path)
        for (int i = 0; i < 20; ++i) recognizer.Move(x += dx / 20, y += dy / 20);
    auto command = recognizer.End(settings);
    if (gesture) *gesture = recognizer.WasGesture();
    return command;
}
memory::Tab Idle(uint64_t id, int64_t lastUsed, uint64_t mib = 0)
{
    memory::Tab tab;
    tab.tab.id = id;
    tab.tab.url = "https://a.test/";
    tab.tab.lastUsed = lastUsed;
    tab.memory = mib * memory::kMiB;
    return tab;
}
}

int main()
{
    // Gestures.
    mouse::Settings settings;
    bool gesture = true;
    Expect(!Draw({ { 10, 5 } }, settings, &gesture) && !gesture, "a shaky click is a click");
    Expect(Draw({ { -120, 8 } }, settings) == "back", "left");
    Expect(Draw({ { 0, 100 }, { 100, 0 } }, settings) == "close-tab", "down, right");
    Expect(Draw({ { 0, -90 }, { 0, 90 } }, settings) == "reload", "up, down");
    Expect(!Draw({ { 0, 100 }, { 100, 0 }, { 0, 100 } }, settings, &gesture) && gesture, "three strokes mean nothing");
    Expect(!Draw({ { 0, 100 }, { -100, 0 } }, settings, &gesture) && gesture, "strokes without a command");
    settings.strokes = { { "DL", "print" }, { "L", "" } };
    Expect(Draw({ { 0, 100 }, { -100, 0 } }, settings) == "print" && !Draw({ { -120, 0 } }, settings), "own gestures");
    mouse::Recognizer cancelled;
    cancelled.Begin(0, 0);
    cancelled.Move(-100, 0);
    cancelled.Cancel();
    Expect(!cancelled.End(settings) && cancelled.WasGesture() && !cancelled.Active(), "cancelled");
    Expect(mouse::CommandForButton(settings, 4) == "back" && mouse::CommandForButton(settings, 5) == "forward" && mouse::CommandForButton(settings, 3).empty(), "buttons");
    settings.buttons = { { "4", "" }, { "8", "new-tab" } };
    Expect(mouse::CommandForButton(settings, 4).empty() && mouse::CommandForButton(settings, 8) == "new-tab", "own buttons");
    Expect(mouse::StrokeArrows("DR") == "\xE2\x86\x93\xE2\x86\x92" && !mouse::ValidStrokes("LL") && !mouse::ValidStrokes("LRU") && mouse::ValidStrokes("UD"), "strokes");
    Expect(mouse::AllStrokes().size() == 16 && mouse::StrokeWords("DR") == "Down, then right", "editor's gestures");
    for (const auto& strokes : mouse::AllStrokes()) Expect(mouse::ValidStrokes(strokes), "gesture " + strokes);
    mouse::Settings edited;
    mouse::SetStrokes(edited, "L", "");
    mouse::SetStrokes(edited, "RD", "new-tab");
    mouse::SetButton(edited, 6, "close-tab");
    mouse::SetButton(edited, 3, "close-tab");
    Expect(mouse::CommandForStrokes(edited, "L").empty() && mouse::CommandForStrokes(edited, "RD") == "new-tab" && edited.buttons.size() == 1, "edited gestures");
    mouse::SetStrokes(edited, "L", "back");
    mouse::SetStrokes(edited, "RD", "");
    mouse::SetButton(edited, 6, "");
    Expect(edited == mouse::Settings(), "defaults are not kept");
    for (const auto& item : mouse::DefaultGestures()) Expect(commands::Find(item.command), "command " + std::string(item.command));
    Expect(mouse::Autoscrolls(settings, false) && !mouse::Autoscrolls(settings, true), "autoscroll by default");
    settings.autoscroll = "on";
    Expect(mouse::Autoscrolls(settings, true), "autoscroll on");
    Expect(!settings.historySwipe, "touchpad navigation starts off");
    settings.historySwipe = true;
    settings.gestures = true;
    settings.wheelZoom = false;
    Expect(mouse::FromJson(mouse::ToJson(settings)) == settings, "mouse round trip");
    Expect(mouse::FromJson(nlohmann::json::parse(R"({"strokes":{"XX":"back","L":"no-such"},"buttons":{"2":"back","x":"back"},"autoscroll":3})")) == mouse::Settings(), "bad settings");

    // Memory budget.
    using namespace memory;
    const auto balanced = BudgetFor(Mode::Balanced, 16 * kGiB);
    Expect(balanced.awake == 8 && balanced.idle == 20 * 60000 && balanced.soft == 3584 * kMiB && balanced.hard == 4608 * kMiB, "16 GiB");
    Expect(BudgetFor(Mode::Moderate, 16 * kGiB).awake == 16 && BudgetFor(Mode::Maximum, 16 * kGiB).awake == 4, "modes");
    Expect(BudgetFor(Mode::Balanced, 4 * kGiB).soft == 1536 * kMiB && BudgetFor(Mode::Balanced, 128 * kGiB).awake == 14, "limits");
    Expect(BudgetFor(Mode::Off, 16 * kGiB).awake == 0 && BudgetFor(Mode::Balanced, 0).awake == 0, "off");
    Expect(PressureOf(3500 * kMiB, balanced, Pressure::None) == Pressure::None && PressureOf(3500 * kMiB, balanced, Pressure::Soft) == Pressure::Soft
        && PressureOf(4400 * kMiB, balanced, Pressure::Hard) == Pressure::Hard && PressureOf(3000 * kMiB, balanced, Pressure::Hard) == Pressure::None, "hysteresis");
    const auto phone = PhoneBudgetFor(Mode::Balanced, 8 * kGiB, 6);
    Expect(PhoneBudgetFor(Mode::Moderate, 3 * kGiB - 1).awake == 2
        && PhoneBudgetFor(Mode::Moderate, 3 * kGiB).awake == 3
        && PhoneBudgetFor(Mode::Moderate, 5 * kGiB).awake == 4
        && PhoneBudgetFor(Mode::Balanced, 7 * kGiB).awake == phone.awake
        && PhoneBudgetFor(Mode::Moderate, 11 * kGiB).awake == 8, "mobile RAM bands");
    Expect(phone.awake == 4 && phone.idle == 20 * 60000 && phone.soft == 8 * kGiB / 5 && phone.hard == 8 * kGiB / 10 * 3, "phone");
    Expect(PhoneBudgetFor(Mode::Moderate, 8 * kGiB, 6).awake == 6 && PhoneBudgetFor(Mode::Maximum, 8 * kGiB, 6).awake == 2
        && PhoneBudgetFor(Mode::Maximum, 2 * kGiB, 2).awake == 2 && PhoneBudgetFor(Mode::Balanced, 2 * kGiB, 2).soft == 512 * kMiB
        && PhoneBudgetFor(Mode::Off, 8 * kGiB, 6).awake == 0, "phone modes");
    const int64_t now = 100 * 60000, minute = 60000;
    {
        std::vector<memory::Tab> pages;
        for (uint64_t id = 1; id <= 8; ++id) pages.push_back(Idle(id, now - (12 - int64_t(id)) * minute, 0));
        pages[0].pinned = true;
        pages[1].tab.editedForm = true;
        pages[2].reopened = now - minute;
        pages[3].tab.offTheRecord = true;
        Expect(TabsToUnload(pages, now, 0, balanced, Pressure::Soft, {}) == std::vector<uint64_t>{5}, "warning without byte counts");
        Expect(TabsToUnload(pages, now, 0, balanced, Pressure::Hard, {}) == std::vector<uint64_t>{3, 5, 6, 7}, "critical pressure without byte counts");
        pages[6].memory = 600 * kMiB;
        Expect(TabsToUnload(pages, now, 0, balanced, Pressure::Soft, {}) == std::vector<uint64_t>{7}, "warning prefers heavy tabs");
        Expect(TabsToUnload(pages, now, 0, {}, Pressure::Hard, {}).empty(), "off stays off under pressure");
    }
    std::vector<memory::Tab> tabs;
    for (uint64_t i = 1; i <= 11; ++i) tabs.push_back(Idle(i, now - int64_t(40 - i) * minute, i == 6 ? 900 : 100));
    Expect(TabsToUnload(tabs, now, 0, balanced, Pressure::None, {}) == std::vector<uint64_t> { 1, 2, 3 }, "longest unused over the number");
    tabs[0].pinned = true;
    tabs[1].switches = 20;
    tabs[2].reopened = now - minute;
    Expect(TabsToUnload(tabs, now, 0, balanced, Pressure::None, {}) == std::vector<uint64_t> { 4, 5, 6 }, "pins last, valued tabs stay");
    Expect(TabsToUnload(tabs, now, 3900 * kMiB, balanced, Pressure::Soft, {}).front() == 6, "heaviest first");
    {
        // The system is short: a budget Summit itself is under still unloads as much as is missing.
        const std::vector<memory::Tab> three { Idle(1, now - 9 * minute, 200), Idle(2, now - 8 * minute, 300), Idle(3, now - 2 * minute, 400) };
        auto budget = phone;
        Expect(WithSystemPressure(budget, 900 * kMiB, 0, false, Pressure::None) == Pressure::None && budget.soft == phone.soft, "no shortage");
        const auto soft = WithSystemPressure(budget, 900 * kMiB, 250 * kMiB, false, Pressure::None);
        Expect(soft == Pressure::Soft && TabsToUnload(three, now, 900 * kMiB, budget, soft, {}) == std::vector<uint64_t> { 2 }, "covers the shortage");
        budget = phone;
        const auto severe = WithSystemPressure(budget, 900 * kMiB, 600 * kMiB, true, Pressure::None);
        Expect(severe == Pressure::Hard && TabsToUnload(three, now, 900 * kMiB, budget, severe, {}) == std::vector<uint64_t> { 3, 2 }, "severe shortage");
    }
    auto few = std::vector<memory::Tab> { Idle(1, now - 2 * minute, 500), Idle(2, now - 9 * minute, 200), Idle(3, now - 9 * minute, 300) };
    Expect(TabsToUnload(few, now, 3600 * kMiB, balanced, Pressure::Soft, {}) == std::vector<uint64_t> { 3 }, "only as many as needed, none used lately");
    Expect(TabsToUnload(few, now, 5000 * kMiB, balanced, Pressure::Hard, {}) == std::vector<uint64_t> { 1, 3 }, "hard pressure");
    few[2].tab.audible = true;
    Expect(TabsToUnload(few, now, 9000 * kMiB, balanced, Pressure::Hard, {}) == std::vector<uint64_t> { 1, 2 }, "playing tabs stay always");
    Expect(TabsToUnload(few, now, 9000 * kMiB, balanced, Pressure::Hard, { "a.test" }).empty(), "sites kept awake");
    for (auto mode : { Mode::Off, Mode::Moderate, Mode::Balanced, Mode::Maximum }) Expect(ParseMode(ModeName(mode)) == mode, "mode names");

    // Questions.
    Profile profile;
    ClosingState state;
    state.tabs = 3;
    Expect(AskBeforeClosing(Closing::Window, state, profile).has_value(), "window");
    Expect(AskBeforeClosing(Closing::Window, state, profile)->text == PlatformCase("Reopen Closed Tab") + " brings it back.", "without Reopen Closed Window");
    state.reopensWindows = true;
    Expect(AskBeforeClosing(Closing::Window, state, profile)->text.starts_with(PlatformCase("Reopen Closed Window") + " "), "with Reopen Closed Window");
    Expect(AskBeforeClosing(Closing::Group, state, profile)->text == PlatformCase("Reopen Closed Tab") + " brings them back.", "a group without undo");
    state.privateWindow = true;
    Expect(AskBeforeClosing(Closing::Group, state, profile)->text == "Private tabs can't be reopened.", "a private group that takes its window along");
    state.privateWindow = false;
    state.undoesTabs = true;
    Expect(AskBeforeClosing(Closing::Group, state, profile)->text == PlatformCase("Undo Tab Change") + " brings it back.", "a group with undo");
    state.lastWindow = true;
    Expect(!AskBeforeClosing(Closing::Window, state, profile), "the last window comes back");
    state.privateWindow = true;
    Expect(AskBeforeClosing(Closing::Window, state, profile).has_value(), "private tabs do not");
    state.tabs = 1;
    Expect(!AskBeforeClosing(Closing::Window, state, profile) && !AskBeforeClosing(Closing::Group, state, profile) && !AskBeforeClosing(Closing::Quit, state, profile), "nothing to ask");
    state.downloads = 2;
    Expect(AskBeforeClosing(Closing::Quit, state, profile)->title == "Quit and stop 2 downloads?", "downloads");
    StopAsking(Closing::Quit, profile);
    Expect(!AskBeforeClosing(Closing::Quit, state, profile) && profile.closeWarnings.window, "each has its own switch");

    // Pages with changes.
    Expect(AskBeforeLosingChanges(1, 1).title == "Leave this page?" && AskBeforeLosingChanges(1, 5).title == "Leave this page too?", "one page with changes");
    Expect(AskBeforeLosingChanges(3, 5).text.find("3 of them") != std::string::npos && AskBeforeLosingChanges(2, 2).stay == "Stay", "several with changes");

    // Sites.
    Expect(SetSiteMuted(profile.mutedSites, "https://www.a.test/x", true) && SiteMuted(profile.mutedSites, "http://a.test/") && !SiteMuted(profile.mutedSites, "https://b.a.test/"), "muted");
    Expect(!SetSiteMuted(profile.mutedSites, "about:blank", true), "no site");
    profile.sitePermissions["notifications"]["https://a.test"] = true;
    Expect(AnswerNotificationRequest(profile.sitePermissions, "https://a.test", true) == NotificationAnswer::Allow
        && AnswerNotificationRequest(profile.sitePermissions, "https://b.test", true) == NotificationAnswer::Deny
        && AnswerNotificationRequest(profile.sitePermissions, "https://b.test", false) == NotificationAnswer::Ask, "notifications");
    {
        auto& answers = profile.sitePermissions["autoplay"];
        answers["https://a.test"] = answers["https://a.test:8443"] = true;
        answers["https://b.test"] = false;
        const auto autoplay = [&](const char* url, const char* byDefault, SavedAnswers kept = SavedAnswers::All) {
            return AutoplayFor(profile.sitePermissions, url, byDefault, kept);
        };
        Expect(autoplay("https://a.test/x?y#z", "block") == "allow" && autoplay("https://me:pw@a.test:8443/", "block") == "allow"
            && autoplay("https://a.test/@b.test/", "block") == "allow" && autoplay("https://b.test/", "allow") == "block", "autoplay: the site's answer");
        Expect(autoplay("http://a.test/", "block") == "block" && autoplay("https://www.a.test/", "block-audio") == "block-audio"
            && autoplay("about:blank", "allow") == "allow", "autoplay: the default");
        Expect(autoplay("https://a.test/", "block", SavedAnswers::Refusals) == "block" && autoplay("https://b.test/", "allow", SavedAnswers::Refusals) == "block"
            && autoplay("https://b.test/", "allow", SavedAnswers::None) == "allow", "autoplay: private and Tor pages");
        profile.sitePermissions.erase("autoplay");
    }

    // Whose saved answers a page has.
    Expect(AnswerAddress("https://a.test:8443/x") == "https://a.test:8443/x" && AnswerAddress("blob:https://a.test/1-2") == "https://a.test/1-2"
        && AnswerAddress("BLOB:http://a.test/1-2") == "http://a.test/1-2" && AnswerAddress("file:///x.html") == "file:///x.html", "answers: an origin");
    for (const char* url : { "", "about:blank", "data:text/html,x", "blob:null/1-2", "blob:", "blob:file:///1-2", "blob:blob:https://a.test/1" })
        Expect(AnswerAddress(url).empty(), url);

    // The profile keeps all of it.
    profile.blockNotificationRequests = profile.startUnloaded = true;
    profile.startPages = { "https://a.test/", "https://b.test/" };
    profile.mouse = settings;
    profile.memorySaver = "maximum";
    routing::Rule rule;
    rule.text = "a.test";
    profile.linkRouting.rules = { rule };
    std::string error;
    const auto read = Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    Expect(error.empty() && read.blockNotificationRequests && read.startUnloaded && read.startPages == profile.startPages && read.mouse == settings
        && read.memorySaver == "maximum" && read.linkRouting == profile.linkRouting && read.mutedSites == profile.mutedSites && read.closeWarnings == profile.closeWarnings, "profile " + error);
    Expect(profile.ForgetSite("a.test") && profile.mutedSites.empty() && profile.linkRouting.rules.empty() && profile.startPages == std::vector<std::string> { "https://b.test/" }, "forget a site");
    // Frequent sites of a start page (#741).
    {
        const int64_t today = 1'800'000'000, day = 86400;
        auto page = [&](const std::string& url, const std::string& title, std::vector<int64_t> daysAgo) {
            PageRecord record { url, title };
            for (auto& ago : daysAgo) ago = (today - ago * day) * 1000000 - (&ago - daysAgo.data());
            SetHistoryVisitTimes(record, daysAgo);
            return record;
        };
        const std::vector<PageRecord> history {
            page("https://news.test/a", "Story A", { 0, 1, 2 }), page("https://www.news.test/", "The News", { 3 }),
            page("https://old.test/", "Old", { 28, 28, 29, 29, 29 }), page("https://gone.test/", "Gone", { 40, 41, 42 }),
            page("https://once.test/", "Once", { 0 }), page("https://mail.test/inbox", "Inbox (3)", { 0, 0, 0, 1, 1 }), page("file:///x", "File", { 0, 0 }),
        };
        const auto sites = FrequentSites(history, today, 8);
        Expect(sites.size() == 3 && sites[0] == FrequentSite { "mail.test", "mail.test", "https://mail.test/inbox" }
            && sites[1] == FrequentSite { "news.test", "The News", "https://www.news.test/" } && sites[2].host == "old.test", "frequent sites");
        Expect(FrequentSites(history, today, 1).size() == 1 && FrequentSites({}, today, 8).empty(), "frequent sites, limit");
    }
    if (!failures) std::cout << "Browsing rules tests passed\n";
    return failures != 0;
}
