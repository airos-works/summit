// Summit for KDE: the application (Qt 6 widgets). One process, a window per
// browser window; launching Summit again opens a window in the running one
// (GApplication's D-Bus uniqueness, as the GNOME shell has it: Qt's event
// loop on Linux is GLib's, which also delivers GApplication's calls).
#include "../common/Profiler.h"
#include "../common/SandboxCheck.h"
#include "../common/StartGuard.h"
#include "../common/SessionEnd.h"
#include "../common/DefaultBrowser.h"
#include "../common/Extensions.h"
#include "../common/RecentFiles.h"
#include "Announce.h"
#include "BrowserWindow.h"
#include "SettingsPages.h"
#include "PageAccessible.h"
#include "PictureInPictureWindow.h"
#include "WebViewWidget.h"

#include "core/Address.h"
#include "core/LogText.h"
#include "core/TabOrganizer.h"
#include "core/UserAgent.h"

#include <sys/stat.h>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QBuffer>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QFrame>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QIcon>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QMessageBox>
#include <QPointer>
#include <QMimeDatabase>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

#include <gio/gio.h>
#include <glib-unix.h>
#include <signal.h>

#include <algorithm>
#include <cstring>
#include <string>

using summit::desktop::Browser;
using summit::desktop::FollowSessionEnd;
using summit::kde::BrowserWindow;

namespace {

BrowserWindow* activeWindow()
{
    if (auto* window = qobject_cast<BrowserWindow*>(QApplication::activeWindow()))
        return window;
    // The last browser window shown.
    BrowserWindow* found = nullptr;
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (auto* window = qobject_cast<BrowserWindow*>(widget); window && window->isVisible() && !window->window().isPrivate())
            found = window;
    }
    return found;
}

BrowserWindow* newWindow(bool isPrivate, const std::string& url = {})
{
    auto* window = new BrowserWindow(isPrivate);
    Browser::shared().takeLastFrame(window->window());
    window->window().newTab(url);
    window->show();
    return window;
}

// A window of a saved session (Browser::openSessionWindows).
void openSessionWindow(const summit::WindowSession& saved)
{
    auto* window = new BrowserWindow(false);
    auto& model = window->window();
    window->restoreTabs(saved);
    model.restoreSpaces(saved);
    model.restoreChrome(saved);
    model.restoreFrame(saved);
    model.restoreTilings(saved.tilings);
    model.restoreGroups(saved.groups, saved.tabGroups);
    model.restorePinFolders(saved);
    Browser::shared().extensions().restoreSidebar(model, saved.sidebar);
    Browser::shared().selectRestored(model, saved.selected);
    window->show();
}

// Safe Mode (#628): the first normal window says so, with what can be
// turned back on.
void safeModeNotice(BrowserWindow* window)
{
    if (window && !window->window().isPrivate() && Browser::shared().takeSafeModeStart())
        Browser::shared().showSafeModeNotice(window->window());
}

// The first window: the last session's windows, or the home page.
void openFirstWindows()
{
    // Safe Mode (#628): one new window; the last session waits for Restore
    // Last Session.
    if (Browser::shared().takeSafeModeStart()) {
        Browser::shared().takeStartPages(); // none in Safe Mode
        auto* window = newWindow(false);
        Browser::shared().showSafeModeNotice(window->window());
        return;
    }
    auto session = Browser::shared().savedSession();
    if (!session.empty())
        Browser::shared().savedSessionOpened();
    if (!Browser::shared().openSessionWindows(std::move(session), true)) {
        const auto pages = Browser::shared().takeStartPages();
        auto* window = newWindow(false, pages.empty() ? std::string() : pages.front());
        Browser::shared().openStartPages(window->window(), pages, 1, false);
    }
}

// A web app's window (#75): brought forward when open, else made.
void openWebApp(const std::string& id)
{
    if (auto* open = Browser::shared().webAppWindow(id)) {
        if (open->delegate())
            open->delegate()->presentWindow();
        return;
    }
    if (!Browser::shared().profile().FindWebApp(id))
        Browser::shared().openWaitingSession(); // (the notice below is in a normal window)
    auto* window = new BrowserWindow(false);
    if (!Browser::shared().makeWebApp(window->window(), id)) {
        window->window().newTab();
        window->show();
        window->notice("This web app is no longer installed. Install the site again with File › Install as App….");
        return;
    }
    window->becomeWebApp();
    window->show();
}

// Push messages (#148) arrive only while Summit runs: when the last window
// closes while a site may notify (Preferences › General), Summit runs on
// without windows, as air/OS's, with an icon in the system tray that opens
// the windows again or quits. Starting Summit again opens them too.
QPointer<QSystemTrayIcon> gBackgroundIcon;
bool gBackground = false;

void leaveBackground()
{
    if (!std::exchange(gBackground, false))
        return;
    if (gBackgroundIcon)
        gBackgroundIcon->hide();
}

void enterBackground()
{
    gBackground = true;
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    bool first = !gBackgroundIcon;
    if (first) {
        auto* icon = new QSystemTrayIcon(QApplication::windowIcon(), qApp);
        icon->setToolTip(QStringLiteral("Summit — running for notifications from sites"));
        auto* menu = new QMenu;
        menu->addAction(QStringLiteral("Open Summit"), [] { openFirstWindows(); });
        menu->addAction(QStringLiteral("Quit Summit"), [] {
            Browser::shared().quit();
            QApplication::quit();
        });
        icon->setContextMenu(menu);
        QObject::connect(icon, &QSystemTrayIcon::activated, [](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
                openFirstWindows();
        });
        gBackgroundIcon = icon;
    }
    gBackgroundIcon->show();
    if (first)
        gBackgroundIcon->showMessage(QStringLiteral("Summit is running in the background"),
            QStringLiteral("Sites you allowed can still send notifications. Quit Summit from this icon to stop them."));
}

void openUrls(const std::vector<std::string>& urls)
{
    if (auto* window = Browser::shared().openFromOutside(urls))
        safeModeNotice(dynamic_cast<BrowserWindow*>(window->delegate()));
}

} // namespace

namespace summit::kde {

// Return in a field takes the field's text. A plain QDialog would also press
// its first button, "Make Summit the Default Browser".
class SettingsDialog final : public QDialog {
public:
    using QDialog::QDialog;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
            QDialog::keyPressEvent(event);
        else if (auto* button = qobject_cast<QPushButton*>(focusWidget()))
            button->click();
    }
};

// Preferences (the profile's settings, as air/OS's Preferences window has them).
void showPreferences(QWidget* parent, const std::string& page)
{
    // One window for the settings: asked for again it comes to the front, or
    // makes way for one with the page that is wanted now.
    static QPointer<QDialog> open;
    if (open && page.empty()) {
        open->setWindowState(open->windowState() & ~Qt::WindowMinimized);
        open->raise();
        open->activateWindow();
        return;
    }
    if (open)
        open->close();
    auto& browser = Browser::shared();
    auto& profile = browser.profile();
    auto* dialog = new SettingsDialog(parent);
    open = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Configure Summit"));
    auto* dialogLayout = new QVBoxLayout(dialog);
    auto* pages = new summit::kde::SettingsPages(dialog);
    auto* found = addPreferencesSearch(dialog, dialogLayout, pages);
    auto* layout = pages->addScrolled("general", QStringLiteral("General"), "configure");
    auto* lookLayout = pages->addScrolled("appearance", QStringLiteral("Appearance"), "preferences-desktop-theme");
    auto* tabsLayout = pages->addScrolled("tabs", QStringLiteral("Tabs"), "tab-new");
    auto* browsingLayout = pages->addScrolled("browsing", QStringLiteral("Browsing"), "internet-web-browser");
    auto* privacyLayout = pages->addScrolled("privacy", QStringLiteral("Privacy"), "security-high");
    auto* autofillLayout = pages->addScrolled("autofill", QStringLiteral("Passwords and AutoFill"), "dialog-password");
    auto* privacyPage = privacyLayout->parentWidget();

    auto* starting = new QGroupBox(QStringLiteral("Starting"), dialog);
    auto* startingForm = new QFormLayout(starting);
    summit::kde::addStartRows(startingForm, starting);
    // Push messages (#148) arrive only while Summit runs.
    auto* background = new QCheckBox(QStringLiteral("Keep running after the last window closes, for notifications from sites"), starting);
    background->setChecked(profile.backgroundNotifications);
    QObject::connect(background, &QCheckBox::toggled, dialog, [](bool on) {
        Browser::shared().profile().backgroundNotifications = on;
        Browser::shared().saveSoon();
    });
    startingForm->addRow(background);
    // As air/OS's Preferences: the desktop's browser for web links.
    auto* defaultInfo = new QLabel(starting);
    auto* makeDefault = new QPushButton(QStringLiteral("Make Summit the Default Browser"), starting);
    auto showDefault = [defaultInfo, makeDefault] {
        const auto state = summit::desktop::QueryDefaultBrowser();
        defaultInfo->setText(state.isDefault ? QStringLiteral("Summit opens web links.") : state.current.empty()
            ? QStringLiteral("No browser opens web links.") : QStringLiteral("Web links open in %1.").arg(QString::fromStdString(state.current)));
        makeDefault->setEnabled(!state.isDefault);
    };
    showDefault();
    QObject::connect(makeDefault, &QPushButton::clicked, dialog, [showDefault, defaultInfo] {
        const auto error = summit::desktop::MakeDefaultBrowser();
        showDefault();
        if (!error.empty())
            defaultInfo->setText(QString::fromStdString(error));
    });
    auto* defaultRow = new QHBoxLayout;
    defaultRow->addWidget(defaultInfo, 1);
    defaultRow->addWidget(makeDefault);
    startingForm->addRow(QStringLiteral("Default browser:"), defaultRow);
    auto* home = new QLineEdit(QString::fromStdString(profile.homeURL), starting);
    home->setPlaceholderText(QStringLiteral("A blank page"));
    QObject::connect(home, &QLineEdit::editingFinished, dialog, [home] {
        std::string text = summit::Trim(home->text().toStdString());
        Browser::shared().profile().homeURL = text.empty() ? std::string() : summit::ResolveAddress(text).url;
        Browser::shared().saveSoon();
    });
    startingForm->addRow(QStringLiteral("Home page:"), home);
    startingForm->addRow(updateCheckBox(starting));
    startingForm->addRow(crashReportBox(starting));
    layout->addWidget(starting);
    // Tabs (#632, #633, #645): profile.tabPreferences, as air/OS's.
    {
        auto* tabs = new QGroupBox(QStringLiteral("Tabs"), dialog);
        auto* form = new QFormLayout(tabs);
        const auto& preferences = profile.tabPreferences;
        auto toggle = [&](const QString& title, bool on, void (*set)(bool)) {
            auto* box = new QCheckBox(title, tabs);
            box->setChecked(on);
            QObject::connect(box, &QCheckBox::toggled, dialog, [set](bool on) {
                set(on);
                Browser::shared().tabPreferencesChanged();
            });
            form->addRow(box);
        };
        auto choice = [&](const QString& title, const QStringList& labels, int selected, void (*set)(int)) {
            auto* combo = new QComboBox(tabs);
            combo->addItems(labels);
            combo->setCurrentIndex(selected);
            QObject::connect(combo, &QComboBox::currentIndexChanged, dialog, [set](int index) {
                set(index);
                Browser::shared().tabPreferencesChanged();
            });
            form->addRow(title, combo);
        };
        toggle(QStringLiteral("Cycle through recently used tabs with Ctrl+Tab"), profile.recentTabOrder,
            [](bool on) { Browser::shared().profile().recentTabOrder = on; });
        toggle(QStringLiteral("Show the same tabs in every window"), preferences.shareAcrossWindows, [](bool on) {
            Browser::shared().profile().tabPreferences.shareAcrossWindows = on;
            Browser::shared().sharingChanged();
        });
        using Place = summit::Profile::TabPreferences::Place;
        choice(QStringLiteral("Where new tabs open:"),
            { QStringLiteral("At the end"), QStringLiteral("Next to the current tab"), QStringLiteral("At the top, below the pins") },
            static_cast<int>(preferences.NewTabPlace()), [](int index) {
                static constexpr Place places[] = { Place::End, Place::Next, Place::Top };
                if (index >= 0 && static_cast<size_t>(index) < std::size(places))
                    Browser::shared().profile().tabPreferences.SetNewTabPlace(places[index]);
            });
        toggle(QStringLiteral("Open new tabs in the group of the current tab"), preferences.newTabsInGroup,
            [](bool on) { Browser::shared().profile().tabPreferences.newTabsInGroup = on; });
        toggle(QStringLiteral("Return to the opener when closing a tab"), preferences.returnToOpener,
            [](bool on) { Browser::shared().profile().tabPreferences.returnToOpener = on; });
        toggle(QStringLiteral("Open pop-up windows as tabs"), Browser::shared().profile().PopUpsAsTabs(true),
            [](bool on) { Browser::shared().profile().popUps = on ? "tabs" : "windows"; });
        if (Browser::shared().canKeepAbove)
            toggle(QStringLiteral("Keep small windows above other windows"), Browser::shared().profile().smallWindowsAbove,
                [](bool on) { Browser::shared().profile().smallWindowsAbove = on; });
        int hours = 0;
        for (size_t i = 0; i < std::size(summit::kCloseUnusedChoices); ++i)
            if (summit::kCloseUnusedChoices[i] == summit::CloseUnusedHours(preferences.closeUnusedHours))
                hours = static_cast<int>(i);
        choice(QStringLiteral("Close tabs not used for:"),
            { QStringLiteral("Never"), QStringLiteral("8 hours"), QStringLiteral("12 hours"), QStringLiteral("1 day"), QStringLiteral("7 days"), QStringLiteral("30 days") },
            hours, [](int index) {
                if (index >= 0 && static_cast<size_t>(index) < std::size(summit::kCloseUnusedChoices))
                    Browser::shared().profile().tabPreferences.closeUnusedHours = summit::kCloseUnusedChoices[index];
            });
        int small = 0;
        for (size_t i = 0; i < std::size(summit::kSmallWindowChoices); ++i)
            if (summit::kSmallWindowChoices[i] == summit::SmallWindowHours(Browser::shared().profile().smallWindowHours))
                small = static_cast<int>(i);
        choice(QStringLiteral("Close small windows not used for:"),
            { QStringLiteral("Never"), QStringLiteral("6 hours"), QStringLiteral("12 hours"), QStringLiteral("1 day") }, small, [](int index) {
                if (index >= 0 && static_cast<size_t>(index) < std::size(summit::kSmallWindowChoices))
                    Browser::shared().profile().smallWindowHours = summit::kSmallWindowChoices[index];
                Browser::shared().scheduleSmallWindows();
            });
        choice(QStringLiteral("When closing a pinned tab:"),
            { QStringLiteral("Unload and go back to its page"), QStringLiteral("Unload only"), QStringLiteral("Close") },
            static_cast<int>(summit::ParsePinnedClose(preferences.pinnedClose)), [](int index) {
                static constexpr summit::PinnedClose choices[] = { summit::PinnedClose::Reset, summit::PinnedClose::Unload, summit::PinnedClose::Close };
                if (index >= 0 && static_cast<size_t>(index) < std::size(choices))
                    Browser::shared().profile().tabPreferences.pinnedClose = summit::PinnedCloseName(choices[index]);
            });
        choice(QStringLiteral("Go to the tab that already shows a link:"),
            { QStringLiteral("Off"), QStringLiteral("In this window"), QStringLiteral("In all windows") },
            static_cast<int>(summit::ParseSwitchToOpen(preferences.switchToOpen)), [](int index) {
                static constexpr summit::SwitchToOpen choices[] = { summit::SwitchToOpen::Off, summit::SwitchToOpen::Window, summit::SwitchToOpen::Everywhere };
                if (index >= 0 && static_cast<size_t>(index) < std::size(choices))
                    Browser::shared().profile().tabPreferences.switchToOpen = summit::SwitchToOpenName(choices[index]);
            });
        toggle(QStringLiteral("Show a card with the page when pointing at a tab"), preferences.hoverCards,
            [](bool on) { Browser::shared().profile().tabPreferences.hoverCards = on; });
        toggle(QStringLiteral("Show cards of the tabs while Ctrl+Tab is held"), preferences.switcherCards,
            [](bool on) { Browser::shared().profile().tabPreferences.switcherCards = on; });
        toggle(QStringLiteral("Show unread counts on pinned tabs"), preferences.unreadBadges,
            [](bool on) { Browser::shared().profile().tabPreferences.unreadBadges = on; });
        choice(QStringLiteral("Preview links with:"), { QStringLiteral("Shift+click"), QStringLiteral("Alt+click"), QStringLiteral("Off") },
            static_cast<int>(summit::ParsePreviewClick(preferences.linkPreviewClick)), [](int index) {
                static constexpr summit::PreviewClick choices[] = { summit::PreviewClick::Shift, summit::PreviewClick::Alt, summit::PreviewClick::Off };
                if (index >= 0 && static_cast<size_t>(index) < std::size(choices))
                    Browser::shared().profile().tabPreferences.linkPreviewClick = summit::PreviewClickName(choices[index]);
            });
        tabsLayout->addWidget(tabs);
    }
    tabsLayout->addWidget(summit::kde::linksGroup(dialog));
    layout->addWidget(summit::kde::closingGroup(dialog));
    layout->addWidget(summit::kde::downloadsGroup(dialog));
    layout->addWidget(summit::kde::profilesGroup(dialog));
    auto* browsing = new QGroupBox(QStringLiteral("Search"), dialog);
    auto* browsingForm = new QFormLayout(browsing);
    auto* ownEngines = summit::kde::addSearchEngineRows(dialog, browsingForm);
    auto* bangs = new QCheckBox(QStringLiteral("Go straight to sites with !bangs, such as !w or !gh"), browsing);
    bangs->setChecked(profile.bangs);
    bangs->setToolTip(QStringLiteral("Kagi's list of bangs comes with Summit: no search engine sees them."));
    auto* bangsAI = new QCheckBox(QStringLiteral("Include AI answer services, such as !chatgpt"), browsing);
    bangsAI->setChecked(profile.bangsAI);
    bangsAI->setEnabled(profile.bangs);
    QObject::connect(bangs, &QCheckBox::toggled, dialog, [bangsAI](bool on) {
        auto& profile = Browser::shared().profile();
        profile.bangs = on;
        bangsAI->setEnabled(on);
        profile.ApplySearchSettings();
        Browser::shared().saveSoon();
    });
    QObject::connect(bangsAI, &QCheckBox::toggled, dialog, [](bool on) {
        auto& profile = Browser::shared().profile();
        profile.bangsAI = on;
        profile.ApplySearchSettings();
        Browser::shared().saveSoon();
    });
    browsingForm->addRow(QString(), bangs);
    browsingForm->addRow(QString(), bangsAI);
    browsingLayout->addWidget(browsing);
    browsingLayout->addWidget(ownEngines);
    auto* reading = new QGroupBox(QStringLiteral("Pages"), dialog);
    auto* readingForm = new QFormLayout(reading);
    auto* spelling = new QCheckBox(QStringLiteral("Check spelling while typing"), reading);
    spelling->setChecked(profile.spellChecking);
    QObject::connect(spelling, &QCheckBox::toggled, dialog, [](bool on) {
        Browser::shared().profile().spellChecking = on;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    readingForm->addRow(spelling);
    summit::kde::addSpellingLanguageRow(readingForm, spelling);
    // Freezing hidden tabs (#617), as air/OS's Preferences › Browsing › Memory.
    auto* freeze = new QCheckBox(QStringLiteral("Freeze tabs left in the background for 5 minutes"), reading);
    freeze->setToolTip(QStringLiteral("A frozen tab's scripts pause until you select it; tabs with sound or calls stay awake."));
    freeze->setChecked(profile.freezeHiddenTabs);
    QObject::connect(freeze, &QCheckBox::toggled, dialog, [](bool on) {
        Browser::shared().profile().freezeHiddenTabs = on;
        Browser::shared().updateFreezing();
        Browser::shared().saveSoon();
    });
    readingForm->addRow(freeze);
    summit::kde::addPageToolRows(reading, readingForm);
    browsingLayout->addWidget(reading);
    browsingLayout->addWidget(summit::kde::mouseGroup(dialog));
    browsingLayout->addWidget(summit::kde::translationGroup(dialog));
    browsingLayout->addWidget(summit::kde::sinceLastVisitGroup(dialog));
    browsingLayout->addWidget(summit::kde::watchedPagesGroup(dialog));
    browsingLayout->addWidget(summit::kde::energyGroup(dialog));
    browsingLayout->addWidget(summit::kde::webAppsGroup(dialog));
    auto* appearance = new QGroupBox(QStringLiteral("Window"), dialog);
    auto* appearanceForm = new QFormLayout(appearance);
    auto* vertical = new QCheckBox(QStringLiteral("Show vertical tabs in a sidebar"), appearance);
    vertical->setChecked(profile.verticalTabs);
    QObject::connect(vertical, &QCheckBox::toggled, dialog, [](bool on) { Browser::shared().setVerticalTabs(on); });
    appearanceForm->addRow(vertical);
    auto* side = new QComboBox(appearance);
    side->addItems({ QStringLiteral("Left"), QStringLiteral("Right") });
    side->setCurrentIndex(Browser::shared().sidebarOnRight());
    side->setEnabled(profile.verticalTabs);
    QObject::connect(vertical, &QCheckBox::toggled, side, &QComboBox::setEnabled);
    QObject::connect(side, &QComboBox::currentIndexChanged, dialog, [](int index) { Browser::shared().setSidebarOnRight(index == 1); });
    appearanceForm->addRow(QStringLiteral("Side of the sidebar:"), side);
    auto* sideAddress = new QCheckBox(QStringLiteral("Show the address field in the sidebar"), appearance);
    sideAddress->setToolTip(QStringLiteral("With vertical tabs: Back, Forward, Reload and the address above the tabs.\n"
        "While the sidebar is collapsed they are in the toolbar."));
    sideAddress->setChecked(profile.addressInSidebar);
    sideAddress->setEnabled(profile.verticalTabs);
    QObject::connect(vertical, &QCheckBox::toggled, sideAddress, &QCheckBox::setEnabled);
    QObject::connect(sideAddress, &QCheckBox::toggled, dialog, [](bool on) { Browser::shared().setAddressInSidebar(on); });
    appearanceForm->addRow(sideAddress);
    // As air/OS's Preferences (also View › Bookmarks Bar, Ctrl+Shift+B).
    auto* bar = new QCheckBox(QStringLiteral("Show the bookmarks bar under the toolbar"), appearance);
    bar->setChecked(Browser::shared().bookmarksBarShown());
    QObject::connect(bar, &QCheckBox::toggled, dialog, [](bool on) { Browser::shared().setBookmarksBarShown(on); });
    appearanceForm->addRow(bar);
    // Website colours (#643), as air/OS's Preferences › Appearance: off by default.
    auto* websiteColors = new QCheckBox(QStringLiteral("Use website colors for the toolbar and the selected tab"), appearance);
    websiteColors->setToolTip(QStringLiteral("The page's theme color, else its background. Not in private windows."));
    websiteColors->setChecked(profile.useWebsiteColors);
    QObject::connect(websiteColors, &QCheckBox::toggled, dialog, [](bool on) {
        Browser::shared().profile().useWebsiteColors = on;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    appearanceForm->addRow(websiteColors);
    summit::kde::addLookRows(appearance, appearanceForm);
    lookLayout->addWidget(appearance);
    auto* reader = new QGroupBox(QStringLiteral("Reader appearance"), dialog);
    auto* readerForm = new QFormLayout(reader);
    for (const auto& part : summit::desktop::ReaderParts()) {
        auto* box = new QComboBox(reader);
        for (const auto& [id, label] : part.choices)
            box->addItem(QString::fromStdString(label), QString::fromStdString(id));
        box->setCurrentIndex(box->findData(QString::fromStdString(Browser::shared().readerChoice(part.id))));
        QObject::connect(box, &QComboBox::currentIndexChanged, dialog, [box, id = part.id](int) {
            Browser::shared().setReaderChoice(id, box->currentData().toString().toStdString());
        });
        readerForm->addRow(QLatin1String(part.label) + QLatin1Char(':'), box);
    }
    lookLayout->addWidget(reader);
    // Accessibility (as air/OS's Preferences › Browsing; also View › Accessibility).
    auto* accessibility = new QGroupBox(QStringLiteral("Accessibility"), dialog);
    auto* accessibilityForm = new QFormLayout(accessibility);
    using Aid = summit::desktop::Browser::Aid;
    for (const auto& [title, aid] : { std::pair { "Move through pages with a text cursor (caret browsing, F7)", Aid::CaretBrowsing },
             std::pair { "Ask sites to reduce motion and animation", Aid::ReduceMotion },
             std::pair { "Ask sites for more contrast", Aid::IncreaseContrast },
             std::pair { "Override the colors pages choose (light text on black)", Aid::OverrideColors },
             std::pair { "Zoom text only", Aid::ZoomTextOnly } }) {
        auto* box = new QCheckBox(QString::fromUtf8(title), accessibility);
        box->setChecked(Browser::shared().aid(aid));
        const Aid which = aid;
        QObject::connect(box, &QCheckBox::toggled, dialog, [which](bool on) { Browser::shared().setAid(which, on); });
        accessibilityForm->addRow(box);
    }
    static constexpr int kMinimumFontSizes[] = { 0, 9, 10, 11, 12, 14, 16, 18, 20, 24 };
    auto* fontSize = new QComboBox(accessibility);
    for (int size : kMinimumFontSizes) {
        fontSize->addItem(size ? QStringLiteral("%1 pixels").arg(size) : QStringLiteral("None"), size);
        if (size == profile.minimumFontSize)
            fontSize->setCurrentIndex(fontSize->count() - 1);
    }
    QObject::connect(fontSize, &QComboBox::currentIndexChanged, dialog, [fontSize](int) {
        Browser::shared().setMinimumFontSize(fontSize->currentData().toInt());
    });
    accessibilityForm->addRow(QStringLiteral("Smallest text size:"), fontSize);
    lookLayout->addWidget(accessibility);

    auto* privacy = new QGroupBox(QStringLiteral("Privacy"), dialog);
    auto* privacyForm = new QFormLayout(privacy);
    auto* crossSite = new QCheckBox(QStringLiteral("Prevent cross-site tracking"), privacy);
    crossSite->setToolTip(QStringLiteral("Sites' embedded third parties keep no cookies unless you allow them. Always on in private windows."));
    crossSite->setChecked(profile.preventCrossSiteTracking);
    QObject::connect(crossSite, &QCheckBox::toggled, dialog, [](bool on) {
        Browser::shared().profile().preventCrossSiteTracking = on;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    privacyForm->addRow(crossSite);
    // Hardened mode (#456, #517). Explicit choices in the shield take priority.
    auto* hardened = new QComboBox(privacy);
    hardened->addItems({ QStringLiteral("Only sites I choose"), QStringLiteral("Unfamiliar sites"), QStringLiteral("Every site") });
    hardened->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    hardened->setToolTip(QStringLiteral("Bookmark a site or visit on two days to make it familiar. "
        "Private windows treat all sites as unfamiliar. Some scripts and fonts may stop working."));
    hardened->setCurrentIndex(profile.hardenedEverywhere ? 2 : profile.hardenUnfamiliar ? 1 : 0);
    QObject::connect(hardened, &QComboBox::currentIndexChanged, dialog, [](int mode) {
        Browser::shared().profile().hardenedEverywhere = mode == 2;
        Browser::shared().profile().hardenUnfamiliar = mode == 1;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    privacyForm->addRow(QStringLiteral("Hardened mode:"), hardened);
    auto* agent = new QComboBox(privacy);
    for (auto& preset : summit::UserAgentPresets()) {
        agent->addItem(QString::fromUtf8(preset.name));
        if (profile.userAgent == preset.id)
            agent->setCurrentIndex(agent->count() - 1);
    }
    QObject::connect(agent, &QComboBox::currentIndexChanged, dialog, [](int index) {
        auto& presets = summit::UserAgentPresets();
        if (index < 0 || static_cast<size_t>(index) >= presets.size())
            return;
        Browser::shared().profile().userAgent = presets[index].id;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    privacyForm->addRow(QStringLiteral("Identify as:"), agent);
    privacyLayout->addWidget(privacy);
    privacyLayout->addWidget(protectionPreferences(privacyPage));
    autofillLayout->addWidget(summit::kde::passwordsGroup(dialog));
    autofillLayout->addWidget(summit::kde::autoFillGroup(dialog));
    privacyLayout->addWidget(summit::kde::torGroup(privacyPage));
    privacyLayout->addWidget(summit::kde::ownConnectionsGroup(privacyPage));
    pages->add("sites", QStringLiteral("Site Permissions"), "preferences-web-browser-cookies", sitePermissionsPage(pages));
    // Containers (#634, #635, ContainerPreferences.cpp).
    pages->addScrolled("containers", QStringLiteral("Containers"), "view-group")->addWidget(containersPage(pages), 1);
    pages->addScrolled("network", QStringLiteral("Network"), "preferences-system-network")->addWidget(networkPage(pages));
    pages->add("sync", QStringLiteral("Sync"), "folder-sync", syncPage(pages));
    // Keyboard shortcuts (#642, Shortcuts.cpp).
    pages->add("shortcuts", QStringLiteral("Shortcuts"), "preferences-desktop-keyboard", shortcutsPage(pages));
    auto* developerLayout = pages->addScrolled("developer", QStringLiteral("Developer"), "applications-development");
    auto* developer = new QGroupBox(QStringLiteral("Developer"), dialog);
    auto* developerForm = new QFormLayout(developer);
    developerForm->addRow(developerModeBox(developer));
    developerForm->addRow(summit::kde::automationBox(developer));
    developerLayout->addWidget(developer);
    developerLayout->addWidget(summit::kde::mcpGroup(dialog));
    auto* experimental = pages->addScrolled("experimental", QStringLiteral("Experimental"), "applications-science");
    auto* minimap = new QCheckBox(QStringLiteral("Show a page minimap while scrolling"), dialog);
    minimap->setChecked(Browser::shared().profile().pageMinimap);
    QObject::connect(minimap, &QCheckBox::toggled, dialog, [](bool on) {
        Browser::shared().profile().pageMinimap = on;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    experimental->addWidget(minimap);
    experimental->addStretch();
    for (auto* page : { layout, lookLayout, tabsLayout, browsingLayout, privacyLayout, autofillLayout, developerLayout })
        page->addStretch();
    // A section the address field's settings rows name (#631).
    const bool one = page.starts_with("setting:");
    if (!page.empty() && !one)
        pages->show(summit::desktop::preferencesPage(page));

    // Tab goes from the search field to what is under it: the settings found,
    // or the list of the pages and then the page. Said once the pages are
    // there: the list was made before the field.
    QWidget::setTabOrder(found, pages->list());
    // Notes have the row's whole width: Breeze's forms widen only the fields
    // that ask for it, and a narrow note was cut off.
    for (auto* label : pages->findChildren<QLabel*>())
        if (label->wordWrap()) {
            auto policy = label->sizePolicy();
            policy.setHorizontalPolicy(QSizePolicy::Expanding);
            label->setSizePolicy(policy);
        }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    dialogLayout->addWidget(buttons);
    // Wide enough for the pages that scroll only up and down, where the screen is.
    for (auto* page : { layout, lookLayout, tabsLayout, browsingLayout, privacyLayout, autofillLayout, developerLayout }) {
        auto* scroll = qobject_cast<QScrollArea*>(page->parentWidget()->parentWidget()->parentWidget());
        scroll->setMinimumWidth(std::min(scroll->widget()->minimumSizeHint().width() + scroll->verticalScrollBar()->sizeHint().width(),
            dialog->screen()->availableGeometry().width() - 280));
    }
    // None looks like the one that Return presses (SettingsDialog).
    for (auto* button : dialog->findChildren<QPushButton*>())
        button->setAutoDefault(false);
    // Room for most pages without scrolling, as far as the screen has it.
    const QSize screen = dialog->screen()->availableGeometry().size();
    dialog->resize(dialog->sizeHint().expandedTo(QSize(880, 640)).boundedTo(screen - QSize(40, 80)));
    dialog->show();
    if (one)
        showSetting(pages, page.substr(8));
}

} // namespace summit::kde

namespace {

// The Web Inspector's window (Browser::inspectorWindow): the engine's view for
// it in a window of its own, titled by the inspector ("Web Inspector — the
// page's address"). Closing the window closes the inspector.
class InspectorWindow final : public QWidget {
public:
    static constexpr const char* kKey = "summit-inspector-window";

    explicit InspectorWindow(WPEView* view)
        : m_view(view)
    {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(QStringLiteral("Web Inspector"));
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* widget = new summit::kde::WebViewWidget(view, this);
        layout->addWidget(widget);
        setFocusProxy(widget);
        resize(1100, 720);
        g_object_set_data(G_OBJECT(view), kKey, this);
    }

    static void event(WPEView* view, unsigned event)
    {
        auto* window = static_cast<InspectorWindow*>(g_object_get_data(G_OBJECT(view), kKey));
        if (event == 1) {
            // The engine closed the inspector.
            if (window) {
                g_object_set_data(G_OBJECT(view), kKey, nullptr);
                window->close();
            }
            return;
        }
        if (!window)
            window = new InspectorWindow(view);
        window->show();
        window->raise();
        window->activateWindow();
        window->setFocus();
    }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        // The engine closes the inspector (its event 1 then finds no window).
        if (g_object_get_data(G_OBJECT(m_view), kKey) == this) {
            g_object_set_data(G_OBJECT(m_view), kKey, nullptr);
            wpe_view_closed(m_view);
        }
        QWidget::closeEvent(event);
    }

private:
    WPEView* m_view; // the widget keeps a reference
};

// The sandbox cannot be made (#988): what is wrong, before anything of the engine starts. Whether to try again.
bool showSandboxProblem(const summit::desktop::SandboxProblem& problem)
{
    QMessageBox box(QMessageBox::Critical, QStringLiteral("Summit"), QString::fromUtf8(summit::desktop::kSandboxProblemTitle) + QStringLiteral("."), QMessageBox::NoButton);
    box.setInformativeText(QStringLiteral("%1\n\n%2\n\n%3").arg(QString::fromUtf8(summit::desktop::kSandboxProblemText), QString::fromStdString(problem.advice), QString::fromStdString(problem.reason)));
    box.setTextFormat(Qt::PlainText);
    box.setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    auto* quit = box.addButton(QStringLiteral("Quit"), QMessageBox::RejectRole);
    auto* copy = box.addButton(QStringLiteral("Copy Details"), QMessageBox::ActionRole);
    auto* again = box.addButton(QStringLiteral("Try Again"), QMessageBox::AcceptRole);
    // Copying does not close the message.
    copy->disconnect();
    QObject::connect(copy, &QPushButton::clicked, &box, [&] {
        QGuiApplication::clipboard()->setText(QString::fromStdString(problem.details()));
        copy->setText(QStringLiteral("Copied"));
    });
    box.setDefaultButton(again);
    box.setEscapeButton(quit);
    box.exec();
    return box.clickedButton() == again;
}

} // namespace

int main(int argc, char** argv)
{
    argv = summit::desktop::TakeCommandLine(argc, argv);
    // The process that looks for video decoders (VideoCodecs.h).
    if (argc > 1 && !strcmp(argv[1], "--video-codecs"))
        return summit::desktop::PrintVideoCodecs();
    // The MCP profile tool's helper for Summit's own process (Profiler.h).
    if (argc > 1 && !strcmp(argv[1], "--mcp-profile"))
        return summit::desktop::profiler::HelperMain(argc, argv);
    // A crash of NVIDIA's driver while Qt starts (#755).
    summit::desktop::GuardStart(argc, argv);
    summit::desktop::AllowManyFiles();
    // Everything Summit and its engine's processes make (the profile,
    // cookies, caches, downloads) is the user's alone (#431).
    umask(0077);
    summit::desktop::GateSandboxSwitches(argc, argv);
    summit::desktop::UpdateAppImageDesktopFile();
    // --profile=ID (#157): that profile's folders and D-Bus name.
    summit::desktop::TakeProfileArgument(argc, argv);
    summit::desktop::TakeAutomationArgument(argc, argv);
    // --safe-mode (#628): this start only, when it opens the windows.
    summit::desktop::TakeSafeModeArgument(argc, argv);
    // --no-first-run (#647).
    summit::desktop::TakeFirstRunArgument(argc, argv);
    // --new-window and --private-window (the desktop entry's actions).
    bool newWindowAsked = false, privateWindowAsked = false;
    // --app=ID (an installed web app's launcher, #75).
    std::string webApp;
    // --private-url=ADDRESS: a link rule of another profile (#715); and the
    // addresses beside --private-window.
    const auto privateURLs = summit::desktop::TakePrivateURLArguments(argc, argv);
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        if (!strncmp(argv[i], "--app=", 6))
            webApp = argv[i] + 6;
        else if (!strcmp(argv[i], "--app") && i + 1 < argc)
            webApp = argv[++i];
        else if (!strcmp(argv[i], "--new-window"))
            newWindowAsked = true;
        else if (!strcmp(argv[i], "--private-window"))
            privateWindowAsked = true;
        else
            argv[kept++] = argv[i];
    }
    argv[kept] = nullptr;
    argc = kept;

    // Launched again: the running Summit opens the window (or the
    // addresses), and this process ends. The actions are the running one's.
    // Under WebDriver: a browser of its own, never the running one's.
    auto* application = g_application_new(summit::desktop::ApplicationID().c_str(),
        static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN | (summit::desktop::AutomationRequested() ? G_APPLICATION_NON_UNIQUE : 0)));
    for (const char* name : { "new-window", "new-private-window" }) {
        auto* action = g_simple_action_new(name, nullptr);
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, gpointer) {
            if (!Browser::started())
                return; // (the sandbox's message is open)
            const bool isPrivate = !strcmp(g_action_get_name(G_ACTION(action)), "new-private-window");
            if (Browser::leaveToNextStart({ isPrivate ? "--private-window" : "--new-window" }))
                return;
            if (!isPrivate)
                Browser::shared().openWaitingSession(); // (#978)
            newWindow(isPrivate);
        }), nullptr);
        g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(action));
        g_object_unref(action);
    }
    {
        auto* action = g_simple_action_new("open-app", G_VARIANT_TYPE_STRING);
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant* parameter, gpointer) {
            if (!Browser::started())
                return;
            const std::string id = g_variant_get_string(parameter, nullptr);
            if (!Browser::leaveToNextStart({ "--app=" + id }))
                openWebApp(id);
        }), nullptr);
        g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(action));
        g_object_unref(action);
        action = g_simple_action_new("open-private", G_VARIANT_TYPE_STRING_ARRAY);
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant* parameter, gpointer) {
            if (!Browser::started())
                return;
            const auto urls = summit::desktop::Strings(parameter);
            std::vector<std::string> arguments;
            for (const auto& url : urls)
                arguments.push_back("--private-url=" + url);
            if (!Browser::leaveToNextStart(arguments))
                Browser::shared().openInPrivateWindow(urls);
        }), nullptr);
        g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(action));
        g_object_unref(action);
    }
    GError* error = nullptr;
    bool unique = g_application_register(application, nullptr, &error);
    if (!unique) {
        g_warning("Summit: no D-Bus session (%s): each launch is its own browser", error ? summit::log::Plain(error->message) : "?");
        g_clear_error(&error);
    } else if (g_application_get_is_remote(application)) {
        int status = 0;
        if (!webApp.empty()) {
            g_action_group_activate_action(G_ACTION_GROUP(application), "open-app", g_variant_new_string(webApp.c_str()));
            g_dbus_connection_flush_sync(g_application_get_dbus_connection(application), nullptr, nullptr);
        } else if (!privateURLs.empty()) {
            g_action_group_activate_action(G_ACTION_GROUP(application), "open-private", summit::desktop::StringsVariant(privateURLs));
            g_dbus_connection_flush_sync(g_application_get_dbus_connection(application), nullptr, nullptr);
        } else if (privateWindowAsked || newWindowAsked) {
            g_action_group_activate_action(G_ACTION_GROUP(application), privateWindowAsked ? "new-private-window" : "new-window", nullptr);
            g_dbus_connection_flush_sync(g_application_get_dbus_connection(application), nullptr, nullptr);
        } else
            status = g_application_run(application, argc, argv);
        g_object_unref(application);
        return status;
    }

    // Its answer is there when Qt is.
    summit::desktop::BeginSandboxCheck();

    // The engine's frames reach Qt's OpenGL as EGL images: Qt on X11 must
    // use EGL as Wayland does (its xcb default is GLX), and every widget's
    // context shares with the one whose EGL display the engine uses.
    if (qEnvironmentVariableIsEmpty("QT_XCB_GL_INTEGRATION"))
        qputenv("QT_XCB_GL_INTEGRATION", "xcb_egl");
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Summit"));
    // The engine's notifications (D-Bus) name Summit, not the program.
    g_set_application_name("Summit");
    QApplication::setApplicationDisplayName(QStringLiteral("Summit"));
    QApplication::setOrganizationDomain(QStringLiteral("airos.works"));
    QApplication::setApplicationVersion(QStringLiteral(SUMMIT_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("works.airos.Summit"));
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("works.airos.Summit")));
    summit::kde::nameFieldsByLabels();
    summit::kde::preparePageAccessibility();

    if (!summit::desktop::WaitForSandbox([](const auto& problem) { return !summit::desktop::AutomationRequested() && showSandboxProblem(problem); }))
        return 1;
    std::string startError = Browser::start(summit::kde::wpeDisplayQt());
    if (!startError.empty()) {
        QMessageBox::critical(nullptr, QStringLiteral("Summit"), QStringLiteral("Summit could not start: %1").arg(QString::fromStdString(startError)));
        return 1;
    }
    // Pages follow the desktop's light or dark colours, as the windows do.
    auto followColors = [] { Browser::shared().setDesktopDark(QGuiApplication::palette().color(QPalette::Window).lightness() < 128); };
    followColors();
    struct ColorWatch : QObject {
        std::function<void()> changed;
        bool eventFilter(QObject* object, QEvent* event) override
        {
            if (event->type() == QEvent::ApplicationPaletteChange && object == qApp)
                changed();
            return false;
        }
    };
    auto* colors = new ColorWatch;
    colors->changed = followColors;
    app.installEventFilter(colors);
    summit::kde::keepControlsFromWheel();
    // Picture in Picture's window.
    Browser::shared().pictureInPicture().viewFactory = summit::kde::CreatePictureInPictureWindow;
    Browser::shared().fontFamilies = summit::kde::FontFamilies;
    Browser::shared().preferencesOpener = [](const std::string& page) { summit::kde::showPreferences(activeWindow(), page); };
    // Safe Mode's Restore Last Session (#628).
    Browser::shared().sessionWindowOpener = [](const summit::WindowSession& saved) { openSessionWindow(saved); };
    Browser::shared().inspectorWindow = InspectorWindow::event;
    Browser::shared().preferencesName = "Settings › Configure Summit";
    // Extensions' windows.create.
    Browser::shared().canKeepAbove = QGuiApplication::platformName() == QLatin1String("xcb");
    Browser::shared().quitTakesTime = [] {
        for (auto* widget : QApplication::topLevelWidgets())
            widget->hide();
    };
    Browser::shared().windowFactory = [](bool isPrivate) -> summit::desktop::Window* {
        auto* window = new BrowserWindow(isPrivate);
        if (Browser::shared().openingOrdinary())
            Browser::shared().takeLastFrame(window->window());
        if (auto* over = Browser::shared().openingOver())
            BrowserWindow::stayOver(window, static_cast<BrowserWindow*>(over->delegate()));
        window->show();
        return &window->window();
    };
    // Private windows with Tor (#556): the onion page's "Open in a Tor Window", the MCP server.
    Browser::shared().torWindowFactory = []() -> summit::desktop::Window* {
        auto* window = new BrowserWindow(true, true);
        window->show();
        return &window->window();
    };
    Browser::shared().openWebAppWindow = [](const std::string& id) { openWebApp(id); };
    // Input anywhere in Summit: private windows lock after minutes without
    // any (#430).
    struct InputWatch : QObject {
        bool eventFilter(QObject* object, QEvent* event) override
        {
            switch (event->type()) {
            case QEvent::KeyPress:
            case QEvent::MouseButtonPress:
            case QEvent::MouseMove:
            case QEvent::Wheel:
            case QEvent::TouchBegin:
                Browser::shared().noteInput();
                break;
            default:
                break;
            }
            return QObject::eventFilter(object, event);
        }
    };
    app.installEventFilter(new InputWatch);
    // Lock Private Windows (#430): while they are hidden, this asks to show
    // them again or close them.
    Browser::shared().privateLockShown = [](bool shown) {
        static QPointer<QMessageBox> sBox;
        if (!shown) {
            if (sBox)
                sBox->deleteLater();
            sBox = nullptr;
            return;
        }
        if (sBox)
            return;
        // Where the fingerprint reader knows a finger, only a finger unlocks
        // (air/OS's): the box waits for one, and Try Again asks again.
        const bool finger = Browser::shared().privateUnlockNeedsFinger();
        const QString text = finger ? QStringLiteral("Touch the fingerprint reader to show them again; closing them ends their sessions.")
                                    : QStringLiteral("Unlock shows them again; closing them ends their sessions.");
        auto* box = new QMessageBox(QMessageBox::Information, QStringLiteral("Private windows locked"),
            QStringLiteral("Private and Tor windows are locked."), QMessageBox::NoButton);
        box->setInformativeText(text);
        if (finger)
            box->setIconPixmap(QIcon::fromTheme(QStringLiteral("fingerprint"), QIcon::fromTheme(QStringLiteral("auth-fingerprint-symbolic"))).pixmap(48, 48));
        auto* close = box->addButton(QStringLiteral("Close Them"), QMessageBox::DestructiveRole);
        auto* unlock = box->addButton(finger ? QStringLiteral("Try Again") : QStringLiteral("Unlock"), QMessageBox::AcceptRole);
        box->setDefaultButton(unlock);
        box->setEscapeButton(unlock);
        box->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(box, &QMessageBox::buttonClicked, box, [box, close](QAbstractButton* button) {
            sBox = nullptr;
            auto& browser = Browser::shared();
            if (browser.privateWindowsLocked() && button != close && browser.privateUnlockNeedsFinger()) {
                // Try Again: the box and the reader once more.
                box->close();
                QMetaObject::invokeMethod(qApp, [] {
                    if (Browser::shared().privateWindowsLocked() && Browser::shared().privateLockShown)
                        Browser::shared().privateLockShown(true);
                }, Qt::QueuedConnection);
                return;
            }
            browser.unlockPrivateWindows(button == close);
            box->close();
        });
        sBox = box;
        box->show();
        if (finger) {
            QPointer<QMessageBox> guarded = box;
            Browser::shared().verifyPrivateUnlock([guarded, text](const std::string& status) {
                if (guarded)
                    guarded->setInformativeText(text + QStringLiteral("\n\n") + QString::fromStdString(status));
            });
        }
    };
    // downloads.getFileIcon: the icon theme's icon for the file's type, as PNG.
    Browser::shared().fileIcon = [](const std::string& path, int size) -> std::string {
        QMimeType type = QMimeDatabase().mimeTypeForFile(QString::fromStdString(path));
        QIcon icon = QIcon::fromTheme(type.iconName(), QIcon::fromTheme(type.genericIconName()));
        // Without an icon theme (or one without the type), Qt's own file icon,
        // as Chrome always answers with an icon.
        if (icon.isNull())
            icon = QApplication::style()->standardIcon(QStyle::SP_FileIcon);
        if (icon.isNull())
            return { };
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!icon.pixmap(size, size).save(&buffer, "PNG"))
            return { };
        return "data:image/png;base64," + png.toBase64().toStdString();
    };

    if (unique) {
        g_signal_connect(application, "activate", G_CALLBACK(+[](GApplication*, gpointer) {
            if (Browser::leaveToNextStart({ }))
                return;
            // As other browsers do: a new window; running without windows
            // (for notifications), the windows as a start opens them.
            if (gBackground || !activeWindow())
                openFirstWindows();
            else if (!Browser::shared().openWaitingSession()) // (#978: only an app's or private windows)
                newWindow(false);
        }), nullptr);
        g_signal_connect(application, "open", G_CALLBACK(+[](GApplication*, GFile** files, int count, const char*, gpointer) {
            std::vector<std::string> urls;
            for (int i = 0; i < count; ++i) {
                char* uri = g_file_get_uri(files[i]);
                urls.emplace_back(uri);
                g_free(uri);
            }
            if (!Browser::leaveToNextStart(urls))
                openUrls(urls);
        }), nullptr);
    }

    // Addresses on the command line (Qt's own options are gone by now).
    std::vector<std::string> urls;
    const QStringList arguments = QApplication::arguments();
    for (int i = 1; i < arguments.size(); ++i) {
        if (arguments[i].startsWith(QLatin1Char('-')))
            continue;
        QUrl url = QUrl::fromUserInput(arguments[i], QDir::currentPath(), QUrl::AssumeLocalFile);
        if (url.isValid())
            urls.push_back(url.toString(QUrl::FullyEncoded).toStdString());
    }
    if (Browser::shared().automation()) {
        // WebDriver's sessions open the windows (as air/OS's); Summit runs
        // on without any until the driver ends it.
        QApplication::setQuitOnLastWindowClosed(false);
    } else if (!webApp.empty())
        openWebApp(webApp); // started for a web app: only its window
    else if (!privateURLs.empty())
        Browser::shared().openInPrivateWindow(privateURLs);
    else if (privateWindowAsked)
        newWindow(true);
    else if (newWindowAsked) {
        Browser::shared().openLastSessionFirst();
        safeModeNotice(newWindow(false));
    } else if (urls.empty())
        Browser::shared().extensions().openAtStartup([](const std::string& url) {
            if (url.empty()) openFirstWindows();
            else if (!Browser::shared().openLastSessionWith(url)) newWindow(false, url);
        });
    if (!urls.empty())
        openUrls(urls);

    QObject::connect(&app, &QCoreApplication::aboutToQuit, [] { Browser::shared().quit(); });
    // The last window's close quits, unless Summit runs on for notifications.
    QApplication::setQuitOnLastWindowClosed(false);
    Browser::shared().windowCreated = [] { leaveBackground(); };
    QObject::connect(&app, &QGuiApplication::lastWindowClosed, [] {
        if (Browser::shared().automation())
            return;
        if (!Browser::shared().quitting() && Browser::shared().keepRunningForNotifications()) {
            enterBackground();
            return;
        }
        QApplication::quit();
    });
    // Logging out (SIGTERM) or Ctrl+C quits as File › Quit does: the session
    // is saved and what Preferences say to clear when Summit quits is
    // cleared. (Qt's event loop here is GLib's.)
    for (int signal : { SIGTERM, SIGINT, SIGHUP }) {
        g_unix_signal_add(signal, [](gpointer) -> gboolean {
            Browser::shared().quit();
            QApplication::closeAllWindows();
            QApplication::quit();
            return G_SOURCE_CONTINUE;
        }, nullptr);
    }
    // In a GNOME session, which closes the display before that signal comes (#842). Plasma asks the windows.
    FollowSessionEnd([] {
        Browser::shared().quit(); // the first-start assistant lets go then
        QApplication::closeAllWindows();
        QApplication::quit();
    });
    int status = app.exec();
    g_object_unref(application);
    QGuiApplication::sync(); // the windows go now, not at the end
    summit::desktop::RecentFiles::Finish();
    Browser::startNext();
    return status;
}

