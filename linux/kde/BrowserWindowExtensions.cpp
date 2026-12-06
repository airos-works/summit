// Summit for KDE: extensions in a browser window (linux/common/Extensions.h):
// the actions' buttons in the toolbar and their popups, adding an extension
// (from a file or a store page), and the list of extensions.
#include "BrowserWindow.h"

#include "WebViewWidget.h"

#include <QDialog>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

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

} // namespace

// As other browsers: an extension with one item shows it in the menu itself,
// one with more a submenu named after the extension.
void addExtensionMenus(QMenu* menu, const std::vector<Extensions::ExtensionMenu>& menus)
{
    for (auto& extension : menus) {
        if (extension.items.size() == 1 && extension.items.front().items.empty())
            addItems(menu, extension.items);
        else if (!extension.items.empty())
            addItems(menu->addMenu(menuText(extension.name)), extension.items);
    }
}

void BrowserWindow::showNotice(const QString& text)
{
    m_notice->setText(text);
    m_notice->show();
    m_noticeTimer->start(6000);
}

// ---------------------------------------------------------------- actions

void BrowserWindow::extensionActionsChanged()
{
    if (!m_actionBar || !m_model)
        return;
    qDeleteAll(m_actionBar->findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly));
    for (auto& action : browser().extensions().actions(*m_model)) {
        auto* button = new QToolButton(m_actionBar);
        button->setAutoRaise(true);
        button->setToolTip(qt(action.title));
        button->setEnabled(action.enabled);
        button->setIconSize(m_toolbar->iconSize());
        button->setIcon(actionIcon(action, button));
        button->setProperty(kExtension, qt(action.extension));
        std::string extension = action.extension;
        connect(button, &QToolButton::clicked, this, [this, extension] {
            if (!m_model)
                return;
            for (auto& action : browser().extensions().actions(*m_model)) {
                if (action.extension == extension) {
                    browser().extensions().activate(action, *m_model);
                    return;
                }
            }
        });
        m_actionBar->layout()->addWidget(button);
    }
}

void BrowserWindow::showExtensionPopup(const Extensions::Popup& popup)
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
    layout->addWidget(view);
    frame->resize(362, 122);
    // Under the action's button, right edges aligned.
    QWidget* anchor = m_actionBar;
    for (auto* button : m_actionBar->findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (button->property(kExtension).toString() == qt(popup.extension))
            anchor = button;
    }
    QPoint corner = anchor->mapToGlobal(QPoint(anchor->width(), anchor->height()));
    frame->move(corner.x() - frame->width(), corner.y());
    frame->setProperty("summitAnchorRight", corner.x());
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
    int right = m_popup->property("summitAnchorRight").toInt();
    m_popup->resize(width + 2, height + 2);
    m_popup->move(right - m_popup->width(), m_popup->y());
}

void BrowserWindow::closeExtensionPopup(const Extensions::Popup&)
{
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

void BrowserWindow::extensionStatus(const std::string& status)
{
    // The window in use says it.
    if (!status.empty() && isActiveWindow())
        showNotice(qt(status));
}

void BrowserWindow::extensionsChanged()
{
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
    auto* layout = new QVBoxLayout(dialog);
    m_extensionsList = new QListWidget(dialog);
    m_extensionsList->setAlternatingRowColors(true);
    layout->addWidget(m_extensionsList, 1);
    auto* row = new QHBoxLayout;
    auto* add = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), QStringLiteral("Add from File…"), dialog);
    auto* remove = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-delete")), QStringLiteral("Remove"), dialog);
    remove->setEnabled(false);
    // Whether the chosen extension runs in private windows.
    auto* inPrivate = new QCheckBox(QStringLiteral("Run in private windows"), dialog);
    inPrivate->setEnabled(false);
    row->addWidget(add);
    row->addWidget(remove);
    row->addWidget(inPrivate);
    row->addStretch(1);
    layout->addLayout(row);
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
    connect(m_extensionsList, &QListWidget::currentItemChanged, remove, [remove, inPrivate](QListWidgetItem* item) {
        bool chosen = item && !item->data(Qt::UserRole).toString().isEmpty();
        remove->setEnabled(chosen);
        inPrivate->setEnabled(chosen);
        QSignalBlocker blocker(inPrivate);
        inPrivate->setChecked(chosen && item->data(Qt::UserRole + 2).toBool());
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
        QString path = QFileDialog::getOpenFileName(dialog, QStringLiteral("Add Extension"), QString(),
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
        if (QMessageBox::question(dialog, QStringLiteral("Remove Extension"),
                QStringLiteral("Remove “%1” and the data it keeps?").arg(name)) == QMessageBox::Yes)
            browser().extensions().remove(identifier.toStdString());
    });
    connect(dialog, &QObject::destroyed, this, [this] { m_extensionsList = nullptr; });
    m_extensionsDialog = dialog;
    fillExtensionsList();
    dialog->show();
}

void BrowserWindow::fillExtensionsList()
{
    if (!m_extensionsList)
        return;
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
        if (extension.entry.allowPrivateBrowsing)
            detail += QStringLiteral(" — runs in private windows");
        auto* item = new QListWidgetItem(qt(extension.name) + QLatin1Char('\n') + detail, m_extensionsList);
        item->setData(Qt::UserRole, qt(extension.identifier));
        item->setData(Qt::UserRole + 1, qt(extension.name));
        item->setData(Qt::UserRole + 2, extension.entry.allowPrivateBrowsing);
    }
}

void BrowserWindow::confirm(const std::string& title, const std::string& message, const std::string& accept, std::function<void(bool)> answer)
{
    auto* box = new QMessageBox(QMessageBox::Question, qt(title), qt(message), QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* yes = box->addButton(qt(accept), QMessageBox::DestructiveRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(QMessageBox::Cancel);
    auto shared = std::make_shared<std::function<void(bool)>>(std::move(answer));
    connect(box, &QMessageBox::finished, this, [box, yes, shared](int) {
        if (*shared) {
            auto once = std::move(*shared);
            *shared = nullptr;
            once(box->clickedButton() == yes);
        }
    });
    presentWindow();
    box->open();
}

// ---------------------------------------------------------------- windows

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
