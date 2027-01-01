// Summit for KDE: tab groups in the vertical tabs, one inside another, the
// folders of pinned tabs, and the panel that lists what a closed one holds
// (#736). The rules are core/TabGroups.h's, the window's side
// common/TabNesting.cpp. docs/linux.md.
#include "Announce.h"
#include "BrowserWindow.h"

#include "core/Suggest.h"

#include <QApplication>
#include <QDrag>
#include <QGridLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleOption>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <set>
#include <utility>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::kde {
namespace {

constexpr auto kGroupMime = "application/x-summit-group"; // "window:group"
constexpr int kIndent = 14;
constexpr int kPanelDelay = 450, kPanelLeave = 300;

Browser& browser() { return Browser::shared(); }
QString qt(const std::string& text) { return QString::fromStdString(text); }
QString MenuText(QString text) { return text.replace(QLatin1Char('&'), QStringLiteral("&&")); }

QString TitleOf(const summit::desktop::Window::TabGroup& group) { return group.title.empty() ? QStringLiteral("Unnamed group") : qt(group.title); }
QString TitleOf(const summit::desktop::Window::PinFolder& folder) { return folder.title.empty() ? QStringLiteral("Folder") : qt(folder.title); }
QString CountOf(size_t tabs) { return tabs == 1 ? QStringLiteral("1 tab") : QStringLiteral("%1 tabs").arg(tabs); }

QIcon Swatch(uint32_t rgb)
{
    QPixmap swatch(12, 12);
    swatch.fill(QColor(QRgb(rgb)));
    return QIcon(swatch);
}

// "window:group" of a dragged group's header, 0 for another window's.
int64_t DraggedGroup(const QMimeData* data, uint64_t window)
{
    const auto parts = data ? data->data(QString::fromLatin1(kGroupMime)).split(':') : QList<QByteArray>();
    return parts.size() == 2 && parts[0].toULongLong() == window ? parts[1].toLongLong() : 0;
}

} // namespace

// The header of a group in the vertical tabs, or the tile of a folder of
// pinned tabs.
class GroupButton final : public QToolButton {
public:
    GroupButton(QWidget* parent, int64_t group, bool isFolder)
        : QToolButton(parent)
        , id(group)
        , folder(isFolder)
    {
        setAutoRaise(true);
        setAcceptDrops(true);
        setAttribute(Qt::WA_Hover);
        if (folder)
            setFixedSize(40, 34);
    }
    const int64_t id;
    const bool folder;
    QString title, count;
    QColor color;
    bool closed = false, narrow = false, marked = false;
    int indent = 0;
    std::vector<QIcon> icons; // a folder's first pins'
    std::function<void(QPoint)> menu;
    std::function<void()> toggle, dragged, rename;
    std::function<void(bool)> hovered;
    std::function<bool(const QMimeData*, bool now)> drop;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor highlight = palette().color(QPalette::Highlight);
        QColor fill = palette().color(QPalette::WindowText);
        fill.setAlphaF(isDown() ? 0.18 : underMouse() ? 0.12 : folder ? 0.07 : 0.0);
        if (isChecked()) {
            fill = highlight;
            fill.setAlphaF(0.28);
        }
        const bool ring = marked || hasFocus();
        painter.setPen(ring ? QPen(highlight, marked ? 2 : 1) : Qt::NoPen);
        painter.setBrush(fill);
        const int left = narrow || folder ? 0 : indent;
        painter.drawRoundedRect(QRectF(rect()).adjusted(left + 1, 1, -1, -1), 6, 6);
        if (folder) {
            const int size = 12, gap = 2, x = (width() - 2 * size - gap) / 2, y = (height() - (icons.size() > 2 ? 2 * size + gap : size)) / 2;
            for (size_t i = 0; i < icons.size() && i < 4; ++i)
                icons[i].paint(&painter, QRect(x + int(i % 2) * (size + gap), y + int(i / 2) * (size + gap), size, size));
            return;
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        const int middle = height() / 2;
        if (narrow) {
            painter.drawEllipse(QPointF(width() / 2.0, middle), 5, 5);
            return;
        }
        QStyleOption arrow;
        arrow.initFrom(this);
        arrow.state = QStyle::State_Enabled; // Breeze's arrow under the pointer is hard to see on the fill
        arrow.rect = QRect(left + 6, middle - 5, 10, 10);
        style()->drawPrimitive(closed ? QStyle::PE_IndicatorArrowRight : QStyle::PE_IndicatorArrowDown, &arrow, &painter, this);
        painter.drawEllipse(QPointF(left + 25, middle), 4.5, 4.5);
        // The rows' font: a tool button has the toolbars', which may be smaller,
        // and the painter takes from that whatever isn't set by itself.
        QFont bold = parentWidget()->font();
        bold.setFamilies(bold.families());
        bold.setPixelSize(QFontInfo(bold).pixelSize());
        painter.setFont(bold);
        bold.setBold(true);
        painter.setPen(palette().color(QPalette::WindowText));
        const int number = closed ? painter.fontMetrics().horizontalAdvance(count) + 10 : 0;
        painter.drawText(QRect(width() - number - 4, 0, number, height()), Qt::AlignCenter, closed ? count : QString());
        painter.setFont(bold);
        const QRect text(left + 35, 0, width() - left - 41 - number, height());
        painter.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(bold).elidedText(title, Qt::ElideRight, text.width()));
    }
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        if (menu)
            menu(event->reason() == QContextMenuEvent::Mouse ? event->globalPos() : mapToGlobal(QPoint(8, height())));
        event->accept();
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        // As a tree's rows: Right opens, Left closes; Return as Space.
        const bool arrow = !folder && ((event->key() == Qt::Key_Right && closed) || (event->key() == Qt::Key_Left && !closed));
        if (arrow && toggle)
            return toggle();
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            return click();
        if (event->key() == Qt::Key_F2 && !event->modifiers() && rename)
            return rename();
        QToolButton::keyPressEvent(event);
    }
    void enterEvent(QEnterEvent* event) override
    {
        QToolButton::enterEvent(event);
        if (hovered)
            hovered(true);
    }
    void leaveEvent(QEvent* event) override
    {
        QToolButton::leaveEvent(event);
        if (hovered)
            hovered(false);
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        m_press = event->button() == Qt::LeftButton && !folder ? event->position().toPoint() : QPoint();
        QToolButton::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (m_press.isNull() || !dragged || !(event->buttons() & Qt::LeftButton)
            || (event->position().toPoint() - m_press).manhattanLength() < QApplication::startDragDistance())
            return QToolButton::mouseMoveEvent(event);
        m_press = {};
        setDown(false);
        dragged(); // may delete this
    }
    void dragEnterEvent(QDragEnterEvent* event) override { take(event, false); }
    void dragMoveEvent(QDragMoveEvent* event) override { take(event, false); }
    void dragLeaveEvent(QDragLeaveEvent*) override { mark(false); }
    void dropEvent(QDropEvent* event) override
    {
        take(event, true);
        mark(false);
        // The pointer can leave during the drop without a leave event.
        QTimer::singleShot(0, this, [this] {
            setAttribute(Qt::WA_UnderMouse, false);
            update();
        });
    }

private:
    void take(QDropEvent* event, bool now)
    {
        const bool good = drop && drop(event->mimeData(), now);
        mark(good);
        if (good) {
            event->setDropAction(Qt::MoveAction);
            event->accept();
        } else
            event->ignore();
    }
    void mark(bool on)
    {
        if (std::exchange(marked, on) != on)
            update();
    }
    QPoint m_press;
};

struct BrowserWindow::GroupWidgets final : QObject {
    explicit GroupWidgets(BrowserWindow* window) : QObject(window), window(window)
    {
        for (auto* timer : { &open, &leave, &later })
            timer->setSingleShot(true);
    }
    BrowserWindow* window;
    QTabBar* bar = nullptr;
    std::map<int64_t, GroupButton*> headers, folders;
    QTimer open, leave, later;
    // The panel of a closed group or a folder.
    QFrame* panel = nullptr;
    QLineEdit* filter = nullptr;
    QListWidget* list = nullptr;
    QPointer<QToolButton> anchor;

    // A group dropped on a tab goes to its place; a press outside the panel
    // closes it.
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (panel && event->type() == QEvent::MouseButtonPress && object->isWidgetType()) {
            auto* widget = static_cast<QWidget*>(object);
            if (widget->window() == window && widget != panel && !panel->isAncestorOf(widget))
                window->closeGroupPanel();
        }
        if (object == panel && (event->type() == QEvent::Enter || event->type() == QEvent::Leave))
            window->groupHovered(event->type() == QEvent::Enter);
        if (panel && object == filter && event->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up) {
                QCoreApplication::sendEvent(list, event);
                if (auto* item = list->currentItem())
                    announce(filter, item->text(), true);
                return true;
            }
        }
        if (panel && event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape
            && object->isWidgetType() && panel->isAncestorOf(static_cast<QWidget*>(object))) {
            event->accept();
            return true;
        }
        if (panel && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape
            && object->isWidgetType() && panel->isAncestorOf(static_cast<QWidget*>(object))) {
            window->closeGroupPanel();
            return true;
        }
        if (object == bar && window->m_model && (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove || event->type() == QEvent::Drop)) {
            auto* drop = static_cast<QDropEvent*>(event);
            if (const int64_t group = DraggedGroup(drop->mimeData(), window->m_model->id())) {
                const QPoint point = drop->position().toPoint();
                const int at = bar->tabAt(point);
                Tab* tab = window->tabAt(at);
                if (!tab || window->m_model->inGroup(*tab, group)) {
                    window->markDrop({});
                    event->ignore();
                    return true;
                }
                const QRect row = window->tabRow(at);
                const bool after = point.y() > row.center().y();
                if (event->type() != QEvent::Drop)
                    window->markDrop(QRect(bar->mapTo(window, QPoint(row.left(), after ? row.bottom() - 1 : row.top())), QSize(row.width(), 2)));
                else {
                    window->markDrop({});
                    // Its place among the tabs that do not move with the group.
                    int index = after;
                    for (const auto& other : window->m_model->tabs()) {
                        if (other.get() == tab)
                            break;
                        index += !window->m_model->inGroup(*other, group);
                    }
                    QTimer::singleShot(0, window, [window = window, group, index] { window->m_model->moveGroup(group, index); });
                }
                drop->setDropAction(Qt::MoveAction);
                drop->accept();
                return true;
            }
        }
        if (object == bar && event->type() == QEvent::DragLeave)
            window->markDrop({});
        return QObject::eventFilter(object, event);
    }
};

void BrowserWindow::installGroups(QTabBar* bar)
{
    m_groups = new GroupWidgets(this);
    m_groups->bar = bar;
    bar->installEventFilter(m_groups);
    connect(&m_groups->open, &QTimer::timeout, this, [this] {
        if (m_groups->anchor && isActiveWindow() && m_model)
            showGroupPanel(static_cast<GroupButton*>(m_groups->anchor.data()), false); // (the timer is theirs)
    });
    connect(&m_groups->leave, &QTimer::timeout, this, [this] {
        // Not while the filter is being used.
        auto* focus = QApplication::focusWidget();
        if (m_groups->panel && !(focus && m_groups->panel->isAncestorOf(focus)))
            closeGroupPanel();
    });
    connect(&m_groups->later, &QTimer::timeout, this, [this] {
        if (!m_model)
            return;
        updateSidebarRows();
        updatePinFolders();
        for (const auto& folder : m_model->pinFolders())
            updateFolderTile(folder.id);
    });
    connect(qApp, &QApplication::focusChanged, m_groups, [this](QWidget* before, QWidget* now) {
        // The keyboard left the panel, to something else of the window.
        if (m_groups->panel && before && now && m_groups->panel->isAncestorOf(before) && !m_groups->panel->isAncestorOf(now)
            && now->window() == this)
            QTimer::singleShot(0, this, [this] { closeGroupPanel(); });
    });
}

// ---------------------------------------------------------------- the rows

// What is above a tab's row, its indent, and whether it shows.
int BrowserWindow::tabHeaders(int index) const
{
    const auto row = m_sidebarRows.empty() ? m_sidebarRows.end() : m_sidebarRows.find(m_groups->bar->tabData(index).toULongLong());
    return row == m_sidebarRows.end() ? 0 : int(row->second.headers.size()) * groupHeaderHeight();
}
int BrowserWindow::tabIndent(int index) const
{
    const auto row = m_sidebarRows.empty() ? m_sidebarRows.end() : m_sidebarRows.find(m_groups->bar->tabData(index).toULongLong());
    return row == m_sidebarRows.end() || browser().profile().verticalTabsCollapsed ? 0 : row->second.depth * kIndent;
}
bool BrowserWindow::tabRowShown(uint64_t tab) const
{
    const auto row = m_sidebarRows.find(tab);
    return row == m_sidebarRows.end() || row->second.shown;
}
bool BrowserWindow::sidebarHas(const Tab& tab) const
{
    const auto row = m_sidebarRows.find(tab.id());
    return row == m_sidebarRows.end() || row->second.shown || !row->second.headers.empty();
}
int BrowserWindow::groupHeaderHeight() const { return std::max(26, fontMetrics().height() + 10); }

// The tab itself in the bar, without the headers above it.
QRect BrowserWindow::tabRow(int index) const
{
    return m_groups->bar->tabRect(index).adjusted(0, tabHeaders(index), 0, 0);
}

void BrowserWindow::updateSidebarRows()
{
    if (!m_groups || !m_model || m_updatingRows)
        return;
    // Not under a tab being dragged along the strip: once it is let go. (A drag
    // that rests on a space's mark shows that space's rows at once.)
    if ((QGuiApplication::mouseButtons() & Qt::LeftButton) && m_groups->bar->property("summitHeld").toBool()) {
        m_groups->later.start(60);
        return;
    }
    m_updatingRows = true;
    const bool vertical = m_groups->bar->shape() == QTabBar::RoundedWest;
    auto rows = vertical && !m_model->groups().empty() ? m_model->sidebarRows() : decltype(m_sidebarRows)();
    if (rows != m_sidebarRows) {
        std::set<uint64_t> changed;
        for (const auto* some : { &rows, &m_sidebarRows })
            for (const auto& [id, row] : *some)
                changed.insert(id);
        m_sidebarRows = std::move(rows);
        showStripTabs();
        // Their buttons hide with them.
        for (uint64_t id : changed)
            if (Tab* tab = m_model->find(id))
                updateTab(*tab);
        // Lays the rows out again.
        m_groups->bar->setIconSize(m_groups->bar->iconSize());
        m_groups->bar->updateGeometry();
        revealSelectedTab();
    }
    placeGroupHeaders();
    m_updatingRows = false;
}

void BrowserWindow::updateSidebarRowsSoon()
{
    if (m_groups && m_model && !m_groups->later.isActive()
        && !(m_model->groups().empty() && m_sidebarRows.empty() && m_model->pinFolders().empty() && m_groups->folders.empty()))
        m_groups->later.start(0);
}

void BrowserWindow::placeGroupHeaders()
{
    if (!m_groups || !m_model)
        return;
    auto* bar = m_groups->bar;
    std::set<int64_t> shown;
    const bool narrow = browser().profile().verticalTabsCollapsed;
    const int height = groupHeaderHeight();
    QWidget* before = bar; // in Tab's order
    for (int i = 0; !m_sidebarRows.empty() && i < bar->count(); ++i) {
        const auto row = m_sidebarRows.find(bar->tabData(i).toULongLong());
        if (row == m_sidebarRows.end() || row->second.headers.empty() || !bar->isTabVisible(i))
            continue;
        const QRect place = bar->tabRect(i);
        int top = place.top();
        for (int64_t id : row->second.headers) {
            const auto* group = m_model->group(id);
            if (!group)
                continue;
            shown.insert(id);
            auto*& header = m_groups->headers[id];
            if (!header)
                header = groupHeader(id);
            if (before->nextInFocusChain() != header)
                setTabOrder(before, header);
            before = header;
            header->title = TitleOf(*group);
            const QString count = CountOf(m_model->tabsInGroup(id).size());
            header->count = count.section(QLatin1Char(' '), 0, 0);
            header->color = QColor(QRgb(summit::desktop::TabGroupRGB(group->color)));
            header->closed = group->collapsed;
            header->narrow = narrow;
            header->indent = (m_model->groupDepth(id) - 1) * kIndent;
            header->setAccessibleName(QStringLiteral("Group %1, %2, %3").arg(header->title, count,
                group->collapsed ? QStringLiteral("closed") : QStringLiteral("open")));
            // Open, its tabs are below; closed, the panel lists them.
            header->setToolTip(narrow || !group->collapsed ? (header->title + QStringLiteral(", ") + count).toHtmlEscaped() : QString());
            header->setGeometry(place.left(), top, place.width(), height);
            header->show();
            header->raise();
            header->update();
            top += height;
        }
    }
    for (auto it = m_groups->headers.begin(); it != m_groups->headers.end();) {
        if (shown.count(it->first)) {
            ++it;
            continue;
        }
        if (it->second == m_groups->anchor)
            closeGroupPanel();
        it->second->hide();
        it->second->deleteLater();
        it = m_groups->headers.erase(it);
    }
}

GroupButton* BrowserWindow::groupHeader(int64_t id)
{
    auto* header = new GroupButton(m_groups->bar, id, false);
    header->toggle = [this, id] {
        closeGroupPanel();
        if (const auto* group = m_model->group(id)) {
            const bool close = !group->collapsed;
            m_model->updateGroup(id, std::nullopt, std::nullopt, close);
            announce(this, close ? QStringLiteral("closed") : QStringLiteral("open"), true);
        }
    };
    connect(header, &QToolButton::clicked, this, [header] { header->toggle(); });
    header->menu = [this, id](QPoint global) {
        closeGroupPanel();
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        fillGroupMenu(menu, id);
        menu->popup(global);
    };
    header->hovered = [this, header](bool over) { groupHovered(over, header); };
    header->dragged = [this, id, header] {
        closeGroupPanel();
        auto* drag = new QDrag(this);
        auto* data = new QMimeData;
        data->setData(QString::fromLatin1(kGroupMime), QByteArray::number(static_cast<qulonglong>(m_model->id())) + ':' + QByteArray::number(static_cast<qlonglong>(id)));
        drag->setMimeData(data);
        drag->setPixmap(header->grab());
        drag->exec(Qt::MoveAction);
    };
    header->rename = [this, id] { QTimer::singleShot(0, this, [this, id] { nameGroup(id); }); };
    header->drop = [this, id](const QMimeData* data, bool now) {
        if (const int64_t moving = DraggedGroup(data, m_model->id())) {
            if (!m_model->canPutGroup(moving, id))
                return false;
            // After the drag, whose header may go.
            if (now)
                QTimer::singleShot(0, this, [this, moving, id] { m_model->putGroup(moving, id); });
            return true;
        }
        Tab* tab = draggedTab(data);
        if (!tab || tab->pinned())
            return false;
        if (now)
            QTimer::singleShot(0, this, [this, tab = tab->id(), id] {
                if (auto* moved = m_model->find(tab))
                    m_model->groupTabs({ moved }, id);
            });
        return true;
    };
    return header;
}

// ---------------------------------------------------------------- the menus

void BrowserWindow::fillGroupMenu(QMenu* menu, int64_t id)
{
    const auto* group = m_model->group(id);
    if (!group)
        return;
    if (m_groups->bar->shape() == QTabBar::RoundedWest)
        menu->addAction(group->collapsed ? QStringLiteral("Expand") : QStringLiteral("Collapse"), this, [this, id] {
            if (const auto* group = m_model->group(id))
                m_model->updateGroup(id, std::nullopt, std::nullopt, !group->collapsed);
        });
    menu->addAction(QStringLiteral("Name Group…"), this, [this, id] { nameGroup(id); });
    auto* colors = menu->addMenu(QStringLiteral("Color"));
    for (const auto& color : summit::desktop::kTabGroupColors) {
        auto* item = colors->addAction(Swatch(color.rgb), QString::fromLatin1(color.label), this, [this, id, name = std::string(color.name)] {
            m_model->updateGroup(id, std::nullopt, name, std::nullopt);
        });
        item->setCheckable(true);
        item->setChecked(group->color == color.name);
    }
    auto* sort = menu->addMenu(QStringLiteral("Sort Tabs"));
    sort->addAction(QStringLiteral("By Site"), this, [this, id] { m_model->sortGroup(id, summit::TabSort::Site); });
    sort->addAction(QStringLiteral("By Title"), this, [this, id] { m_model->sortGroup(id, summit::TabSort::Title); });
    auto* into = menu->addMenu(QStringLiteral("Move Group Into"));
    if (group->parent)
        into->addAction(QStringLiteral("Top Level"), this, [this, id] { m_model->putGroup(id, 0); });
    for (const auto& other : m_model->groups())
        if (m_model->canPutGroup(id, other.id))
            into->addAction(Swatch(summit::desktop::TabGroupRGB(other.color)), MenuText(qt(m_model->groupTitle(other.id))), this,
                [this, id, to = other.id] { m_model->putGroup(id, to); });
    into->menuAction()->setVisible(!into->isEmpty());
    menu->addAction(QStringLiteral("New Tab in Group"), this, [this, id] { m_model->newTabInGroup(id); });
    menu->addAction(QStringLiteral("Tile Group"), this, [this, id] {
        if (auto message = m_model->tileGroup(id); !message.empty())
            showNotice(qt(message));
    });
    menu->addAction(QStringLiteral("Copy Links"), this, [this, id] { m_model->copyGroupLinks(id); });
    menu->addSeparator();
    menu->addAction(QStringLiteral("Unload Tabs"), this, [this, id] { browser().unloadGroup(*m_model, id); });
    menu->addAction(QStringLiteral("Ungroup"), this, [this, id] { m_model->ungroupAll(id); });
    menu->addAction(QStringLiteral("Close Group"), this, [this, id] { browser().closeGroupAsking(*m_model, id); });
}

// The tab menu's part: the groups to go to, then its own and those around it;
// a pinned tab's folder.
void BrowserWindow::addTabGroupMenus(QMenu& menu, const Tab& tab)
{
    const uint64_t id = tab.id();
    if (m_model->pinsOn()) {
        fillPinMenu(&menu, m_model->pinMenu(tab));
        if (tab.pinned())
            return;
    }
    if (tab.pinned()) {
        auto* folders = menu.addMenu(QStringLiteral("Move to Folder"));
        folders->addAction(QStringLiteral("New Folder"), this, [this, id] {
            if (auto* tab = m_model->find(id))
                if (const int64_t folder = m_model->putInFolder(*tab, 0))
                    nameFolder(folder);
        });
        for (const auto& folder : m_model->pinFolders())
            if (folder.id != tab.pinFolder())
                folders->addAction(MenuText(TitleOf(folder)), this, [this, id, to = folder.id] {
                    if (auto* tab = m_model->find(id))
                        m_model->putInFolder(*tab, to);
                });
        if (const int64_t folder = tab.pinFolder()) {
            menu.addAction(QStringLiteral("Name Folder…"), this, [this, folder] { nameFolder(folder); });
            menu.addAction(QStringLiteral("Remove from Folder"), this, [this, id] {
                if (auto* tab = m_model->find(id))
                    m_model->takeFromFolder(*tab);
            });
        }
        return;
    }
    auto* groups = menu.addMenu(QStringLiteral("Add to Group"));
    groups->addAction(QStringLiteral("New Group"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            if (int64_t group = m_model->groupTabs({ tab }))
                nameGroup(group);
    });
    if (tab.group() && m_model->groupDepth(tab.group()) < summit::groups::kMaxDepth)
        groups->addAction(QStringLiteral("New Group Inside This One"), this, [this, id] {
            if (auto* tab = m_model->find(id))
                if (int64_t group = m_model->newGroupInside(*tab))
                    nameGroup(group);
        });
    bool separated = false;
    for (const auto& group : m_model->groups()) {
        if (group.id == tab.group())
            continue;
        if (!std::exchange(separated, true))
            groups->addSeparator();
        groups->addAction(Swatch(summit::desktop::TabGroupRGB(group.color)), MenuText(qt(m_model->groupTitle(group.id))), this, [this, id, to = group.id] {
            if (auto* tab = m_model->find(id))
                m_model->groupTabs({ tab }, to);
        });
    }
    if (tab.group())
        menu.addAction(QStringLiteral("Remove from Group"), this, [this, id] {
            if (auto* tab = m_model->find(id))
                m_model->ungroupTabs({ tab });
        });
    for (const auto* group = m_model->group(tab.group()); group; group = m_model->group(group->parent))
        fillGroupMenu(menu.addMenu(QStringLiteral("Group “%1”").arg(MenuText(TitleOf(*group)))), group->id);
}

void BrowserWindow::nameFolder(int64_t id)
{
    const auto* folder = m_model->pinFolder(id);
    if (!folder)
        return;
    bool ok = false;
    const QString title = QInputDialog::getText(this, QStringLiteral("Name Folder"), QStringLiteral("Folder name:"), QLineEdit::Normal,
        qt(folder->title), &ok);
    if (ok && m_model)
        m_model->namePinFolder(id, title.toStdString());
}

// ---------------------------------------------------------------- folders of pinned tabs

// Whether the pinned tab has a tile of its own: not inside a folder, whose
// tile stands at its first pin's place.
bool BrowserWindow::inFolderTile(const Tab& tab) const
{
    return tab.pinFolder() && m_model->pinFolder(tab.pinFolder());
}

void BrowserWindow::updateFolderTiles()
{
    if (!m_groups)
        return;
    closeGroupPanel();
    for (auto& [id, tile] : m_groups->folders) {
        tile->hide();
        tile->deleteLater();
    }
    m_groups->folders.clear();
    if (m_groups->bar->shape() != QTabBar::RoundedWest)
        return;
    QWidget* before = m_groups->bar; // in Tab's order
    for (const auto& folder : m_model->pinFolders()) {
        const int64_t id = folder.id;
        const auto tabs = m_model->tabsInFolder(id);
        if (tabs.empty())
            continue;
        auto* tile = new GroupButton(m_pinnedGrid, id, true);
        m_groups->folders[id] = tile;
        setTabOrder(before, tile);
        before = tile;
        tile->title = TitleOf(folder);
        tile->setAccessibleName(QStringLiteral("Folder %1, %2").arg(tile->title, CountOf(tabs.size())));
        tile->setCheckable(true);
        updateFolderTile(id);
        connect(tile, &QToolButton::clicked, this, [this, tile, id] {
            updateFolderTile(id); // checked while one of its tabs is selected, not by a click
            showGroupPanel(tile, true);
        });
        tile->hovered = [this, tile](bool over) { groupHovered(over, tile); };
        tile->menu = [this, id](QPoint global) {
            closeGroupPanel();
            auto* menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction(QStringLiteral("Name Folder…"), this, [this, id] { nameFolder(id); });
            menu->addAction(QStringLiteral("Remove Folder"), this, [this, id] { m_model->removePinFolder(id); });
            menu->popup(global);
        };
        tile->rename = [this, id] { QTimer::singleShot(0, this, [this, id] { nameFolder(id); }); };
        tile->drop = [this, id](const QMimeData* data, bool now) {
            Tab* tab = draggedTab(data);
            if (!tab || !tab->pinned())
                return false;
            if (now)
                QTimer::singleShot(0, this, [this, tab = tab->id(), id] {
                    if (auto* moved = m_model->find(tab))
                        m_model->putInFolder(*moved, id);
                });
            return true;
        };
    }
}

void BrowserWindow::updateFolderTile(int64_t id)
{
    if (!m_groups)
        return;
    const auto found = m_groups->folders.find(id);
    if (found == m_groups->folders.end())
        return;
    auto* tile = found->second;
    const auto tabs = m_model->tabsInFolder(id);
    tile->icons.clear();
    for (size_t i = 0; i < tabs.size() && i < 4; ++i)
        tile->icons.push_back(m_groups->bar->tabIcon(indexOf(*tabs[i])));
    tile->setChecked(std::find(tabs.begin(), tabs.end(), m_model->selected()) != tabs.end());
    tile->update();
}

void BrowserWindow::updateFolderTileOf(const Tab& tab)
{
    if (tab.pinFolder())
        updateFolderTile(tab.pinFolder());
}

QToolButton* BrowserWindow::folderTileAt(const Tab& tab) const
{
    if (!m_groups || !tab.pinFolder())
        return nullptr;
    const auto found = m_groups->folders.find(tab.pinFolder());
    const auto tabs = m_model->tabsInFolder(tab.pinFolder());
    return found != m_groups->folders.end() && !tabs.empty() && tabs.front() == &tab ? found->second : nullptr;
}

bool BrowserWindow::hasFolderTiles() const { return m_groups && !m_groups->folders.empty(); }

// The folders as the grid shows them: it is made again when they change.
void BrowserWindow::updatePinFolders()
{
    std::string tiles;
    for (const auto& folder : m_model->pinFolders()) {
        tiles += std::to_string(folder.id) + "=" + folder.title + ":";
        for (const Tab* tab : m_model->tabsInFolder(folder.id))
            tiles += std::to_string(tab->id()) + ",";
        tiles += ";";
    }
    if (std::exchange(m_pinFolders, tiles) != tiles)
        updatePinnedTiles();
}

// ---------------------------------------------------------------- the panel

void BrowserWindow::groupHovered(bool over, GroupButton* anchor)
{
    if (!over) {
        m_groups->open.stop();
        if (m_groups->panel)
            m_groups->leave.start(kPanelLeave);
        return;
    }
    m_groups->leave.stop();
    if (!anchor || (m_groups->panel && m_groups->anchor == anchor))
        return;
    closeGroupPanel();
    if (!anchor->folder && !anchor->closed)
        return;
    m_groups->anchor = anchor;
    m_groups->open.start(kPanelDelay);
}

void BrowserWindow::closeGroupPanel()
{
    if (!m_groups)
        return;
    m_groups->open.stop();
    m_groups->leave.stop();
    if (auto* panel = std::exchange(m_groups->panel, nullptr)) {
        qApp->removeEventFilter(m_groups);
        const bool focused = panel->isAncestorOf(QApplication::focusWidget());
        m_groups->filter = nullptr;
        m_groups->list = nullptr;
        panel->hide();
        panel->deleteLater();
        if (focused && m_groups->anchor && m_groups->anchor->isVisible())
            m_groups->anchor->setFocus();
    }
}

void BrowserWindow::showGroupPanel(GroupButton* anchor, bool focus)
{
    const int64_t id = anchor->id;
    std::vector<PanelLine> lines;
    for (Tab* tab : anchor->folder ? m_model->tabsInFolder(id) : m_model->tabsInGroup(id)) {
        const std::string name = tab->displayTitle();
        PanelLine line;
        line.tab = tab->id();
        line.text = qt(name.empty() ? summit::ShortAddress(tab->url()) : name);
        line.url = qt(tab->url());
        line.icon = m_groups->bar->tabIcon(indexOf(*tab));
        line.shown = tab == m_model->selected();
        lines.push_back(std::move(line));
    }
    showPanel(anchor, anchor->title, lines, focus);
}

void BrowserWindow::showPanel(QToolButton* anchor, const QString& name, const std::vector<PanelLine>& lines, bool focus)
{
    if (lines.empty())
        return;
    closeTabCard(false);
    closeGroupPanel();
    m_groups->anchor = anchor;
    auto* panel = new QFrame(this);
    m_groups->panel = panel;
    panel->setObjectName(QStringLiteral("groupPanel"));
    panel->setStyleSheet(QStringLiteral("QFrame#groupPanel { background: palette(window); border: 1px solid palette(mid); border-radius: 9px; }"));
    panel->setAccessibleName(name);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 8, 8);
    auto* title = new QLabel(panel);
    title->setTextFormat(Qt::PlainText);
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    title->setText(QFontMetrics(bold).elidedText(name, Qt::ElideRight, 250));
    layout->addWidget(title);
    auto* filter = m_groups->filter = new QLineEdit(panel);
    filter->setPlaceholderText(QStringLiteral("Filter tabs"));
    filter->setAccessibleName(filter->placeholderText());
    filter->setClearButtonEnabled(true);
    layout->addWidget(filter);
    auto* list = m_groups->list = new QListWidget(panel);
    list->setFrameShape(QFrame::NoFrame);
    list->setAccessibleName(QStringLiteral("Tabs"));
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    list->setUniformItemSizes(true);
    list->setFixedWidth(260);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    for (const auto& line : lines) {
        auto* item = new QListWidgetItem(line.icon, line.text.simplified(), list);
        item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(line.tab));
        item->setData(Qt::UserRole + 1, line.text + QLatin1Char('\n') + line.url);
        item->setData(Qt::UserRole + 2, qt(line.pin));
        item->setToolTip(line.text.toHtmlEscaped());
        if (line.shown) {
            item->setFont(bold);
            list->setCurrentItem(item);
        }
    }
    if (!list->currentItem())
        list->setCurrentRow(0);
    const int row = std::max(24, list->sizeHintForRow(0));
    list->setFixedHeight(std::min<int>(int(lines.size()), 12) * row + 4);
    layout->addWidget(list);
    connect(filter, &QLineEdit::textChanged, list, [list](const QString& text) {
        QListWidgetItem* first = nullptr;
        for (int i = 0; i < list->count(); ++i) {
            auto* item = list->item(i);
            item->setHidden(!item->data(Qt::UserRole + 1).toString().contains(text.trimmed(), Qt::CaseInsensitive));
            if (!first && !item->isHidden())
                first = item;
        }
        list->setCurrentItem(first);
    });
    // After the click, which is on something the panel holds.
    auto open = [this](QListWidgetItem* item) {
        if (item && !item->isHidden())
            QTimer::singleShot(0, this, [this, id = item->data(Qt::UserRole).toULongLong(), pin = item->data(Qt::UserRole + 2).toString()] {
                closeGroupPanel();
                if (!pin.isEmpty())
                    m_model->showPin(pin.toStdString());
                else if (auto* tab = m_model->find(id))
                    m_model->select(*tab);
            });
    };
    connect(filter, &QLineEdit::returnPressed, list, [open, list] { open(list->currentItem()); });
    connect(list, &QListWidget::itemClicked, list, open);
    connect(list, &QListWidget::itemActivated, list, open);
    // A pin in a folder has no tile: its menu is here.
    connect(list, &QWidget::customContextMenuRequested, this, [this, list](const QPoint& point) {
        auto* item = list->itemAt(point);
        const uint64_t id = item ? item->data(Qt::UserRole).toULongLong() : 0;
        const QString pin = item ? item->data(Qt::UserRole + 2).toString() : QString();
        const QPoint global = list->viewport()->mapToGlobal(point);
        QTimer::singleShot(0, this, [this, id, pin, global] {
            closeGroupPanel();
            if (Tab* tab = pin.isEmpty() ? nullptr : m_model->usePin(pin.toStdString()))
                showTabMenu(tab, global);
            else if (auto* tab = m_model->find(id))
                showTabMenu(tab, global);
        });
    });
    panel->adjustSize();
    const QRect place(anchor->mapTo(this, QPoint(0, 0)), anchor->size());
    const QRect side(m_tabSidebar->mapTo(this, QPoint(0, 0)), m_tabSidebar->size());
    panel->move(std::clamp(browser().sidebarOnRight() ? side.left() - panel->width() - 2 : side.right() + 2, 4, std::max(4, width() - panel->width() - 4)),
        std::clamp(place.top(), 4, std::max(4, height() - panel->height() - 4)));
    panel->show();
    panel->raise();
    qApp->installEventFilter(m_groups);
    if (focus)
        filter->setFocus();
}

} // namespace summit::kde
