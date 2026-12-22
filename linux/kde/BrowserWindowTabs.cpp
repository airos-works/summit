// Summit for KDE: tab names and icons (#712), Tidy Tabs (#723) and Undo Tab
// Change (#724) in the Edit and tab menus, the address field's commands and
// the keyboard. The tabs are Window's (common/TabChanges.cpp).
#include "BrowserWindow.h"

#include "core/SiteDefaults.h"
#include "core/TabOrganizer.h"

#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGuiApplication>
#include <QImage>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTextLayout>
#include <QToolButton>
#include <QVBoxLayout>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::kde {

namespace {

Browser& browser()
{
    return Browser::shared();
}

QString qt(const std::string& text)
{
    return QString::fromStdString(text);
}

// A menu item's text: "&" is a letter in a tab's or change's name.
QString Label(const std::string& text)
{
    return qt(text).replace(QLatin1Char('&'), QStringLiteral("&&"));
}

} // namespace

// A tab's chosen icon, drawn at twice its size on screen: an emoji as it
// is, letters white on a grey tile (seen on light and dark tab strips).
summit::desktop::Icon DrawTabIcon(const std::string& given)
{
    constexpr int size = 64;
    const QString text = qt(given);
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    const bool letters = !text.isEmpty() && text.at(0).isLetterOrNumber() && !text.at(0).isSurrogate() && !text.contains(QChar(0x20E3));
    QFont font = painter.font();
    if (letters) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0x5f, 0x63, 0x68));
        painter.drawRoundedRect(QRectF(0, 0, size, size), 14, 14);
        painter.setPen(Qt::white);
        font.setBold(true);
    }
    // As large as fits (a flag or a joined emoji is wide).
    int pixels = letters ? 38 : 56;
    QRect box;
    for (; pixels > 12; pixels -= 2) {
        font.setPixelSize(pixels);
        box = QFontMetrics(font).boundingRect(text);
        if (box.width() <= (letters ? size * 4 / 5 : size) && box.height() <= size)
            break;
    }
    painter.setFont(font);
    painter.drawText(QPointF((size - box.width()) / 2.0 - box.x(), (size - box.height()) / 2.0 - box.y()), text);
    painter.end();
    summit::desktop::Icon icon;
    icon.width = icon.height = size;
    icon.stride = static_cast<int>(image.bytesPerLine());
    icon.pixels.assign(image.constBits(), image.constBits() + image.sizeInBytes());
    return icon;
}

void BrowserWindow::addTabEditMenu(QMenu* edit)
{
    browser().drawTabIcon = DrawTabIcon;
    m_undoTabs = edit->addAction(QIcon::fromTheme(QStringLiteral("edit-undo")), QStringLiteral("Undo Tab Change"), this, [this] { undoTabs(false); });
    m_redoTabs = edit->addAction(QIcon::fromTheme(QStringLiteral("edit-redo")), QStringLiteral("Redo Tab Change"), this, [this] { undoTabs(true); });
    // The keys are shown, not bound: fields and pages have them first
    // (keyPressEvent, Browser::addTabKeysScript).
    connect(edit, &QMenu::aboutToShow, this, [this] {
        const auto undo = m_model->undoTabsName(), redo = m_model->redoTabsName();
        m_undoTabs->setText((undo.empty() ? QStringLiteral("Undo Tab Change") : QStringLiteral("Undo ") + Label(undo)) + QStringLiteral("\tCtrl+Z"));
        m_undoTabs->setEnabled(!undo.empty());
        m_redoTabs->setText((redo.empty() ? QStringLiteral("Redo Tab Change") : QStringLiteral("Redo ") + Label(redo)) + QStringLiteral("\tCtrl+Shift+Z"));
        m_redoTabs->setEnabled(!redo.empty());
    });
    // Run by the command palette and by keys chosen in Settings too.
    connect(edit, &QMenu::aboutToHide, this, [this] {
        m_undoTabs->setEnabled(true);
        m_redoTabs->setEnabled(true);
    });
    edit->addSeparator();
    edit->addAction(QStringLiteral("&Rename Tab…"), this, [this] {
        if (auto* tab = selectedTab())
            askTabName(tab->id());
    });
    edit->addAction(QStringLiteral("Change Tab &Icon…"), this, [this] {
        if (auto* tab = selectedTab())
            askTabIcon(tab->id());
    });
    edit->addAction(QStringLiteral("Ti&dy Tabs"), this, [this] { tidyTabs(); });
    edit->addSeparator();
}

void BrowserWindow::addTabNameMenu(QMenu& menu, uint64_t id)
{
    menu.addSeparator();
    menu.addAction(QStringLiteral("Rename Tab…"), this, [this, id] { askTabName(id); });
    menu.addAction(QStringLiteral("Change Icon…"), this, [this, id] { askTabIcon(id); });
    // Once the menu is gone, which gives the focus back.
    menu.addAction(QStringLiteral("Show Tab Details"), this, [this, id] {
        withChrome([this, id] { QMetaObject::invokeMethod(this, [this, id] { showTabCard(id, true); }, Qt::QueuedConnection); });
    });
    menu.addSeparator();
}

void BrowserWindow::addTabUndoMenu(QMenu& menu)
{
    menu.addSeparator();
    menu.addAction(QStringLiteral("Tidy Tabs"), this, [this] { tidyTabs(); });
    if (const auto what = m_model->undoTabsName(); !what.empty())
        menu.addAction(QStringLiteral("Undo ") + Label(what) + QStringLiteral("\tCtrl+Z"), this, [this] { undoTabs(false); });
    if (const auto what = m_model->redoTabsName(); !what.empty())
        menu.addAction(QStringLiteral("Redo ") + Label(what) + QStringLiteral("\tCtrl+Shift+Z"), this, [this] { undoTabs(true); });
}

void BrowserWindow::tidyTabs()
{
    if (auto message = m_model->tidyTabs(); !message.empty())
        showNotice(qt(message));
}

void BrowserWindow::undoTabs(bool redo)
{
    if ((redo ? m_model->redoTabsName() : m_model->undoTabsName()).empty()) {
        showNotice(redo ? QStringLiteral("No tab change to redo.") : QStringLiteral("No tab change to undo."));
        return;
    }
    redo ? m_model->redoTabs() : m_model->undoTabs();
}

// Keys no field took: Ctrl+Z, Ctrl+Shift+Z and Ctrl+Y are the tabs' own.
void BrowserWindow::keyPressEvent(QKeyEvent* event)
{
    const auto held = event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    const bool undo = event->key() == Qt::Key_Z && held == Qt::ControlModifier;
    const bool redo = (event->key() == Qt::Key_Z && held == (Qt::ControlModifier | Qt::ShiftModifier))
        || (event->key() == Qt::Key_Y && held == Qt::ControlModifier);
    if (m_model && (undo || redo) && !qobject_cast<QLineEdit*>(focusWidget())) {
        undoTabs(redo);
        event->accept();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

// Where the tab can go (#733).
void BrowserWindow::addTabMoveMenu(QMenu& menu, uint64_t id)
{
    const Tab* tab = m_model->find(id);
    if (!tab)
        return;
    if (Browser::shared().canBeSmall(*tab))
        menu.addAction(QStringLiteral("Open in Small Window"), this, [this, id] {
            if (Tab* tab = m_model ? m_model->find(id) : nullptr; tab && Browser::shared().canBeSmall(*tab))
                Browser::shared().moveToSmallWindow(*tab);
        });
    auto targets = [&](const QString& label, const std::vector<Browser::TabTarget>& list, auto move) {
        if (list.empty())
            return;
        auto* submenu = menu.addMenu(label);
        for (const auto& target : list)
            submenu->addAction(QString::fromStdString(target.label).replace(QLatin1Char('&'), QStringLiteral("&&")), this, [this, id, to = target.id, move] {
                if (Tab* tab = m_model ? m_model->find(id) : nullptr)
                    move(*tab, to);
            });
    };
    targets(QStringLiteral("Move Tab to Window"), Browser::shared().windowsForTab(*tab), [](Tab& tab, const std::string& to) {
        Browser::shared().moveToWindow(tab, std::stoull(to));
    });
    targets(QStringLiteral("Move Tab to Profile"), Browser::shared().profilesForTab(*tab), [this](Tab& tab, const std::string& to) {
        if (auto error = Browser::shared().moveToProfile(tab, to); !error.empty())
            showNotice(QString::fromStdString(error));
    });
    if (Browser::shared().canMergeWindows(*m_model))
        menu.addAction(QStringLiteral("Merge All Windows"), this, [this] { mergeWindows(); });
}

void BrowserWindow::addMuteSite(QMenu& menu, uint64_t id)
{
    const Tab* tab = m_model->find(id);
    if (tab && Browser::shared().canMuteSite(*tab))
        menu.addAction(Browser::shared().siteMuted(*tab) ? QStringLiteral("Unmute Site") : QStringLiteral("Mute Site"), this,
            [this, id] { toggleMuteSite(id); });
}

void BrowserWindow::toggleMuteSite(uint64_t id)
{
    const Tab* tab = m_model->find(id);
    if (!tab || !Browser::shared().canMuteSite(*tab)) {
        showNotice(QStringLiteral("Only a site of an ordinary window can be muted."));
        return;
    }
    const bool mute = !Browser::shared().siteMuted(*tab);
    const std::string url = tab->url();
    Browser::shared().setSiteMuted(url, mute);
    showNotice(QString::fromStdString((mute ? "Muted " : "Unmuted ") + summit::MuteSiteName(url) + (mute ? " in every tab." : ".")));
}

void BrowserWindow::mergeWindows()
{
    const size_t moved = Browser::shared().mergeWindows(*m_model);
    showNotice(!moved ? QStringLiteral("There is no other window to merge.")
            : moved == 1 ? QStringLiteral("Moved 1 tab here.") : QStringLiteral("Moved %1 tabs here.").arg(moved));
}

void BrowserWindow::tabChangeUndone()
{
    // The message's Undo link would do nothing more.
    if (m_notice->text().contains(QLatin1String("summit:undo")))
        m_notice->hide();
}

bool BrowserWindow::draggingTab() const
{
    return QGuiApplication::mouseButtons() & Qt::LeftButton;
}

void BrowserWindow::askTabName(uint64_t id)
{
    Tab* tab = m_model->find(id);
    if (!tab)
        return;
    QInputDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Rename Tab"));
    dialog.setLabelText(QStringLiteral("Name (empty for the page's title):"));
    dialog.setTextValue(qt(tab->name()));
    dialog.setOkButtonText(QStringLiteral("Rename"));
    if (auto* field = dialog.findChild<QLineEdit*>())
        field->setPlaceholderText(qt(summit::TabLabel({}, tab->title(), tab->url())));
    dialog.resize(420, dialog.sizeHint().height());
    if (dialog.exec() != QDialog::Accepted || !m_model)
        return;
    if (Tab* tab = m_model->find(id))
        m_model->renameTab(*tab, dialog.textValue().toStdString());
}

void BrowserWindow::askTabIcon(uint64_t id)
{
    Tab* tab = m_model->find(id);
    if (!tab)
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Change Tab Icon"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* label = new QLabel(QStringLiteral("An &emoji, or one or two letters:"));
    auto* field = new QLineEdit(qt(tab->chosenIcon()));
    field->setPlaceholderText(QStringLiteral("The site's icon"));
    label->setBuddy(field);
    layout->addWidget(label);
    layout->addWidget(field);
    auto* grid = new QGridLayout;
    int place = 0;
    for (const auto& [emoji, name] : summit::desktop::kTabIconChoices) {
        auto* button = new QToolButton;
        button->setText(QString::fromUtf8(emoji));
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setToolTip(QString::fromUtf8(name));
        button->setAccessibleName(QString::fromUtf8(name));
        QFont font = button->font();
        font.setPointSizeF(font.pointSizeF() * 1.4);
        button->setFont(font);
        connect(button, &QToolButton::clicked, field, [field, button] { field->setText(button->text()); });
        grid->addWidget(button, place / 6, place % 6, Qt::AlignCenter);
        ++place;
    }
    layout->addLayout(grid);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* change = buttons->addButton(QStringLiteral("Change"), QDialogButtonBox::AcceptRole);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    if (!tab->chosenIcon().empty())
        connect(buttons->addButton(QStringLiteral("Site's Icon"), QDialogButtonBox::ResetRole), &QPushButton::clicked, &dialog, [&dialog, field] {
            field->clear();
            dialog.accept();
        });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    change->setDefault(true);
    field->setFocus();
    field->selectAll();
    if (dialog.exec() != QDialog::Accepted || !m_model)
        return;
    if (Tab* tab = m_model->find(id))
        m_model->setTabIcon(*tab, field->text().toStdString());
}

} // namespace summit::kde
