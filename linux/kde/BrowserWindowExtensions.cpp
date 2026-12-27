// Summit for KDE: extensions in a browser window (linux/common/Extensions.h):
// the actions' buttons in the toolbar and their popups, adding an extension
// (from a file or a store page), and the list of extensions.
#include "BrowserWindow.h"
#include "PrivateDialogs.h"
#include "Announce.h"

#include "WebViewWidget.h"

#include <QDialog>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QGuiApplication>
#include <QLineEdit>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include "ConfirmLoss.h"
#include <QPainter>
#include <QPushButton>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>
#include <QStackedWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>
#include <memory>

using summit::desktop::Browser;
using summit::desktop::Extensions;

namespace summit::kde {

namespace {

constexpr const char* kExtension = "summitExtension";
constexpr const char* kChromeWebStore = "https://chromewebstore.google.com/category/extensions";
constexpr const char* kFirefoxAddons = "https://addons.mozilla.org/firefox/extensions/";

Browser& browser()
{
    return Browser::shared();
}

QString qt(const std::string& text)
{
    return QString::fromStdString(text);
}

// Menu texts take "&" as a mnemonic.
QString menuText(const std::string& text)
{
    return qt(text).replace(QLatin1Char('&'), QLatin1String("&&"));
}

QColor rgbaColor(uint32_t rgba, const QColor& fallback)
{
    if (!(rgba & 0xff))
        return fallback;
    return QColor(rgba >> 24, (rgba >> 16) & 0xff, (rgba >> 8) & 0xff, rgba & 0xff);
}

// An action's icon (unpremultiplied BGRA) with its badge, drawn at twice the
// size the toolbar shows it.
QIcon actionIcon(const Extensions::Action& action, const QWidget* widget)
{
    constexpr int size = 32;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    bool large = !action.icon32.empty();
    const auto& pixels = large ? action.icon32 : action.icon16;
    if (!pixels.empty()) {
        int side = large ? 32 : 16;
        QImage image(pixels.data(), side, side, side * 4, QImage::Format_ARGB32);
        painter.drawImage(QRect(0, 0, size, size), image);
    } else {
        // No icon: the name's first letter.
        QFont font = widget->font();
        font.setBold(true);
        font.setPixelSize(22);
        painter.setFont(font);
        painter.setPen(widget->palette().color(QPalette::ButtonText));
        painter.drawText(QRect(0, 0, size, size), Qt::AlignCenter, qt(action.name).left(1).toUpper());
    }
    if (!action.badge.empty()) {
        QFont font = widget->font();
        font.setBold(true);
        font.setPixelSize(13);
        painter.setFont(font);
        QString text = qt(action.badge);
        int width = std::min(size, QFontMetrics(font).horizontalAdvance(text) + 6);
        QRect box(size - width, size - 15, width, 15);
        painter.setPen(Qt::NoPen);
        painter.setBrush(rgbaColor(action.badgeBackground, QColor(0xd9, 0x30, 0x25)));
        painter.drawRoundedRect(box, 4, 4);
        painter.setPen(rgbaColor(action.badgeText, Qt::white));
        painter.drawText(box, Qt::AlignCenter, text);
    }
    painter.end();
    pixmap.setDevicePixelRatio(2);
    return QIcon(pixmap);
}

void addItems(QMenu* menu, const std::vector<Extensions::MenuItem>& items)
{
    for (auto& item : items) {
        if (item.separator) {
            menu->addSeparator();
            continue;
        }
        if (!item.items.empty()) {
            addItems(menu->addMenu(menuText(item.title)), item.items);
            continue;
        }
        auto* action = menu->addAction(menuText(item.title));
        action->setEnabled(item.enabled && item.token);
        action->setCheckable(item.checkable);
        action->setChecked(item.checked);
        uint64_t token = item.token;
        QObject::connect(action, &QAction::triggered, [token] { browser().extensions().performContextMenuItem(token); });
    }
}

constexpr const char* kSiteModes[] = { "click", "sites", "all" };

// "Site access" (#446) of the chosen extension, as air/OS's Extensions
// window shows it: when it may read and change sites, the sites it has (for
// a day or always), a site to add, and its user scripts.
void FillSiteAccess(QDialog* dialog, const std::string& identifier)
{
    auto* box = dialog->findChild<QGroupBox*>(QStringLiteral("siteAccess"));
    auto* mode = dialog->findChild<QComboBox*>(QStringLiteral("siteMode"));
    auto* note = dialog->findChild<QLabel*>(QStringLiteral("siteNote"));
    auto* sites = dialog->findChild<QListWidget*>(QStringLiteral("siteList"));
    auto* scripts = dialog->findChild<QCheckBox*>(QStringLiteral("siteUserScripts"));
    if (!box || !mode || !note || !sites || !scripts)
        return;
    auto& extensions = Browser::shared().extensions();
    const Extensions::Installed* extension = nullptr;
    for (auto& installed : extensions.installed()) {
        if (installed.identifier == identifier)
            extension = &installed;
    }
    const Extensions::SiteAccess* state = extension && extension->loaded ? extensions.siteAccess(identifier) : nullptr;
    const bool asks = state && !state->requested.empty();
    const auto chosen = state ? state->mode() : std::string();
    box->setEnabled(state != nullptr);
    for (auto* widget : box->findChildren<QWidget*>()) {
        if (widget != note && widget != scripts)
            widget->setEnabled(asks);
    }
    {
        QSignalBlocker blocker(mode);
        for (int i = 0; i < 3; ++i) {
            if (chosen == kSiteModes[i])
                mode->setCurrentIndex(i);
        }
    }
    sites->clear();
    const double now = static_cast<double>(std::time(nullptr)) * 1000;
    if (state) {
        for (auto& [origin, expires] : state->granted) {
            QString label = qt(origin);
            if (expires > 0) {
                double hours = std::max(0.0, (expires - now) / 3600000);
                label += hours < 1 ? QStringLiteral("  (less than an hour left)")
                                   : QStringLiteral("  (%1 hours left)").arg(static_cast<int>(std::ceil(hours)));
            }
            auto* item = new QListWidgetItem(label, sites);
            item->setData(Qt::UserRole, qt(origin));
        }
        // What it asked for later and got (#1055).
        for (const auto& permission : state->added) {
            auto* item = new QListWidgetItem(QStringLiteral("%1  (allowed when it asked)").arg(qt(Extensions::permissionText(permission))), sites);
            item->setData(Qt::UserRole + 1, qt(permission));
        }
        if (sites->count()) {
            sites->setEnabled(true);
            if (auto* remove = dialog->findChild<QPushButton*>(QStringLiteral("siteRemove")))
                remove->setEnabled(true);
        }
    }
    QString text = !state ? (extension && extension->loaded ? QStringLiteral("…") : QStringLiteral("It is not running."))
        : !state->error.empty() ? qt(state->error)
        : !asks ? (state->granted.empty() ? QStringLiteral("It asks for no sites.") : QStringLiteral("Only on the sites you allowed when it asked."))
        : chosen == "click" ? QStringLiteral("It gets a site when you click its button there, until you leave the site.")
        : chosen == "sites" ? QStringLiteral("Only on the sites listed. On others, click its button to let it in.")
        : QStringLiteral("On every site it asks for.");
    note->setText(text);
    scripts->setVisible(state && state->userScriptsRequested);
    scripts->setEnabled(state && state->userScriptsRequested);
    QSignalBlocker blocker(scripts);
    scripts->setChecked(state && std::find(state->permissions.begin(), state->permissions.end(), "userScripts") != state->permissions.end());
}

} // namespace

// As other browsers: an extension with one item shows it in the menu itself
// (Bitwarden's has a submenu of its own), one with more a submenu named after
// the extension.
void addExtensionMenus(QMenu* menu, const std::vector<Extensions::ExtensionMenu>& menus)
{
    for (auto& extension : menus) {
        if (extension.items.size() == 1)
            addItems(menu, extension.items);
        else if (!extension.items.empty())
            addItems(menu->addMenu(menuText(extension.name)), extension.items);
    }
}

void BrowserWindow::showNotice(const QString& text)
{
    m_notice->setTextFormat(Qt::PlainText);
    m_notice->setText(text);
    m_notice->show();
    announce(this, text);
    m_noticeTimer->start(6000);
}

void BrowserWindow::showUndoNotice(const QString& text, std::function<void()> undo)
{
    // Its Undo link: undo, or the window's undoClose (connected where m_notice
    // is made).
    m_noticeUndo = std::move(undo);
    m_notice->setTextFormat(Qt::RichText);
    m_notice->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    m_notice->setText(text.toHtmlEscaped() + QStringLiteral(" &nbsp;<a href=\"summit:undo\">Undo</a>"));
    m_notice->show();
    announce(this, text);
    m_noticeTimer->start(8000);
}

// ---------------------------------------------------------------- actions

void BrowserWindow::extensionActionsChanged()
{
    if (!m_actionBar || !m_model)
        return;
    for (auto* bar : { m_actionBar, m_tabActions, m_bookmarkActions })
        qDeleteAll(bar->findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly));
    auto* menu = m_actionMenuButton->menu();
    menu->clear();
    for (auto& action : browser().extensions().actions(*m_model)) {
        auto activate = [this, extension = action.extension] {
            if (!m_model) return;
            for (auto& current : browser().extensions().actions(*m_model))
                if (current.extension == extension) {
                    browser().extensions().activate(current, *m_model);
                    return;
                }
        };
        if (action.area == "menupanel" || (m_addressAside && action.area != "tabstrip" && action.area != "personaltoolbar")) {
            auto* item = menu->addAction(actionIcon(action, m_actionMenuButton), qt(action.title));
            item->setEnabled(action.enabled);
            item->setData(qt(action.extension));
            connect(item, &QAction::triggered, this, activate);
            continue;
        }
        auto* bar = m_actionBar;
        if (action.area == "tabstrip") bar = m_tabActions;
        else if (action.area == "personaltoolbar") bar = m_bookmarkActions;
        auto* button = new QToolButton(bar);
        button->setAutoRaise(true);
        button->setToolTip(qt(action.title));
        button->setAccessibleName(qt(action.title));
        button->setEnabled(action.enabled);
        button->setIconSize(m_toolbar->iconSize());
        button->setIcon(actionIcon(action, button));
        button->setProperty(kExtension, qt(action.extension));
        connect(button, &QToolButton::clicked, this, activate);
        bar->layout()->addWidget(button);
    }
    m_actionMenu->setVisible(!menu->isEmpty());
    const bool bars = !isFullScreen() && m_model->type() != "popup";
    m_tabActions->setVisible(bars && m_tabActions->layout()->count());
    m_bookmarkActions->setVisible(bars && m_bookmarkActions->layout()->count());
}

void BrowserWindow::showExtensionPopup(const Extensions::Popup& popup)
{
    // Its button may be in hidden bars (Compact Mode, a keyboard command).
    const auto serial = ++m_popupSerial;
    withChrome([this, serial, popup] {
        if (serial == m_popupSerial)
            openExtensionPopup(popup);
    });
}

void BrowserWindow::openExtensionPopup(const Extensions::Popup& popup)
{
    if (m_popup) {
        m_popupClosing = m_popup;
        m_popup->close();
    }
    auto* frame = new QFrame(this, Qt::Popup);
    frame->setAttribute(Qt::WA_DeleteOnClose);
    frame->setFrameShape(QFrame::StyledPanel);
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(1, 1, 1, 1);
    auto* view = new WebViewWidget(popup.view, frame);
    auto* notice = new QLabel(QString::fromUtf8(summit::kPreparingRules), frame);
    notice->setObjectName(QStringLiteral("rulesNotice"));
    notice->setAlignment(Qt::AlignCenter);
    notice->setVisible(browser().extensions().popupPreparingRules());
    layout->setSpacing(0);
    layout->addWidget(notice);
    layout->addWidget(view);
    auto* timer = new QTimer(frame);
    connect(timer, &QTimer::timeout, frame, [frame, notice] {
        bool preparing = browser().extensions().popupPreparingRules();
        if (preparing == !notice->isHidden())
            return;
        notice->setVisible(preparing);
        frame->resize(frame->width(), frame->height() + (preparing ? 1 : -1) * notice->sizeHint().height());
    });
    timer->start(500);
    frame->resize(362, 122 + (notice->isHidden() ? 0 : notice->sizeHint().height()));
    // Under the action's button, right edges aligned.
    QWidget* anchor = m_actionBar;
    for (auto* bar : { m_actionBar, m_tabActions, m_bookmarkActions })
        for (auto* button : bar->findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly))
            if (button->property(kExtension).toString() == qt(popup.extension)) anchor = button;
    for (auto* item : m_actionMenuButton->menu()->actions())
        if (item->data().toString() == qt(popup.extension)) anchor = m_actionMenuButton;
    QPoint corner = anchor->mapToGlobal(QPoint(anchor->width(), anchor->height()));
    // (Not past the window's left edge, from a button in the sidebar.)
    frame->move(std::max(mapToGlobal(QPoint()).x(), corner.x() - frame->width()), corner.y());
    frame->setProperty("summitPopupAnchor", corner);
    // Closed by a click elsewhere or Escape: the popup goes (Extensions then
    // asks this window to take it away, which it has done).
    connect(frame, &QObject::destroyed, this, [this, frame] {
        if (m_popupClosing == frame) {
            m_popupClosing = nullptr;
            return;
        }
        QTimer::singleShot(0, [] { browser().extensions().closePopup(); });
    });
    m_popup = frame;
    frame->show();
    view->setFocus();
}

void BrowserWindow::resizeExtensionPopup(const Extensions::Popup&, int width, int height)
{
    if (!m_popup)
        return;
    // The page gets this size: what the frame draws and keeps free comes on top.
    const QMargins frame = m_popup->contentsMargins() + m_popup->layout()->contentsMargins();
    if (auto* notice = m_popup->findChild<QLabel*>(QStringLiteral("rulesNotice")); notice && !notice->isHidden())
        height += notice->sizeHint().height();
    const QSize size = QSize(width, height).grownBy(frame);
    if (m_popup->size() == size)
        return;
    const QPoint corner = m_popup->property("summitPopupAnchor").toPoint();
    // Qt 6.4's Wayland backend sets the popup's position only when it is mapped.
    const bool remap = size.width() != m_popup->width()
        && QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
    if (remap)
        m_popup->hide();
    m_popup->setGeometry(QRect(QPoint(std::max(mapToGlobal(QPoint()).x(), corner.x() - size.width()), corner.y()), size));
    if (remap)
        m_popup->show();
}

void BrowserWindow::closeExtensionPopup(const Extensions::Popup&)
{
    ++m_popupSerial;
    if (!m_popup)
        return;
    m_popupClosing = m_popup;
    QWidget* popup = m_popup;
    m_popup = nullptr;
    popup->close();
}

// ---------------------------------------------------------------- adding and listing

void BrowserWindow::showExtensionApproval(const Extensions::Pending& pending)
{
    auto* box = new QMessageBox(QMessageBox::Question, QStringLiteral("Add Extension"),
        QStringLiteral("Add “%1”?").arg(qt(pending.name)), QMessageBox::NoButton, this);
    auto access = Extensions::describeAccess(pending);
    QString details;
    if (access.empty())
        details = QStringLiteral("It asks for no special access.");
    else {
        details = QStringLiteral("It can:");
        for (auto& line : access)
            details += QStringLiteral("\n• ") + qt(line);
    }
    box->setInformativeText(details);
    auto* add = box->addButton(QStringLiteral("Add Extension"), QMessageBox::AcceptRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(QMessageBox::Cancel);
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [box, add] { browser().extensions().approve(box->clickedButton() == add); });
    presentWindow();
    box->open();
}

std::function<void()> BrowserWindow::askExtensionAccess(const std::string& heading, const std::string& text, std::function<void(bool)> answer)
{
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Extension"));
    auto* layout = new QVBoxLayout(dialog);
    auto* title = new QLabel(qt(heading), dialog);
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    layout->addWidget(title);
    // A long list scrolls: the buttons stay on the screen.
    auto* list = new QLabel(qt(text));
    list->setTextFormat(Qt::PlainText);
    list->setWordWrap(true);
    list->setAlignment(Qt::AlignTop | Qt::AlignLeading);
    auto* scroll = new QScrollArea(dialog);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(list);
    scroll->setMinimumWidth(420);
    scroll->setMinimumHeight(std::min(300, list->heightForWidth(400) + 8));
    layout->addWidget(scroll, 1);
    auto* buttons = new QDialogButtonBox(dialog);
    auto* deny = buttons->addButton(QStringLiteral("Don't Allow"), QDialogButtonBox::RejectRole);
    auto* allow = buttons->addButton(QStringLiteral("Allow"), QDialogButtonBox::AcceptRole);
    allow->setAutoDefault(false);
    deny->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    auto shared = std::make_shared<std::function<void(bool)>>(std::move(answer));
    auto say = [shared](bool allowed) {
        if (auto once = std::exchange(*shared, { }))
            once(allowed);
    };
    connect(dialog, &QDialog::finished, dialog, [say](int result) { say(result == QDialog::Accepted); });
    // Without an answer (the window went away): no.
    connect(dialog, &QObject::destroyed, [say] { say(false); });
    presentWindow();
    dialog->open();
    return [held = QPointer<QDialog>(dialog)] {
        if (held)
            held->reject();
    };
}

void BrowserWindow::blockingNotice(const std::string& text, bool closable)
{
    if (text.empty()) {
        m_blockingBar->hide();
        return;
    }
    const bool changed = m_blockingBar->isHidden() || m_blockingNotice->text() != qt(text);
    m_blockingNotice->setText(qt(text));
    m_blockingClose->setVisible(closable);
    m_blockingBar->show();
    if (changed)
        announce(this, qt(text));
}

void BrowserWindow::extensionStatus(const std::string& status)
{
    // With the Extensions dialog open, it says it: the dialog is the active
    // window then, and covers the notice over the page.
    if (m_extensionsDialog) {
        if (auto* label = m_extensionsDialog->findChild<QLabel*>(QStringLiteral("extensionsStatus"))) {
            label->setText(qt(status));
            label->setVisible(!status.empty());
            return;
        }
    }
    // Else the window in use says it.
    if (!status.empty() && isActiveWindow())
        showNotice(qt(status));
}

void BrowserWindow::extensionsChanged()
{
    const auto& installed = browser().extensions().installed();
    if (m_optionsCard && std::none_of(installed.begin(), installed.end(), [this](const auto& item) {
        return item.identifier == m_optionsIdentifier && item.loaded;
    }))
        closeExtensionOptions();
    fillExtensionsList();
}

void BrowserWindow::showExtensions()
{
    if (m_extensionsDialog) {
        m_extensionsDialog->raise();
        m_extensionsDialog->activateWindow();
        return;
    }
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Extensions"));
    dialog->resize(540, 460);
    auto* outer = new QVBoxLayout(dialog);
    auto* stack = new QStackedWidget(dialog);
    stack->setObjectName(QStringLiteral("extensionsStack"));
    outer->addWidget(stack);
    auto* listPage = new QWidget(stack);
    stack->addWidget(listPage);
    auto* layout = new QVBoxLayout(listPage);
    // What adding, removing or updating an extension came to.
    auto* status = new QLabel(dialog);
    status->setObjectName(QStringLiteral("extensionsStatus"));
    status->setWordWrap(true);
    status->setFrameShape(QFrame::StyledPanel);
    status->setMargin(6);
    status->setText(qt(browser().extensions().status()));
    status->setVisible(!browser().extensions().status().empty());
    layout->addWidget(status);
    m_extensionsList = new QListWidget(dialog);
    m_extensionsList->setAlternatingRowColors(true);
    // What is wrong with an extension can be a long line.
    m_extensionsList->setWordWrap(true);
    m_extensionsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_extensionsList->setResizeMode(QListView::Adjust);
    layout->addWidget(m_extensionsList, 1);
    auto* row = new QHBoxLayout;
    auto* add = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), QStringLiteral("Add from File…"), dialog);
    auto* remove = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-delete")), QStringLiteral("Remove"), dialog);
    remove->setEnabled(false);
    // On or off (as air/OS's list): off unloads it and keeps it installed.
    auto* turnedOn = new QCheckBox(QStringLiteral("Turned on"), dialog);
    turnedOn->setEnabled(false);
    // Whether the chosen extension runs in private windows.
    auto* inPrivate = new QCheckBox(QStringLiteral("Run in private windows"), dialog);
    inPrivate->setEnabled(false);
    // Whether new versions from its store install by themselves (as air/OS's);
    // one added from a file has no store.
    auto* autoUpdate = new QCheckBox(QStringLiteral("Update automatically"), dialog);
    autoUpdate->setToolTip(QStringLiteral("Install new versions from its store as they come out. Versions that ask for more access wait for you."));
    autoUpdate->setEnabled(false);
    // A newer version that asks for more access waits for Update (#481).
    auto* update = new QPushButton(QStringLiteral("Update"), dialog);
    update->setEnabled(false);
    // Updates from the Chrome Web Store and Firefox Add-ons: daily by themselves, or now.
    auto* check = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), QStringLiteral("Check for Updates"), dialog);
    row->addWidget(add);
    row->addWidget(remove);
    row->addWidget(update);
    row->addStretch(1);
    row->addWidget(check);
    layout->addLayout(row);
    auto* switches = new QHBoxLayout;
    switches->addWidget(turnedOn);
    switches->addWidget(inPrivate);
    switches->addWidget(autoUpdate);
    switches->addStretch(1);
    layout->addLayout(switches);

    auto* siteBox = new QGroupBox(QStringLiteral("Site Access"), dialog);
    siteBox->setObjectName(QStringLiteral("siteAccess"));
    auto* siteLayout = new QVBoxLayout(siteBox);
    auto* modeRow = new QHBoxLayout;
    modeRow->addWidget(new QLabel(QStringLiteral("Can read and change sites:"), siteBox));
    auto* mode = new QComboBox(siteBox);
    mode->setObjectName(QStringLiteral("siteMode"));
    mode->addItems({ QStringLiteral("When you click it"), QStringLiteral("On specific sites"), QStringLiteral("On all sites it asks for") });
    modeRow->addWidget(mode, 1);
    siteLayout->addLayout(modeRow);
    auto* note = new QLabel(siteBox);
    note->setObjectName(QStringLiteral("siteNote"));
    note->setWordWrap(true);
    siteLayout->addWidget(note);
    auto* sites = new QListWidget(siteBox);
    sites->setObjectName(QStringLiteral("siteList"));
    sites->setMaximumHeight(96);
    siteLayout->addWidget(sites);
    auto* addRow = new QHBoxLayout;
    auto* host = new QLineEdit(siteBox);
    host->setPlaceholderText(QStringLiteral("example.com"));
    auto* oneDay = new QCheckBox(QStringLiteral("For one day"), siteBox);
    auto* allow = new QPushButton(QStringLiteral("Allow"), siteBox);
    auto* removeSite = new QPushButton(QStringLiteral("Remove"), siteBox);
    removeSite->setObjectName(QStringLiteral("siteRemove"));
    removeSite->setToolTip(QStringLiteral("Takes the chosen site or permission back"));
    addRow->addWidget(host, 1);
    addRow->addWidget(oneDay);
    addRow->addWidget(allow);
    addRow->addWidget(removeSite);
    siteLayout->addLayout(addRow);
    // userScripts: off until the person turns it on, as in Chrome and Firefox.
    auto* scripts = new QCheckBox(QStringLiteral("Allow user scripts (scripts you add to it, on the sites it may change)"), siteBox);
    scripts->setObjectName(QStringLiteral("siteUserScripts"));
    siteLayout->addWidget(scripts);
    layout->addWidget(siteBox);
    auto* stores = new QLabel(QStringLiteral("Summit adds extensions from their store pages: open one and choose Add to Summit. "
                                             "<a href=\"%1\">Chrome Web Store</a> · <a href=\"%2\">Firefox Add-ons</a>")
                                  .arg(QLatin1String(kChromeWebStore), QLatin1String(kFirefoxAddons)),
        dialog);
    stores->setWordWrap(true);
    stores->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    layout->addWidget(stores);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    connect(stores, &QLabel::linkActivated, this, [this, dialog](const QString& link) {
        m_model->newTab(link.toStdString(), true);
        dialog->close();
    });
    connect(m_extensionsList, &QListWidget::currentItemChanged, remove, [remove, inPrivate, turnedOn, autoUpdate, update, dialog](QListWidgetItem* item) {
        bool chosen = item && !item->data(Qt::UserRole).toString().isEmpty();
        remove->setEnabled(chosen);
        turnedOn->setEnabled(chosen);
        {
            QSignalBlocker blocker(turnedOn);
            turnedOn->setChecked(chosen && item->data(Qt::UserRole + 4).toBool());
        }
        inPrivate->setEnabled(chosen && !item->data(Qt::UserRole + 3).toBool());
        {
            // Role 6: it came from a store; role 5: it updates by itself.
            const bool fromStore = chosen && item->data(Qt::UserRole + 6).toBool();
            autoUpdate->setEnabled(fromStore);
            QSignalBlocker blocker(autoUpdate);
            autoUpdate->setChecked(fromStore && item->data(Qt::UserRole + 5).toBool());
        }
        std::string identifier = chosen ? item->data(Qt::UserRole).toString().toStdString() : std::string();
        update->setEnabled(chosen && browser().extensions().waitingUpdate(identifier));
        FillSiteAccess(dialog, identifier);
        QSignalBlocker blocker(inPrivate);
        inPrivate->setChecked(chosen && item->data(Qt::UserRole + 2).toBool());
    });
    // The chosen extension, for the buttons below (the list is rebuilt when it changes).
    auto chosen = [this] {
        auto* item = m_extensionsList ? m_extensionsList->currentItem() : nullptr;
        return item ? item->data(Qt::UserRole).toString().toStdString() : std::string();
    };
    connect(update, &QPushButton::clicked, this, [this, chosen] {
        if (auto identifier = chosen(); !identifier.empty())
            QTimer::singleShot(0, this, [identifier] { browser().extensions().approveUpdate(identifier); });
    });
    connect(check, &QPushButton::clicked, this, [] { browser().extensions().checkForUpdates(); });
    connect(mode, &QComboBox::activated, this, [this, chosen](int index) {
        if (auto identifier = chosen(); !identifier.empty() && index >= 0 && index < 3)
            QTimer::singleShot(0, this, [identifier, index] { browser().extensions().setSiteAccessMode(identifier, kSiteModes[index]); });
    });
    auto allowSite = [this, chosen, host, oneDay] {
        auto identifier = chosen();
        std::string site = host->text().trimmed().toStdString();
        bool day = oneDay->isChecked();
        if (identifier.empty())
            return;
        host->clear();
        QTimer::singleShot(0, this, [identifier, site, day] { browser().extensions().allowSite(identifier, site, day); });
    };
    connect(allow, &QPushButton::clicked, this, allowSite);
    connect(host, &QLineEdit::returnPressed, this, allowSite);
    connect(removeSite, &QPushButton::clicked, this, [this, chosen, sites] {
        auto* item = sites->currentItem();
        auto identifier = chosen();
        if (!item || identifier.empty())
            return;
        if (const auto permission = item->data(Qt::UserRole + 1).toString().toStdString(); !permission.empty()) {
            QTimer::singleShot(0, this, [identifier, permission] { browser().extensions().revokePermission(identifier, permission); });
            return;
        }
        std::string origin = item->data(Qt::UserRole).toString().toStdString();
        QTimer::singleShot(0, this, [identifier, origin] { browser().extensions().revokeSite(identifier, origin); });
    });
    connect(scripts, &QCheckBox::clicked, this, [this, chosen](bool allowed) {
        if (auto identifier = chosen(); !identifier.empty())
            QTimer::singleShot(0, this, [identifier, allowed] { browser().extensions().setUserScriptsAllowed(identifier, allowed); });
    });
    connect(turnedOn, &QCheckBox::toggled, this, [this, chosen](bool on) {
        if (auto identifier = chosen(); !identifier.empty())
            QTimer::singleShot(0, this, [identifier, on] { browser().extensions().setEnabledByPerson(identifier, on); });
    });
    connect(autoUpdate, &QCheckBox::toggled, this, [this, chosen](bool automatic) {
        // Later: the list is rebuilt when the extension changes.
        if (auto identifier = chosen(); !identifier.empty())
            QTimer::singleShot(0, this, [identifier, automatic] { browser().extensions().setAutoUpdate(identifier, automatic); });
    });
    connect(inPrivate, &QCheckBox::toggled, this, [this](bool allowed) {
        auto* item = m_extensionsList ? m_extensionsList->currentItem() : nullptr;
        if (!item)
            return;
        std::string identifier = item->data(Qt::UserRole).toString().toStdString();
        // Later: the list is rebuilt when the extension changes.
        QTimer::singleShot(0, this, [identifier, allowed] { browser().extensions().setAllowedInPrivate(identifier, allowed); });
    });
    connect(add, &QPushButton::clicked, this, [this, dialog] {
        QString path = AskForFile(dialog, m_model->isPrivate(), false, QStringLiteral("Add Extension"), QString(),
            QStringLiteral("Extensions (*.xpi *.crx *.zip)"));
        if (!path.isEmpty())
            browser().extensions().install(path.toStdString(), m_model);
    });
    connect(remove, &QPushButton::clicked, this, [this, dialog] {
        auto* item = m_extensionsList ? m_extensionsList->currentItem() : nullptr;
        if (!item)
            return;
        QString identifier = item->data(Qt::UserRole).toString();
        QString name = item->data(Qt::UserRole + 1).toString();
        if (ConfirmLoss(dialog, QStringLiteral("Remove Extension"),
                QStringLiteral("Remove “%1” and the data it keeps?").arg(name), QStringLiteral("Remove Extension")))
            browser().extensions().remove(identifier.toStdString());
    });
    connect(dialog, &QObject::destroyed, this, [this] { m_extensionsList = nullptr; });
    m_extensionsDialog = dialog;
    fillExtensionsList();
    if (!m_extensionsList->currentItem())
        FillSiteAccess(dialog, { });
    dialog->show();
}

void BrowserWindow::closeExtensionOptions()
{
    if (!m_optionsCard) return;
    auto* stack = m_extensionsDialog->findChild<QStackedWidget*>(QStringLiteral("extensionsStack"));
    stack->setCurrentIndex(0);
    delete m_optionsCard.data();
    m_optionsIdentifier.clear();
}

bool BrowserWindow::showExtensionOptions(const std::string& identifier, const std::string& url)
{
    showExtensions();
    if (m_optionsCard && m_optionsIdentifier == identifier && m_optionsURL == url) return true;
    auto* page = browser().extensions().makeOptionsView(identifier, url);
    if (!page) return false;
    closeExtensionOptions();
    auto* stack = m_extensionsDialog->findChild<QStackedWidget*>(QStringLiteral("extensionsStack"));
    m_optionsCard = new QWidget(stack);
    auto* layout = new QVBoxLayout(m_optionsCard);
    auto* back = new QPushButton(QStringLiteral("Back to Extensions"), m_optionsCard);
    connect(back, &QPushButton::clicked, this, [this] { closeExtensionOptions(); });
    layout->addWidget(back, 0, Qt::AlignLeft);
    auto* view = new WebViewWidget(page, m_optionsCard);
    g_object_unref(page);
    layout->addWidget(view, 1);
    stack->addWidget(m_optionsCard);
    stack->setCurrentWidget(m_optionsCard);
    m_optionsIdentifier = identifier;
    m_optionsURL = url;
    return true;
}

void BrowserWindow::containersChanged()
{
    if (!m_containersMenu)
        return;
    m_containersMenu->clear();
    // A new temporary container first (#634), then the containers.
    m_containersMenu->addAction(QStringLiteral("New Temporary Container"), this, [this] {
        browser().openInContainer(*m_model, summit::kNewTabsTemporary);
    });
    if (!browser().containers().empty())
        m_containersMenu->addSeparator();
    for (const auto& container : browser().containers()) {
        const uint32_t id = container.id;
        m_containersMenu->addAction(qt(container.name), this, [this, id] { m_model->newTab({}, true, nullptr, 0, id); });
    }
    m_containersMenu->menuAction()->setVisible(!m_model->isPrivate());
}

void BrowserWindow::sidebarChanged(WebKitWebView* view, const std::string& title)
{
    if (!m_sidebar)
        return;
    m_sidebarTitle->setText(qt(title));
    if (view && view == m_sidebarView)
        return;
    if (m_sidebarPage) {
        m_sidebarPage->hide();
        m_sidebarPage->deleteLater();
        m_sidebarPage = nullptr;
    }
    m_sidebarView = view;
    if (!view) {
        m_sidebar->hide();
        return;
    }
    m_sidebarPage = new WebViewWidget(view, m_sidebar);
    static_cast<QVBoxLayout*>(m_sidebar->layout())->addWidget(m_sidebarPage, 1);
    m_sidebar->setVisible(!m_fullscreenPage);
    const int total = m_sidebarSplitter->width();
    m_sidebarSplitter->setSizes({ 280, std::max(total - 280, 200) });
}

void BrowserWindow::fillExtensionsList()
{
    if (!m_extensionsList)
        return;
    // The chosen extension stays chosen.
    QString current = m_extensionsList->currentItem() ? m_extensionsList->currentItem()->data(Qt::UserRole).toString() : QString();
    m_extensionsList->clear();
    auto& extensions = browser().extensions();
    if (!extensions.ready() || extensions.installed().empty()) {
        auto* item = new QListWidgetItem(extensions.ready() ? QStringLiteral("No extensions are installed.")
                                                            : QStringLiteral("Extensions are not available in this build."),
            m_extensionsList);
        item->setFlags(Qt::NoItemFlags);
        return;
    }
    for (auto& extension : extensions.installed()) {
        QString detail = qt(extension.version);
        if (!extension.entry.blockReason.empty() && !extension.entry.blockOverridden)
            detail += QStringLiteral(" — ") + qt(extension.entry.blockReason);
        else if (!extension.error.empty())
            detail += QStringLiteral(" — ") + qt(extension.error);
        else if (!extension.loaded)
            detail += QStringLiteral(" — starting…");
        else if (const auto reason = extensions.blockingFaultReason(extension.identifier); !reason.empty())
            detail += QStringLiteral(" — ") + qt(reason);
        if (extension.entry.allowPrivateBrowsing)
            detail += QStringLiteral(" — runs in private windows");
        if (auto* waiting = extensions.waitingUpdate(extension.identifier)) {
            std::string access;
            for (auto& item : waiting->access)
                access += (access.empty() ? "" : ", ") + item;
            detail += QStringLiteral("\nVersion %1 is ready and asks for more access: %2. Choose Update to install it.")
                          .arg(qt(waiting->version), qt(access));
        }
        auto* item = new QListWidgetItem(qt(extension.name) + QLatin1Char('\n') + detail, m_extensionsList);
        item->setData(Qt::UserRole, qt(extension.identifier));
        item->setData(Qt::UserRole + 1, qt(extension.name));
        item->setData(Qt::UserRole + 2, extension.entry.allowPrivateBrowsing);
        item->setData(Qt::UserRole + 3, extension.entry.restrictPrivateBrowsing.value_or(false));
        item->setData(Qt::UserRole + 4, extension.entry.enabled);
        item->setData(Qt::UserRole + 5, extension.entry.autoUpdate);
        item->setData(Qt::UserRole + 6, !extension.entry.source.empty());
        if (!current.isEmpty() && current == qt(extension.identifier))
            m_extensionsList->setCurrentItem(item);
    }
}

void confirmOver(QWidget* parent, const std::string& title, const std::string& message, const std::string& accept, std::function<void(bool)> answer)
{
    auto* box = new QMessageBox(QMessageBox::Question, qt(title), qt(message), QMessageBox::NoButton, parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* yes = box->addButton(qt(accept), QMessageBox::DestructiveRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(QMessageBox::Cancel);
    auto shared = std::make_shared<std::function<void(bool)>>(std::move(answer));
    QObject::connect(box, &QMessageBox::finished, parent, [box, yes, shared](int) {
        if (*shared) {
            auto once = std::move(*shared);
            *shared = nullptr;
            once(box->clickedButton() == yes);
        }
    });
    box->open();
}

void BrowserWindow::confirm(const std::string& title, const std::string& message, const std::string& accept, std::function<void(bool)> answer)
{
    presentWindow();
    confirmOver(this, title, message, accept, std::move(answer));
}

void BrowserWindow::confirmWithOption(const std::string& title, const std::string& message, const std::string& accept,
    const std::string& option, std::function<void(bool, bool)> answer)
{
    auto* box = new QMessageBox(QMessageBox::Question, qt(title), qt(title), QMessageBox::NoButton, this);
    box->setTextFormat(Qt::PlainText);
    box->setInformativeText(qt(message));
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* yes = box->addButton(qt(accept), QMessageBox::AcceptRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(QMessageBox::Cancel);
    if (!option.empty())
        box->setCheckBox(new QCheckBox(qt(option), box));
    auto shared = std::make_shared<std::function<void(bool, bool)>>(std::move(answer));
    connect(box, &QMessageBox::finished, this, [box, yes, shared](int) {
        if (*shared) {
            auto once = std::move(*shared);
            *shared = nullptr;
            once(box->clickedButton() == yes, box->checkBox() && box->checkBox()->isChecked());
        }
    });
    // Closed without an answer (the window went away): cancelled.
    connect(box, &QObject::destroyed, [shared] {
        if (*shared) {
            auto once = std::move(*shared);
            *shared = nullptr;
            once(false, false);
        }
    });
    presentWindow();
    box->open();
}

// ---------------------------------------------------------------- windows

void BrowserWindow::setLocked(bool locked)
{
    // Lock Private Windows (#430): hidden until unlocked.
    if (locked)
        hide();
    else
        presentWindow();
}

void BrowserWindow::presentWindow()
{
    show();
    raise();
    activateWindow();
}

void BrowserWindow::setWindowState(const std::string& state)
{
    if (state == "minimized")
        showMinimized();
    else if (state == "maximized")
        showMaximized();
    else if (state == "fullscreen")
        showFullScreen();
    else if (state == "normal")
        showNormal();
}

void BrowserWindow::setWindowSize(double width, double height)
{
    resize(std::isnan(width) ? this->width() : std::max(320, static_cast<int>(width)),
        std::isnan(height) ? this->height() : std::max(240, static_cast<int>(height)));
}

} // namespace summit::kde
