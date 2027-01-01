#include "PageTools.h"

#include "Browser.h"
#include "PictureInPicture.h"
#include "VideoCodecs.h"
#include "WorldScripts.h"

#include "core/PageMinimap.h"
#include "core/ScrollChrome.h"

namespace summit::desktop {

namespace {

constexpr const char* kDarkSheet = "summit-dark-pages-sheet";
constexpr const char* kDarkBackground = "summit-dark-pages-background";

// The background of a page that has none of its own, and of one that has not
// painted yet.
void SetBackground(WebKitWebView* view, bool dark)
{
    constexpr double shade = (summit::darkpages::kBackground & 0xff) / 255.0;
    WebKitColor color { dark ? shade : 1, dark ? shade : 1, dark ? shade : 1, 1 };
    webkit_web_view_set_background_color(view, &color);
}

} // namespace

PageTools::PageTools(Browser& browser)
    : fBrowser(browser)
    , fPagePictures(browser)
    , fMinimap(browser.profile().pageMinimap)
{
}

PageTools::~PageTools()
{
    for (auto& group : fDark)
        if (group.sheet)
            webkit_user_style_sheet_unref(group.sheet);
}

template<typename Call> void PageTools::eachPage(Call call)
{
    for (const auto& window : fBrowser.windows()) {
        for (const auto& tab : window->tabs())
            if (tab->view())
                call(*tab);
        if (Tab* preview = window->preview(); preview && preview->view())
            call(*preview);
    }
}

void PageTools::pageCreated(WebKitWebView* view, const Tab& tab)
{
    apply(view, tab);
}

void PageTools::apply(WebKitWebView* view, const Tab& tab)
{
    const auto& profile = fBrowser.profile();
    static const WorldScript pictures { summit::autopip::kWorldName, summit::autopip::kHandlerName, summit::autopip::kScript,
        summit::autopip::kStopScript, true, &pictureMessage };
    static const WorldScript selection { summit::selectionsearch::kWorldName, summit::selectionsearch::kHandlerName, summit::selectionsearch::kScript,
        summit::selectionsearch::kStopScript, true, &selectionMessage };
    static const WorldScript scrolling { summit::scrollchrome::kWorldName, summit::scrollchrome::kHandlerName, summit::scrollchrome::kScript,
        summit::scrollchrome::kStopScript, false, &scrollMessage };
    SetWorldScript(view, pictures, profile.autoPictureInPicture.enabled);
    SetWorldScript(view, selection, profile.selectionSearchButton);
    SetWorldScript(view, scrolling, profile.hideToolbarWhileScrolling);
    fBrowser.videoCodecs().apply(view);
    applyDark(view, tab);
}

void PageTools::videoCodecsChanged()
{
    eachPage([this](Tab& tab) { fBrowser.videoCodecs().apply(tab.view()); });
}

void PageTools::settingsChanged()
{
    if (fMinimap != fBrowser.profile().pageMinimap) {
        fMinimap = fBrowser.profile().pageMinimap;
        eachPage([this](Tab& tab) {
            if (!tab.isTor())
                EvaluateText(tab.view(), fMinimap ? minimap::kScript : minimap::kStopScript, minimap::kWorldName);
        });
    }
    rebuildDark(false);
    rebuildDark(true);
    eachPage([this](Tab& tab) {
        apply(tab.view(), tab);
        applyBackground(tab);
    });
    for (const auto& window : fBrowser.windows()) {
        if (!fBrowser.profile().selectionSearchButton && window->delegate())
            window->delegate()->selectionSearch(nullptr);
        if (!fBrowser.profile().hideToolbarWhileScrolling)
            window->showScrolledChrome();
        // The menus' switches.
        if (Tab* tab = window->selected(); tab && window->delegate())
            window->delegate()->tabChanged(*tab, SecurityChanged);
    }
}

void PageTools::pageStarting(Tab& tab)
{
    fPagePictures.left(tab);
    applyBackground(tab);
    if (tab.window().selected() == &tab) {
        tab.window().showScrolledChrome();
        if (tab.window().delegate())
            tab.window().delegate()->selectionSearch(nullptr);
    }
}

void PageTools::pageCommitted(Tab& tab)
{
    if (fMinimap && !tab.isTor())
        EvaluateText(tab.view(), minimap::kScript, minimap::kWorldName);
    fPictures.PageGone(tab.id());
    applyBackground(tab);
}

void PageTools::pageGone(Tab& tab)
{
    fPagePictures.left(tab);
    fPictures.PageGone(tab.id());
    if (tab.window().selected() == &tab && tab.window().delegate())
        tab.window().delegate()->selectionSearch(nullptr);
    // The last private tab takes what was found out about its sites with it.
    if (!tab.unrecorded() || !fDark[1].verdicts.Size())
        return;
    for (const auto& window : fBrowser.windows())
        for (const auto& other : window->tabs())
            if (other.get() != &tab && other->unrecorded())
                return;
    fDark[1].verdicts.Clear();
    rebuildDark(true);
}

// ---------------------------------------------------------------- pictures (#719)

void PageTools::pictureMessage(WebKitUserContentManager* manager, const std::string& text)
{
    auto& self = Browser::shared().pageTools();
    if (Tab* tab = Browser::shared().pictureInPicture().tabFor(manager))
        self.fPictures.PageMessage(tab->id(), text);
}

void PageTools::tabLeft(Tab& tab)
{
    fPagePictures.left(tab);
    const auto& settings = fBrowser.profile().autoPictureInPicture;
    if (!settings.enabled || !tab.view() || fBrowser.quitting())
        return;
    summit::autopip::TabState state;
    state.url = tab.url();
    state.audible = tab.playingAudio();
    state.muted = tab.muted();
    state.capturing = tab.capturing();
    state.fullscreen = tab.window().pageFullscreen();
    if (const auto token = fPictures.TabLeft(tab.id(), state, settings))
        fBrowser.pictureInPicture().start(tab, *token, true);
}

void PageTools::tabShown(Tab& tab)
{
    if (fPictures.TabShown(tab.id()))
        fBrowser.pictureInPicture().putBack();
}

void PageTools::openedByHand(Tab& tab)
{
    fPictures.OpenedByHand(tab.id());
}

void PageTools::windowClosed(bool byPerson)
{
    fPictures.Closed(byPerson);
}

bool PageTools::pictureInPictureAllowed(const Tab& tab) const
{
    return summit::autopip::AllowedOn(fBrowser.profile().autoPictureInPicture, tab.url());
}

void PageTools::allowPictureInPicture(Tab& tab, bool allowed)
{
    if (summit::autopip::SetAllowedOn(fBrowser.profile().autoPictureInPicture, tab.url(), allowed))
        fBrowser.saveSoon();
}

// ---------------------------------------------------------------- selection (#720), scrolling (#732)

void PageTools::selectionMessage(WebKitUserContentManager* manager, const std::string& text)
{
    Tab* tab = Browser::shared().pictureInPicture().tabFor(manager);
    if (!tab || tab->window().selected() != tab || !tab->window().delegate())
        return;
    const auto selection = summit::selectionsearch::ParseMessage(text);
    tab->window().delegate()->selectionSearch(selection ? &*selection : nullptr);
}

void PageTools::scrollMessage(WebKitUserContentManager* manager, const std::string& text)
{
    Tab* tab = Browser::shared().pictureInPicture().tabFor(manager);
    if (!tab || tab->window().selected() != tab)
        return;
    if (const auto position = summit::scrollchrome::ParseMessage(text))
        tab->window().pageScrolled(*position);
}

// ---------------------------------------------------------------- dark pages (#739)

summit::darkpages::Verdicts& PageTools::verdicts(bool unrecorded)
{
    return unrecorded ? fDark[1].verdicts : fBrowser.profile().darkPageSites;
}

void PageTools::setDesktopDark(bool dark)
{
    if (dark == fDesktopDark)
        return;
    fDesktopDark = dark;
    if (fBrowser.profile().darkPages.enabled)
        settingsChanged();
}

bool PageTools::darkPagesActive(const Tab& tab) const
{
    return summit::darkpages::Active(fBrowser.profile().darkPages, fDesktopDark, tab.isTor());
}

bool PageTools::darkens(const Tab& tab) const
{
    const auto& profile = fBrowser.profile();
    return summit::darkpages::Darkens(profile.darkPages, tab.unrecorded() ? fDark[1].verdicts : profile.darkPageSites, profile.pageTweaks,
        summit::PageTweakHost(tab.url()));
}

void PageTools::setDarkens(Tab& tab, bool dark)
{
    auto& profile = fBrowser.profile();
    if (tab.unrecorded()
        || !summit::darkpages::SetSite(profile.darkPages, verdicts(false), profile.pageTweaks, summit::PageTweakHost(tab.url()), dark))
        return;
    fBrowser.applySettings();
    fBrowser.saveSoon();
}

void PageTools::sitesChanged()
{
    rebuildDark(false);
    eachPage([this](Tab& tab) { applyDark(tab.view(), tab); });
}

bool PageTools::darkBackground(const Tab& tab) const
{
    if (!darkPagesActive(tab))
        return false;
    // White for a site that stays as it is.
    const auto host = summit::PageTweakHost(tab.url());
    return !fBrowser.profile().darkPages.offSites.contains(host);
}

bool PageTools::hasDarkBackground(WebKitWebView* view)
{
    return view && g_object_get_data(G_OBJECT(view), kDarkBackground);
}

void PageTools::applyBackground(Tab& tab)
{
    if (!tab.view())
        return;
    const bool dark = darkBackground(tab);
    if (dark == bool(g_object_get_data(G_OBJECT(tab.view()), kDarkBackground)))
        return;
    g_object_set_data(G_OBJECT(tab.view()), kDarkBackground, GINT_TO_POINTER(dark));
    SetBackground(tab.view(), dark);
}

void PageTools::rebuildDark(bool unrecorded)
{
    auto& group = fDark[unrecorded];
    const auto& settings = fBrowser.profile().darkPages;
    auto patterns = summit::darkpages::Active(settings, fDesktopDark, false) ? summit::darkpages::Patterns(settings, verdicts(unrecorded))
                                                                            : std::vector<std::string>();
    if (group.built && patterns == group.patterns)
        return;
    group.built = true;
    group.patterns = std::move(patterns);
    if (group.sheet)
        webkit_user_style_sheet_unref(std::exchange(group.sheet, nullptr));
    if (group.patterns.empty())
        return;
    std::vector<const char*> allow;
    for (const auto& pattern : group.patterns)
        allow.push_back(pattern.c_str());
    allow.push_back(nullptr);
    group.sheet = webkit_user_style_sheet_new(summit::darkpages::StyleSheet().c_str(), WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_STYLE_LEVEL_USER, allow.data(), nullptr);
}

void PageTools::applyDark(WebKitWebView* view, const Tab& tab)
{
    static const WorldScript script { summit::darkpages::kWorldName, summit::darkpages::kHandlerName, summit::darkpages::kScript,
        summit::darkpages::kStopScript, true, &darkMessage };
    const bool active = darkPagesActive(tab);
    SetWorldScript(view, script, active);
    auto& group = fDark[tab.unrecorded()];
    if (!group.built)
        rebuildDark(tab.unrecorded());
    auto* manager = webkit_web_view_get_user_content_manager(view);
    auto* wanted = active ? group.sheet : nullptr;
    auto* given = manager ? static_cast<WebKitUserStyleSheet*>(g_object_get_data(G_OBJECT(manager), kDarkSheet)) : nullptr;
    if (!manager || given == wanted)
        return;
    // The new one first: no moment without.
    if (wanted)
        webkit_user_content_manager_add_style_sheet(manager, wanted);
    if (given)
        webkit_user_content_manager_remove_style_sheet(manager, given);
    if (wanted)
        g_object_set_data_full(G_OBJECT(manager), kDarkSheet, webkit_user_style_sheet_ref(wanted),
            [](gpointer sheet) { webkit_user_style_sheet_unref(static_cast<WebKitUserStyleSheet*>(sheet)); });
    else
        g_object_set_data(G_OBJECT(manager), kDarkSheet, nullptr);
}

void PageTools::darkMessage(WebKitUserContentManager* manager, const std::string& text)
{
    auto& browser = Browser::shared();
    auto& self = browser.pageTools();
    Tab* tab = browser.pictureInPicture().tabFor(manager);
    const auto report = summit::darkpages::ParseMessage(text);
    if (!tab || !report)
        return;
    const bool unrecorded = tab->unrecorded();
    auto& verdicts = self.verdicts(unrecorded);
    if (verdicts.Learn(*report, g_get_real_time() / G_USEC_PER_SEC)) {
        self.rebuildDark(unrecorded);
        self.eachPage([&](Tab& page) {
            if (page.unrecorded() == unrecorded)
                self.applyDark(page.view(), page);
        });
    }
    if (verdicts.TakeUnsaved() && !unrecorded)
        browser.saveSoon();
}

} // namespace summit::desktop
