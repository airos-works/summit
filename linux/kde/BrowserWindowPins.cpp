// Summit for KDE: the profile's pinned tabs in the sidebar (#1030): the
// favorites' tiles, and a tree of the space's pins and their folders above the
// tabs, which scrolls with them. What is there and what its menus do is
// common/Pins.cpp's and common/PinMenus.cpp's. Only with Window::pinsOn().
// docs/linux.md.
#include "Announce.h"
#include "BrowserWindow.h"
#include "NavigationIcon.h"
#include "PinnedTile.h"

#include "core/Pins.h"
#include "core/TabHygiene.h"

#include <QApplication>
#include <QDrag>
#include <QGridLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QScrollArea>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStyleOption>
#include <QTabBar>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

using summit::desktop::Browser;
using summit::desktop::Tab;
using summit::desktop::Window;

namespace summit::kde {
namespace {

constexpr auto kPinMime = "application/x-summit-pin"; // its id: every window has it
constexpr int kIndent = 14, kButton = 22;
constexpr int kOpenFolder = 700; // a drag that rests on a closed folder

Browser& browser() { return Browser::shared(); }
QString qt(const std::string& text) { return QString::fromStdString(text); }
QString MenuText(QString text) { return text.replace(QLatin1Char('&'), QStringLiteral("&&")); }

std::string DraggedPin(const QMimeData* data)
{
    return data ? data->data(QString::fromLatin1(kPinMime)).toStdString() : std::string();
}

void DragPin(QWidget* from, const std::string& id, const QPixmap& picture)
{
    auto* drag = new QDrag(from);
    auto* data = new QMimeData;
    data->setData(QString::fromLatin1(kPinMime), QByteArray::fromStdString(id));
    drag->setMimeData(data);
    drag->setPixmap(picture);
    drag->exec(Qt::MoveAction);
}

class PinItem final : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    std::string id;
    QString title;
    QIcon icon, sign; // sign: its sound
    QString signSays, unread;
    bool folder = false, closed = false, asleep = false, shown = false, open = false, badge = false, left = false;
    int depth = 0;
};

} // namespace

// Its rows are as those of the tabs below: it draws them itself. What is open
// is the window's, not the tree's own.
class PinTree final : public QTreeWidget {
public:
    explicit PinTree(QWidget* parent)
        : QTreeWidget(parent)
    {
        setHeaderHidden(true);
        setColumnCount(1);
        setFrameShape(QFrame::NoFrame);
        setUniformRowHeights(true);
        setAnimated(false);
        setExpandsOnDoubleClick(false);
        setEditTriggers(NoEditTriggers);
        setSelectionMode(SingleSelection);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setAutoScroll(false);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setMouseTracking(true);
        header()->setStretchLastSection(true);
        header()->setMinimumSectionSize(0);
        viewport()->setAutoFillBackground(false);
        viewport()->setAcceptDrops(true);
        QPalette palette = this->palette();
        palette.setColor(QPalette::Base, Qt::transparent);
        setPalette(palette);
        setAccessibleName(QStringLiteral("Pinned Tabs"));
    }
    QTabBar* strip = nullptr; // the tabs' rows
    bool narrow = false, folders = false;
    QColor faded;
    std::string into; // the folder that a drag would go into
    std::function<void(const std::string&)> activated, closing, muting, rename, returning;
    std::function<void(const std::string&, QPoint)> menu;
    std::function<void()> above, below; // the keyboard leaves it
    // For a field over its title (#1359).
    QRect titleRect(const PinItem& item) const
    {
        const QRect at = visualItemRect(&item), row(0, at.top(), viewport()->width(), at.height());
        const int left = 6 + item.depth * kIndent + (folders ? 14 : 0) + 20 + (item.left ? 13 : 0);
        return at.isValid() ? QStyle::visualRect(layoutDirection(), row, row.adjusted(left, 3, -4, -3)) : QRect();
    }
    int rowHeight() const { return std::max(34, fontMetrics().height() + 16); }
    PinItem* find(const std::string& id) const
    {
        for (QTreeWidgetItemIterator item(const_cast<PinTree*>(this)); *item; ++item)
            if (static_cast<PinItem*>(*item)->id == id)
                return static_cast<PinItem*>(*item);
        return nullptr;
    }
    PinItem* at(QPoint point) const { return static_cast<PinItem*>(itemAt(point)); }
    PinItem* current() const { return static_cast<PinItem*>(currentItem()); }
    void go(QTreeWidgetItem* item)
    {
        if (item)
            selectionModel()->setCurrentIndex(indexFromItem(item), QItemSelectionModel::NoUpdate);
    }
    PinItem* last() const
    {
        QTreeWidgetItem* item = topLevelItemCount() ? topLevelItem(topLevelItemCount() - 1) : nullptr;
        while (item && item->childCount())
            item = item->child(item->childCount() - 1);
        return static_cast<PinItem*>(item);
    }

protected:
    void drawBranches(QPainter*, const QRect&, const QModelIndex&) const override { }
    void drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const auto* item = static_cast<const PinItem*>(itemFromIndex(index));
        const QRect row(0, option.rect.top(), viewport()->width(), option.rect.height());
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QColor highlight = palette().color(QPalette::Highlight), text = palette().color(QPalette::WindowText);
        if (item->shown && strip) {
            // As the row of the tab that is shown.
            QStyleOptionTab tab;
            tab.initFrom(strip);
            tab.state = (tab.state & ~(QStyle::State_HasFocus | QStyle::State_MouseOver)) | QStyle::State_Selected;
            tab.rect = row;
            tab.shape = QTabBar::RoundedNorth;
            tab.position = QStyleOptionTab::OnlyOneTab;
            strip->style()->drawControl(QStyle::CE_TabBarTabShape, &tab, painter, strip);
        }
        QColor fill = text;
        fill.setAlphaF(item == m_hover && !item->shown ? 0.08 : 0.0);
        const bool lit = !into.empty() && item->id == into, focused = hasFocus() && currentItem() == item;
        painter->setPen(lit || focused ? QPen(highlight, lit ? 2 : 1) : Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(row).adjusted(2.5, 1.5, -2.5, -1.5), 6, 6);
        painter->setPen(item->asleep ? faded : text);
        const auto place = [&](QRect rect) { return QStyle::visualRect(layoutDirection(), row, rect); };
        const int middle = row.center().y();
        if (narrow) {
            item->icon.paint(painter, QRect(row.center().x() - 9, middle - 9, 20, 20));
            painter->restore();
            return;
        }
        int left = row.left() + 6 + item->depth * kIndent;
        if (item->folder) {
            QStyleOption arrow;
            arrow.initFrom(this);
            arrow.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver); // the whole tree's
            arrow.rect = place(QRect(left, middle - 5, 10, 10));
            style()->drawPrimitive(!item->closed ? QStyle::PE_IndicatorArrowDown
                    : isRightToLeft() ? QStyle::PE_IndicatorArrowLeft : QStyle::PE_IndicatorArrowRight, &arrow, painter, this);
        }
        // A page's icon is below a folder's, where there are folders.
        if (folders)
            left += 14;
        item->icon.paint(painter, place(QRect(left, middle - 7, 16, 16)));
        left += 22;
        if (item->left) {
            // It is on another page than its pin's (#1357).
            this->left.paint(painter, place(QRect(left - 2, middle - 5, 11, 11)));
            left += 13;
        }
        int right = row.right() - 4;
        const auto button = [&](Part part, const QIcon& icon) {
            right -= kButton;
            if (part == Part::Close && !closable(*item))
                return;
            const QRect box = place(buttonRect(row, *item, part));
            if (item == m_hover && part == m_part) {
                QColor over = text;
                over.setAlphaF(0.15);
                painter->save();
                painter->setPen(Qt::NoPen);
                painter->setBrush(over);
                painter->drawRoundedRect(box, 4, 4);
                painter->restore();
            }
            icon.paint(painter, box.adjusted(3, 3, -3, -3));
        };
        if (item->open)
            button(Part::Close, close);
        if (!item->sign.isNull())
            button(Part::Sign, item->sign);
        if (item->badge) {
            QFont small = font();
            small.setPixelSize(9);
            small.setBold(true);
            const int width = item->unread.isEmpty() ? 8 : std::max(14, QFontMetrics(small).horizontalAdvance(item->unread) + 6);
            const QRect pill = place(item->unread.isEmpty() ? QRect(right - 10, middle - 3, 8, 8) : QRect(right - width - 2, middle - 6, width, 14));
            painter->save();
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(0xe0, 0x1b, 0x24));
            painter->drawRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
            painter->setPen(Qt::white);
            painter->setFont(small);
            painter->drawText(pill, Qt::AlignCenter, item->unread);
            painter->restore();
            right -= width + 6;
        }
        const QRect words(left, row.top(), std::max(0, right - left), row.height());
        painter->drawText(place(words), QStyle::visualAlignment(layoutDirection(), Qt::AlignLeft | Qt::AlignVCenter) | Qt::TextSingleLine,
            fontMetrics().elidedText(item->title, Qt::ElideRight, words.width()));
        painter->restore();
    }
    void resizeEvent(QResizeEvent* event) override
    {
        QTreeWidget::resizeEvent(event);
        header()->resizeSection(0, viewport()->width());
    }
    void wheelEvent(QWheelEvent* event) override { event->ignore(); } // the sidebar's
    void mousePressEvent(QMouseEvent* event) override
    {
        auto* item = at(event->position().toPoint());
        m_press = item ? item->id : std::string();
        m_pressPart = item ? partAt(event->position().toPoint()) : Part::Row;
        m_from = event->position().toPoint();
        go(item);
    }
    // On its title: that is edited. The first click opened or closed a folder,
    // which this takes back.
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        mousePressEvent(event);
        const auto* item = at(event->position().toPoint());
        if (!item || narrow || event->button() != Qt::LeftButton || m_pressPart != Part::Row || !titleRect(*item).contains(event->position().toPoint()))
            return;
        m_press.clear();
        QTimer::singleShot(0, this, [this, id = item->id, folder = item->folder] {
            if (folder)
                activated(id);
            rename(id);
        });
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        const QPoint point = event->position().toPoint();
        if (m_press.empty() || !(event->buttons() & Qt::LeftButton)) {
            hover(point);
            return;
        }
        if ((m_pressPart != Part::Row && m_pressPart != Part::Back) || (point - m_from).manhattanLength() < QApplication::startDragDistance())
            return;
        const std::string id = std::exchange(m_press, {});
        auto* item = find(id);
        if (!item)
            return;
        const QRect row = visualItemRect(item);
        DragPin(this, id, viewport()->grab(QRect(0, row.top(), viewport()->width(), row.height())));
        hover({ -1, -1 });
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        const QPoint point = event->position().toPoint();
        const auto* item = at(point);
        const std::string id = std::exchange(m_press, {});
        if (!item || id.empty() || item->id != id || partAt(point) != m_pressPart)
            return;
        // After the click, which may make its row again.
        const auto later = [this, id](const std::function<void(const std::string&)>& run) {
            QTimer::singleShot(0, this, [run, id] { run(id); });
        };
        if (event->button() == Qt::MiddleButton && !item->folder)
            later(closing);
        else if (event->button() == Qt::LeftButton)
            later(m_pressPart == Part::Close ? closing : m_pressPart == Part::Sign ? muting : m_pressPart == Part::Back ? returning : activated);
    }
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        event->accept();
        const bool mouse = event->reason() == QContextMenuEvent::Mouse;
        auto* item = mouse ? at(event->pos()) : current();
        if (!item)
            return;
        const QRect row = visualItemRect(item);
        menu(item->id, mouse ? event->globalPos() : viewport()->mapToGlobal(QPoint(24, row.bottom())));
    }
    bool viewportEvent(QEvent* event) override
    {
        if (event->type() == QEvent::Enter)
            hover(static_cast<QEnterEvent*>(event)->position().toPoint());
        else if (event->type() == QEvent::Leave)
            hover({ -1, -1 });
        return QTreeWidget::viewportEvent(event);
    }
    void focusInEvent(QFocusEvent* event) override
    {
        QTreeWidget::focusInEvent(event);
        if (!currentItem())
            go(topLevelItem(0));
        viewport()->update();
    }
    void focusOutEvent(QFocusEvent* event) override
    {
        QTreeWidget::focusOutEvent(event);
        viewport()->update();
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        auto* item = current();
        if (!item || (event->modifiers() & ~Qt::KeypadModifier))
            return QTreeWidget::keyPressEvent(event);
        int key = event->key();
        if (isRightToLeft() && (key == Qt::Key_Left || key == Qt::Key_Right))
            key = key == Qt::Key_Left ? Qt::Key_Right : Qt::Key_Left;
        switch (key) {
        case Qt::Key_Up:
            if (auto* next = itemAbove(item))
                go(next);
            else if (above)
                above();
            return;
        case Qt::Key_Down:
            if (auto* next = itemBelow(item))
                go(next);
            else if (below)
                below();
            return;
        case Qt::Key_Home: return go(topLevelItem(0));
        case Qt::Key_End: return go(last());
        case Qt::Key_Right:
        case Qt::Key_Plus:
            if (item->folder && item->closed)
                activated(item->id);
            else if (item->folder && item->childCount())
                go(item->child(0));
            return;
        case Qt::Key_Left:
        case Qt::Key_Minus:
            if (item->folder && !item->closed)
                activated(item->id);
            else
                go(item->parent());
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space: return activated(std::string(item->id));
        case Qt::Key_F2: return rename(std::string(item->id));
        default: QTreeWidget::keyPressEvent(event);
        }
    }

private:
    enum class Part { Row, Sign, Close, Back };
    // The × of a loaded pin: while its row is selected or has the pointer on
    // it. Its place stays free, so that the title keeps its length.
    bool closable(const PinItem& item) const { return item.open && (item.shown || &item == m_hover); }
    QRect buttonRect(const QRect& row, const PinItem& item, Part part) const
    {
        const int places = part == Part::Sign && item.open ? 2 : 1;
        return QRect(row.right() - 4 - places * kButton, row.center().y() - kButton / 2, kButton, kButton);
    }
    Part partAt(QPoint point) const
    {
        const auto* item = at(point);
        if (!item || narrow)
            return Part::Row;
        const QRect place = visualItemRect(item), row(0, place.top(), viewport()->width(), place.height());
        // The icon, with the mark beside it.
        const int icon = 6 + item->depth * kIndent + (folders ? 14 : 0);
        if (item->left && QStyle::visualRect(layoutDirection(), row, QRect(icon - 2, row.top(), 35, row.height())).contains(point))
            return Part::Back;
        for (const Part part : { Part::Close, Part::Sign })
            if ((part == Part::Close ? closable(*item) : !item->sign.isNull())
                && QStyle::visualRect(layoutDirection(), row, buttonRect(row, *item, part)).contains(point))
                return part;
        return Part::Row;
    }
    void hover(QPoint point)
    {
        m_hover = at(point);
        m_part = partAt(point);
        const auto* item = static_cast<const PinItem*>(m_hover);
        viewport()->setToolTip(!item ? QString() : m_part == Part::Close ? QStringLiteral("Close Tab, Keep Pin")
                : m_part == Part::Sign ? item->signSays : m_part == Part::Back ? QStringLiteral("Back to Pinned Page") : item->toolTip(0));
        viewport()->update();
    }
    const QTreeWidgetItem* m_hover = nullptr; // compared alone: it may be gone
    Part m_part = Part::Row, m_pressPart = Part::Row;
    std::string m_press;
    QPoint m_from;

public:
    QIcon close, left;
    void forget() { m_hover = nullptr; } // before its rows are made again
    void hoverAgain() // after that
    {
        if (viewport()->underMouse())
            hover(viewport()->mapFromGlobal(QCursor::pos()));
    }
};

struct BrowserWindow::PinWidgets final {
    PinTree* tree = nullptr;
    std::vector<Window::PinRow> rows, favorites;
    std::map<std::string, PinnedTile*> tiles;
    std::vector<std::string> tileOrder;
    QTimer later, hover, scroll;
    std::string hovered; // the closed folder that a drag rests on
    int step = 0;
    bool filling = false;
};

void BrowserWindow::PinWidgetsDeleter::operator()(PinWidgets* pins) const { delete pins; }

void BrowserWindow::installPins(QWidget* sections)
{
    if (!m_model->pinsOn())
        return;
    m_pins.reset(new PinWidgets);
    auto* tree = m_pins->tree = new PinTree(sections);
    tree->close = navigationIcon(NavigationIcon::Close);
    tree->hide();
    m_tabSections->addWidget(tree);
    tree->viewport()->installEventFilter(this);
    m_pinnedGrid->setAcceptDrops(true);
    m_pinnedGrid->installEventFilter(this);
    tree->activated = [this](const std::string& id) { openPin(id); };
    tree->closing = [this](const std::string& id) { closePin(id); };
    tree->muting = [this](const std::string& id) {
        if (Tab* tab = m_model->tabOfPin(id))
            browser().setMuted(*tab, !tab->muted());
    };
    tree->returning = [this](const std::string& id) {
        if (Tab* tab = m_model->tabOfPin(id))
            m_model->backToPin(*tab);
    };
    tree->rename = [this](const std::string& id) { renamePin(id); };
    tree->menu = [this](const std::string& id, QPoint global) { showPinMenu(id, global); };
    // One column for the keyboard: from the last pin to the tabs.
    tree->below = [this] { stepTabRow(true, true); };
    tree->above = [this] {
        if (!m_pins->tileOrder.empty())
            m_pins->tiles.at(m_pins->tileOrder.back())->setFocus(Qt::OtherFocusReason);
    };
    connect(tree, &QTreeWidget::currentItemChanged, this, [this, tree](QTreeWidgetItem* item) {
        if (item && tree->hasFocus() && !m_pins->filling)
            revealPin(static_cast<PinItem*>(item)->id);
    });
    // A screen reader opens and closes a folder in the tree itself.
    const auto toggled = [this](QTreeWidgetItem* item) {
        m_revealing = QDeadlineTimer(); // the folder stays where it is
        if (!m_pins->filling)
            QTimer::singleShot(0, this, [this, id = static_cast<PinItem*>(item)->id] { m_model->togglePinFolder(id); });
    };
    connect(tree, &QTreeWidget::itemExpanded, this, toggled);
    connect(tree, &QTreeWidget::itemCollapsed, this, toggled);
    m_pins->later.setSingleShot(true);
    connect(&m_pins->later, &QTimer::timeout, this, [this] { pinsChanged(); });
    m_pins->hover.setSingleShot(true);
    connect(&m_pins->hover, &QTimer::timeout, this, [this] {
        if (m_model && !m_pins->hovered.empty())
            m_model->togglePinFolder(m_pins->hovered);
    });
    connect(&m_pins->scroll, &QTimer::timeout, this, [this] {
        auto* bar = m_tabScroll->verticalScrollBar();
        bar->setValue(bar->value() + m_pins->step);
    });
}

bool BrowserWindow::pinsShown() const { return m_pins && m_model && m_model->pinsOn() && tabStrip()->shape() == QTabBar::RoundedWest; }

QWidget* BrowserWindow::pinTreeView() const { return m_pins ? m_pins->tree->viewport() : nullptr; }
bool BrowserWindow::isPinTree(const QObject* viewport) const { return m_pins && viewport == m_pins->tree->viewport(); }

// The tab of the pin at that place of the tree while its page is loaded, else 0.
uint64_t BrowserWindow::loadedPinAt(QPoint point) const
{
    const auto* item = m_pins->tree->at(point);
    const Tab* tab = item && !item->folder ? m_model->tabOfPin(item->id) : nullptr;
    return tab && !tab->unloaded() ? tab->id() : 0;
}

// The tab's row among the pins, in the window; not valid: it has none.
QRect BrowserWindow::pinRowRect(const Tab& tab) const
{
    if (!m_pins || tab.pinID().empty() || !m_pins->tree->isVisible())
        return {};
    const auto* item = m_pins->tree->find(tab.pinID());
    const QRect row = item ? m_pins->tree->visualItemRect(item) : QRect();
    return row.isValid() ? QRect(m_pins->tree->viewport()->mapTo(this, row.topLeft()), row.size()) : QRect();
}

void BrowserWindow::updatePinsSoon()
{
    if (m_pins)
        m_pins->later.start(0);
}

const Window::PinRow* BrowserWindow::pinRowOf(const std::string& id) const
{
    if (m_pins)
        for (const auto* rows : { &m_pins->rows, &m_pins->favorites })
            for (const auto& row : *rows)
                if (row.id == id)
                    return &row;
    return nullptr;
}

void BrowserWindow::pinsChanged()
{
    if (!m_model || !m_pins)
        return;
    m_pins->later.stop();
    auto* tree = m_pins->tree;
    const bool on = pinsShown();
    const auto shape = [](const std::vector<Window::PinRow>& rows) {
        std::string shape;
        for (const auto& row : rows)
            shape += row.id + (row.folder ? "f" : "p") + std::to_string(row.depth) + " ";
        return shape;
    };
    const std::string before = shape(m_pins->rows), tilesBefore = shape(m_pins->favorites);
    m_pins->rows = on ? m_model->pinRows() : std::vector<Window::PinRow>();
    m_pins->favorites = on ? m_model->favorites() : std::vector<Window::PinRow>();
    m_pins->filling = true;
    tree->strip = tabStrip();
    tree->narrow = browser().profile().verticalTabsCollapsed;
    tree->folders = std::any_of(m_pins->rows.begin(), m_pins->rows.end(), [](const auto& row) { return row.folder; });
    tree->faded = m_tabSidebar->fadedText();
    if (shape(m_pins->rows) != before || int(m_pins->rows.empty()) != int(!tree->topLevelItemCount())) {
        const std::string current = tree->current() ? tree->current()->id : std::string();
        tree->forget();
        tree->clear();
        std::vector<PinItem*> around; // the last row of each depth
        for (const auto& row : m_pins->rows) {
            while (!around.empty() && around.back()->depth >= row.depth)
                around.pop_back();
            auto* item = around.empty() ? new PinItem(tree) : new PinItem(around.back());
            item->id = row.id;
            item->depth = row.depth;
            item->folder = row.folder;
            if (row.folder)
                item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
            around.push_back(item);
        }
        if (auto* item = current.empty() ? nullptr : tree->find(current))
            tree->go(item);
        tree->setFixedHeight(int(m_pins->rows.size()) * tree->rowHeight());
    }
    tree->setVisible(!m_pins->rows.empty());
    for (const auto& row : m_pins->rows)
        fillPin(row);
    if (shape(m_pins->favorites) != tilesBefore)
        makeFavoriteTiles();
    for (const auto& row : m_pins->favorites)
        fillPin(row);
    m_pins->filling = false;
    layoutPinnedTiles();
    tree->hoverAgain();
    placeNameSoon();
}

// A pin's tab looks different.
void BrowserWindow::updatePin(const Tab& tab)
{
    if (!m_pins || !tab.pinned() || tab.pinID().empty())
        return;
    if (const auto* row = pinRowOf(tab.pinID()))
        fillPin(*row);
}

void BrowserWindow::pinIconChanged(const std::string& url)
{
    if (m_pins)
        for (const auto* rows : { &m_pins->rows, &m_pins->favorites })
            for (const auto& row : *rows)
                if (!row.folder && row.url == url)
                    fillPin(row);
}

void BrowserWindow::fillPin(const Window::PinRow& row)
{
    // (row.tab may be gone by now.)
    const Tab* tab = row.folder ? nullptr : m_model->tabOfPin(row.id);
    const bool shown = tab && tab == selectedTab(), asleep = !row.folder && !shown && (!tab || tab->unloaded());
    const QString title = qt(tab ? tab->displayTitle() : row.title);
    const auto tile = m_pins->tiles.find(row.id);
    const QSize size(16, 16);
    const QColor text = palette().color(QPalette::WindowText);
    // The icon: a folder's own or the desktop's symbol, a page's own.
    QIcon icon;
    if (row.folder && !row.icon.empty())
        icon = TabIcon(DrawTabIcon(row.icon), false, false);
    else if (row.folder)
        icon = InkedIcon(QIcon::fromTheme(QStringLiteral("folder-symbolic"), style()->standardIcon(QStyle::SP_DirIcon)), size, devicePixelRatioF(),
            row.color.empty() ? text : QColor(QRgb(summit::desktop::TabGroupRGB(row.color))), 1);
    else if (tab && tab->loading())
        icon = QIcon::fromTheme(QStringLiteral("view-refresh"));
    else if (tab)
        icon = TabIcon(tab->icon(), asleep, false);
    else if (const auto site = browser().siteIcon(row.url))
        icon = TabIcon(*site, true, false);
    if (icon.isNull())
        icon = standInIcon(size, asleep);
    const int unread = tab ? tab->unread().count : 0;
    const QString badge = qt(summit::UnreadBadgeText(unread));
    QIcon sign;
    if (tab && (tab->muted() || tab->playingAudio()))
        sign = style()->standardIcon(tab->muted() ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume);
    QString says = row.folder ? qt(row.says) : title;
    if (!row.folder && !tab)
        says += QStringLiteral(", not loaded");
    if (unread > 0)
        says += QStringLiteral(", %1 unread").arg(unread);
    const bool left = tab && tab->leftPin();
    if (left)
        says += QStringLiteral(", not on its pinned page");
    if (tab && tab->muted())
        says += QStringLiteral(", muted");
    QIcon leftMark;
    if (left) {
        QColor faint = text;
        faint.setAlphaF(0.7f);
        leftMark = InkedIcon(QIcon::fromTheme(QStringLiteral("edit-undo-symbolic"), QIcon::fromTheme(QStringLiteral("edit-undo"))), QSize(11, 11), devicePixelRatioF(), faint, 1);
        m_pins->tree->left = leftMark;
    }
    const QString tip = (row.folder ? qt(row.says) : title).toHtmlEscaped();
    if (tile != m_pins->tiles.end()) {
        auto* button = tile->second;
        button->setIcon(icon);
        button->badge = sign;
        button->left = leftMark;
        button->unread = unread || row.unread ? std::optional(badge) : std::nullopt;
        button->setToolTip(tip);
        button->setAccessibleName(says);
        button->setChecked(shown || (row.folder && m_model->folderHasSelected(row.id)));
        button->setProperty("summitTab", QVariant::fromValue<qulonglong>(tab && !tab->unloaded() ? tab->id() : 0));
        button->update();
        return;
    }
    auto* item = m_pins->tree->find(row.id);
    if (!item)
        return;
    const QScopedValueRollback filling(m_pins->filling, true);
    item->title = title.simplified();
    item->icon = icon;
    item->sign = sign;
    item->signSays = tab && tab->muted() ? QStringLiteral("Unmute Tab") : QStringLiteral("Mute Tab");
    item->unread = badge;
    item->badge = unread || row.unread;
    item->closed = row.closed;
    item->asleep = asleep;
    item->left = left;
    item->shown = shown;
    item->open = tab && !tab->unloaded();
    // (It is closed with the tab in it that is on show below it.)
    if (row.closed && item->childCount())
        says += QStringLiteral(", closed");
    item->setText(0, item->title);
    item->setData(0, Qt::AccessibleTextRole, says);
    item->setToolTip(0, tip);
    if (row.folder)
        item->setExpanded(!row.closed || item->childCount());
    item->setSelected(shown);
    item->setSizeHint(0, QSize(10, m_pins->tree->rowHeight()));
    m_pins->tree->viewport()->update();
}

void BrowserWindow::makeFavoriteTiles()
{
    std::string focused;
    for (auto& [id, tile] : m_pins->tiles) {
        if (tile->hasFocus())
            focused = id;
        tile->hide();
        tile->deleteLater();
    }
    m_pins->tiles.clear();
    m_pins->tileOrder.clear();
    QWidget* before = nullptr;
    for (const auto& row : m_pins->favorites) {
        auto* tile = new PinnedTile(m_pinnedGrid);
        const std::string id = row.id;
        tile->setAcceptDrops(false); // the grid's
        tile->setProperty("summitPin", qt(id));
        connect(tile, &QToolButton::clicked, this, [this, id] {
            // Checked while its tab is shown only, not by the click.
            if (const auto* row = pinRowOf(id))
                fillPin(*row);
            openPin(id);
        });
        tile->badgeClicked = [this, id] { m_pins->tree->muting(id); };
        tile->installEventFilter(this);
        watchTabTile(tile, 0);
        if (before)
            setTabOrder(before, tile);
        before = tile;
        m_pins->tiles[id] = tile;
        m_pins->tileOrder.push_back(id);
    }
    if (const auto found = m_pins->tiles.find(focused); found != m_pins->tiles.end())
        found->second->setFocus();
}

std::vector<QToolButton*> BrowserWindow::favoriteTiles() const
{
    std::vector<QToolButton*> tiles;
    if (m_pins)
        for (const auto& id : m_pins->tileOrder)
            tiles.push_back(m_pins->tiles.at(id));
    return tiles;
}

// Its row or tile, scrolled into the sidebar's view.
void BrowserWindow::revealPin(const std::string& id)
{
    if (!pinsShown())
        return;
    QTimer::singleShot(0, this, [this, id] {
        if (!pinsShown())
            return;
        QWidget* widget = m_pins->tree->viewport();
        QRect place;
        if (auto* item = m_pins->tree->find(id))
            place = m_pins->tree->visualItemRect(item);
        else if (const auto tile = m_pins->tiles.find(id); tile != m_pins->tiles.end()) {
            widget = tile->second;
            place = widget->rect();
        } else
            return;
        const QPoint center = widget->mapTo(m_tabScroll->widget(), place.center());
        m_tabScroll->ensureVisible(center.x(), center.y(), 0, place.height() / 2 + 2);
    });
}

// The keyboard in the tabs' rows, which go on where the pins end. fromPins: it
// comes from there. The keyboard stays in the sidebar.
bool BrowserWindow::stepTabRow(bool down, bool fromPins)
{
    if (!pinsShown())
        return false;
    std::vector<Tab*> rows;
    for (Tab* tab : m_model->stripTabs())
        if (!tab->pinned() && tabRowShown(tab->id()))
            rows.push_back(tab);
    const auto at = std::find(rows.begin(), rows.end(), selectedTab());
    if (!down && !fromPins && (at == rows.begin() || at == rows.end())) {
        if (m_pins->rows.empty())
            return false;
        m_pins->tree->go(m_pins->tree->last());
        m_pins->tree->setFocus(Qt::OtherFocusReason);
        return true;
    }
    Tab* next = rows.empty() ? nullptr : fromPins || at == rows.end() ? rows.front()
        : !down ? *std::prev(at) : std::next(at) == rows.end() ? nullptr : *std::next(at);
    if (!next)
        return !fromPins;
    const QScopedValueRollback keep(m_keepFocus, true);
    m_model->select(*next);
    tabStrip()->setFocus(Qt::OtherFocusReason);
    return true;
}

// ---------------------------------------------------------------- using one

void BrowserWindow::showPinFolder(const std::string& id)
{
    if (!pinsShown())
        return;
    if (auto* item = m_pins->tree->find(id)) {
        m_pins->tree->go(item);
        m_pins->tree->setFocus(Qt::OtherFocusReason);
    } else if (const auto tile = m_pins->tiles.find(id); tile != m_pins->tiles.end())
        tile->second->setFocus(Qt::OtherFocusReason);
    revealPin(id);
}

void BrowserWindow::openPin(const std::string& id)
{
    const auto* row = pinRowOf(id);
    if (!row)
        return;
    if (!row->folder)
        m_model->showPin(id);
    else if (const auto tile = m_pins->tiles.find(id); tile != m_pins->tiles.end())
        showPinPanel(tile->second, id);
    else {
        m_model->togglePinFolder(id);
        if (const auto* now = pinRowOf(id); now && m_pins->tree->hasFocus())
            announce(m_pins->tree, now->closed ? QStringLiteral("closed") : QStringLiteral("open"), true);
    }
}

// As a click on a pinned tab's close button: by Preferences it unloads or closes.
void BrowserWindow::closePin(const std::string& id)
{
    if (Tab* tab = m_model->tabOfPin(id); tab && !tab->unloaded())
        m_model->closeByUser(*tab);
    else
        showNotice(QStringLiteral("This pinned tab is not open."));
}

std::string BrowserWindow::draggedPin(const QMimeData* data) { return DraggedPin(data); }

// In its row, or for a tile or the narrow sidebar in a dialog.
void BrowserWindow::renamePin(const std::string& id)
{
    const auto names = m_model ? m_model->pinNames(id) : std::nullopt;
    if (!names)
        return;
    const QString says = names->folder ? QStringLiteral("Folder name") : QStringLiteral("Pin name");
    auto* tree = m_pins->tree;
    if (tree->find(id) && !tree->narrow) {
        editName(tree->viewport(), [tree, id] {
            const auto* item = tree->find(id);
            return item && tree->isVisible() && !tree->narrow ? tree->titleRect(*item) : QRect();
        }, names->shown, names->own, says, [this, id](const std::string& name) { m_model->renamePin(id, name); });
        return;
    }
    QInputDialog dialog(this);
    dialog.setWindowTitle(names->folder ? QStringLiteral("Name Folder") : QStringLiteral("Rename Pin"));
    dialog.setLabelText(names->folder ? QStringLiteral("Folder name:") : QStringLiteral("Name (empty for the page's title):"));
    dialog.setTextValue(qt(names->shown));
    dialog.setOkButtonText(QStringLiteral("Rename"));
    if (auto* field = dialog.findChild<QLineEdit*>())
        field->setPlaceholderText(qt(names->own));
    dialog.resize(420, dialog.sizeHint().height());
    if (dialog.exec() == QDialog::Accepted && m_model && dialog.textValue() != qt(names->shown))
        m_model->renamePin(id, dialog.textValue().toStdString());
}

void BrowserWindow::showPinMenu(const std::string& id, const QPoint& global)
{
    const auto* row = pinRowOf(id);
    if (!row)
        return;
    closeGroupPanel();
    if (!row->folder) { // its menu is a tab's
        showTabMenu(m_model->usePin(id), global);
        return;
    }
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    fillPinMenu(menu, m_model->pinFolderMenu(id));
    menu->popup(global);
}

void BrowserWindow::fillPinMenu(QMenu* menu, const std::vector<Window::PinMenuItem>& items)
{
    for (const auto& item : items) {
        if (item.separator) {
            menu->addSeparator();
            continue;
        }
        const QString label = MenuText(qt(item.label));
        if (!item.items.empty()) {
            fillPinMenu(menu->addMenu(label), item.items);
            continue;
        }
        auto* action = menu->addAction(label, this, [this, item] { runPinItem(item); });
        action->setEnabled(item.enabled);
        if (item.command.what == Window::PinCommand::Do::Color) {
            if (!item.command.text.empty()) {
                QPixmap swatch(12, 12);
                swatch.fill(QColor(QRgb(summit::desktop::TabGroupRGB(item.command.text))));
                action->setIcon(QIcon(swatch));
            }
            action->setCheckable(true);
            action->setChecked(item.checked);
        }
    }
}

void BrowserWindow::runPinItem(const Window::PinMenuItem& item)
{
    using Ask = Window::PinMenuItem::Ask;
    auto command = item.command;
    if (item.ask == Ask::Icon) {
        const auto icon = askIcon(QStringLiteral("Change Folder Icon"), item.value, QStringLiteral("The folder symbol"), QStringLiteral("Folder Symbol"));
        if (!icon)
            return;
        command.text = *icon;
    } else if (item.ask == Ask::Name) {
        const bool rename = command.what == Window::PinCommand::Do::Name;
        bool ok = false;
        const QString name = QInputDialog::getText(this, rename ? QStringLiteral("Name Folder") : QStringLiteral("New Folder"),
            QStringLiteral("Folder name:"), QLineEdit::Normal, rename ? qt(item.value) : QStringLiteral("Folder"), &ok);
        if (!ok)
            return;
        command.text = name.toStdString();
    }
    if (m_model)
        m_model->pinCommand(command);
}

// What a folder among the favorites holds, also in the folders in it.
void BrowserWindow::showPinPanel(QToolButton* anchor, const std::string& folder)
{
    std::vector<PanelLine> lines;
    for (const auto& row : m_model->pinsInFolder(folder)) {
        PanelLine line;
        line.pin = row.id;
        line.text = qt(row.title);
        line.url = qt(row.tab ? row.tab->url() : row.url);
        line.shown = row.tab && row.tab == selectedTab();
        if (row.tab)
            line.icon = TabIcon(row.tab->icon(), false, false);
        else if (const auto site = browser().siteIcon(row.url))
            line.icon = TabIcon(*site, false, false);
        if (line.icon.isNull())
            line.icon = standInIcon(QSize(16, 16), false);
        lines.push_back(std::move(line));
    }
    showPanel(anchor, qt(m_model->pinFolderTitle(folder)), lines, true);
}

// ---------------------------------------------------------------- the pointer

// A tile's own events: its menu, a middle click and the drag.
bool BrowserWindow::pinTileEvent(QObject* object, QEvent* event)
{
    const QVariant of = object->property("summitPin");
    if (!m_pins || !of.isValid())
        return false;
    const std::string id = of.toString().toStdString();
    auto* tile = static_cast<QToolButton*>(object);
    switch (event->type()) {
    case QEvent::ContextMenu: {
        auto* menu = static_cast<QContextMenuEvent*>(event);
        showPinMenu(id, menu->reason() == QContextMenuEvent::Mouse ? menu->globalPos() : tile->mapToGlobal(QPoint(8, tile->height())));
        return true;
    }
    case QEvent::KeyPress: {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            tile->click();
            return true;
        }
        if (key->key() == Qt::Key_F2 && !key->modifiers()) {
            QTimer::singleShot(0, this, [this, id] { renamePin(id); });
            return true;
        }
        const auto at = std::find(m_pins->tileOrder.begin(), m_pins->tileOrder.end(), id);
        if (key->key() == Qt::Key_Down && at != m_pins->tileOrder.end() && std::next(at) == m_pins->tileOrder.end() && !m_pins->rows.empty()) {
            m_pins->tree->go(m_pins->tree->topLevelItem(0));
            m_pins->tree->setFocus(Qt::OtherFocusReason);
            return true;
        }
        return false;
    }
    case QEvent::MouseButtonPress: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        m_tilePress = mouse->button() == Qt::LeftButton ? mouse->position().toPoint() : QPoint();
        return false;
    }
    case QEvent::MouseButtonRelease:
        if (static_cast<QMouseEvent*>(event)->button() != Qt::MiddleButton)
            return false;
        if (const auto* row = pinRowOf(id); row && !row->folder)
            closePin(id);
        return true;
    case QEvent::MouseMove: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!(mouse->buttons() & Qt::LeftButton) || m_tilePress.isNull()
            || (mouse->position().toPoint() - m_tilePress).manhattanLength() < QApplication::startDragDistance())
            return false;
        m_tilePress = {};
        tile->setDown(false);
        closeGroupPanel();
        const QPixmap picture = tile->grab();
        // (Its drop may make the tiles again.)
        QTimer::singleShot(0, this, [this, id, picture] { DragPin(m_pinnedGrid, id, picture); });
        return true;
    }
    default:
        return false;
    }
}

// A pin's tab for a drag over the page, which can be tiled there: made now.
Tab* BrowserWindow::draggedPinTab(const QMimeData* data)
{
    const std::string id = DraggedPin(data);
    return id.empty() || !m_model->pinsOn() ? nullptr : m_model->usePin(id);
}

// Drags over the tiles, the tree and the tabs' rows.
bool BrowserWindow::pinDropEvent(QObject* object, QEvent* event)
{
    if (!pinsShown() || (object != m_pinnedGrid && object != m_pins->tree->viewport() && object != tabStrip()))
        return false;
    if (event->type() == QEvent::DragLeave) {
        markPinDrop({}, {});
        m_pins->scroll.stop();
        return false;
    }
    if (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove && event->type() != QEvent::Drop)
        return false;
    auto* drag = static_cast<QDropEvent*>(event);
    const std::string pin = DraggedPin(drag->mimeData());
    const Tab* tab = pin.empty() ? draggedTab(drag->mimeData()) : nullptr;
    // (A tab of this space goes through the strip by itself. One of another,
    // whose mark showed this space, is dropped there, #1360.)
    const bool other = tab && object == tabStrip() && !tab->pinned() && !m_model->inStrip(*tab);
    if (pin.empty() && (!tab || (object == tabStrip() && !other)))
        return false;
    auto* over = static_cast<QWidget*>(object);
    const QPoint point = drag->position().toPoint();
    const bool now = event->type() == QEvent::Drop;
    const auto command = pinDropAt(over, point, pin, tab, !now);
    if (now) {
        markPinDrop({}, {});
        m_pins->scroll.stop();
    } else {
        const int y = over->mapTo(m_tabScroll, point).y();
        m_pins->step = y < 24 ? -8 : y > m_tabScroll->height() - 24 ? 8 : 0;
        if (!m_pins->step)
            m_pins->scroll.stop();
        else if (!m_pins->scroll.isActive())
            m_pins->scroll.start(16);
    }
    drag->setDropAction(Qt::MoveAction);
    if (!command) {
        if (!now)
            markPinDrop({}, {});
        // Entering is accepted so that moves follow. A tab is accepted too,
        // and goes back to its place: a refused drop would end as one outside
        // the windows does, which opens a new window.
        event->type() == QEvent::DragEnter || tab ? drag->accept() : drag->ignore();
        if (now && tab)
            QTimer::singleShot(0, this, [this, id = tab->id()] {
                if (m_model)
                    m_model->takeBackTabDrag(id);
            });
        return true;
    }
    drag->accept();
    if (now)
        // After the drag, whose rows are made again.
        QTimer::singleShot(0, this, [this, command = *command] {
            if (!m_model)
                return;
            if (command.what == Window::PinCommand::Do::PlaceTab && command.pin.empty()) {
                m_model->dropOnSpace({}, m_model->find(command.tab), m_model->activeSpace().id, m_model->find(command.beforeTab));
                return;
            }
            m_model->pinCommand(command);
            if (Tab* tab = command.tab ? m_model->find(command.tab) : nullptr)
                m_model->select(*tab);
        });
    return true;
}

// Where what is dragged would go; show: marks it.
std::optional<Window::PinCommand> BrowserWindow::pinDropAt(QWidget* over, QPoint point, const std::string& pin, const Tab* tab, bool show)
{
    using Do = Window::PinCommand::Do;
    if (tab && over != tabStrip() && !m_model->mayPin(*tab))
        return std::nullopt;
    const auto inWindow = [&](QWidget* widget, const QRect& rect) { return QRect(widget->mapTo(this, rect.topLeft()), rect.size()); };
    if (over == tabStrip()) {
        // Between the tabs: a pin that is dropped there is one no more.
        const int at = tabStrip()->tabAt(point);
        const Tab* target = tabAt(at);
        const auto* dragged = pinRowOf(pin);
        if (!target || (dragged && dragged->folder))
            return std::nullopt;
        const auto strip = m_model->stripTabs();
        const auto place = std::find(strip.begin(), strip.end(), target);
        const QRect row = tabRow(at);
        const bool after = point.y() > row.center().y();
        const auto next = after && place != strip.end() ? std::next(place) : place;
        if (show)
            markPinDrop(inWindow(over, QRect(row.left(), after ? row.bottom() - 1 : row.top(), row.width(), 2)), {});
        return Window::PinCommand { .what = Do::PlaceTab, .pin = pin, .tab = tab ? tab->id() : 0, .beforeTab = next == strip.end() ? 0 : (*next)->id() };
    }
    const bool tiles = over == m_pinnedGrid;
    const auto& rows = tiles ? m_pins->favorites : m_pins->rows;
    if (rows.empty())
        return std::nullopt;
    auto* tree = m_pins->tree;
    const auto placeOf = [&](size_t row) {
        if (tiles)
            return inWindow(m_pinnedGrid, m_pins->tiles.at(rows[row].id)->geometry());
        const QRect rect = tree->visualItemRect(tree->find(rows[row].id));
        return inWindow(tree->viewport(), QRect(0, rect.top(), tree->viewport()->width(), rect.height()));
    };
    // The pointer's row or tile, or the last one above it.
    const QPoint at = over->mapTo(this, point);
    std::vector<summit::PinRowShape> shapes;
    size_t row = 0;
    int dragged = -1;
    for (size_t i = 0; i < rows.size(); ++i) {
        shapes.push_back({ rows[i].depth, rows[i].folder, rows[i].closed || tiles });
        const QRect rect = placeOf(i);
        if (tiles ? rect.top() <= at.y() && (rect.bottom() < at.y() || rect.left() <= at.x()) : rect.top() <= at.y())
            row = i;
        if (rows[i].id == pin)
            dragged = int(i);
    }
    const QRect box = placeOf(row);
    double share = tiles ? double(at.x() - box.left()) / box.width() : double(at.y() - box.top()) / box.height();
    const auto drop = summit::PinDropAt(shapes, row, std::clamp(share, 0.0, 1.0), dragged);
    if (!drop)
        return std::nullopt;
    Window::PinCommand command { .what = Do::Place, .pin = pin, .tab = tab ? tab->id() : 0,
        .into = drop->parent < 0 ? std::string() : rows[size_t(drop->parent)].id,
        .before = drop->before < 0 ? std::string() : rows[size_t(drop->before)].id,
        .space = tiles ? std::string(summit::kFavorites) : m_model->activeSpace().id };
    if (!pin.empty() && !m_model->canPlacePin(pin, command.space, command.into))
        return std::nullopt;
    if (!show)
        return command;
    if (drop->into) {
        markPinDrop({}, command.into);
        return command;
    }
    const bool end = drop->line >= rows.size();
    const QRect line = placeOf(end ? rows.size() - 1 : drop->line);
    const int in = tree->narrow ? 0 : 6 + drop->depth * kIndent;
    markPinDrop(tiles ? QRect(end ? line.right() + 1 : line.left() - 3, line.top(), 2, line.height())
                      : QRect(line.left() + in, end ? line.bottom() - 1 : line.top(), line.width() - in, 2), {});
    return command;
}

void BrowserWindow::markPinDrop(const QRect& line, const std::string& into)
{
    markDrop(line);
    if (m_pins->tree->into == into)
        return;
    m_pins->tree->into = into;
    m_pins->tree->viewport()->update();
    for (auto& [id, tile] : m_pins->tiles) {
        tile->marked = id == into;
        tile->update();
    }
    // Resting on a closed folder opens it.
    const auto* row = m_pins->tiles.count(into) ? nullptr : pinRowOf(into);
    m_pins->hovered = row && row->closed ? into : std::string();
    m_pins->hovered.empty() ? m_pins->hover.stop() : m_pins->hover.start(kOpenFolder);
}

} // namespace summit::kde
