// Summit for KDE: a browser window (BrowserWindow.h).
#include "BrowserWindow.h"
#include "Announce.h"
#include "PrivateDialogs.h"
#include "ui/RemoteControlIcon.h"
#include "NavigationIcon.h"
#include "PinnedTile.h"
#include "TileArea.h"
#include "core/CrashReport.h"
#include "core/LogText.h"
#include "core/WebAppManifest.h"
#include "common/PageWatches.h"
#include "common/PageKeys.h"
#include "common/Secrets.h"
#include "common/UploadFolders.h"

#include "WebViewWidget.h"
#include "core/BookmarkQueries.h"
#include "core/Address.h"
#include "common/AddressList.h"
#include "core/Commands.h"
#include "core/Shortcuts.h"
#include "core/SettingsIndex.h"
#include "core/PageLinks.h"
#include "core/ReadingList.h"
#include "core/Suggest.h"
#include "core/TabOrganizer.h"
#include "core/Zoom.h"

#include "core/Tor.h"
#include <QPlainTextEdit>
#include <QSplitter>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QSettings>
#include <QGridLayout>
#include <QListWidgetItem>
#include <QWheelEvent>
#include <QActionGroup>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QComboBox>
#include <QPageLayout>
#include <QFile>
#include <QProcess>
#include <QTemporaryFile>
#include <QPrintDialog>
#include <QPrinter>
#include <QMouseEvent>
#include <QTreeWidget>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColorDialog>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QDir>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QDropEvent>
#include <QMimeData>
#include <optional>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QBasicTimer>
#include <QCursor>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QScrollBar>
#include <QStyle>
#include <QPen>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QFrame>
#include <QPointer>
#include <QScreen>
#include <QShowEvent>
#include <QStackedWidget>
#include <QTabBar>
#include <QStyleOptionTab>
#include <QTimer>
#include <QToolBar>
#include <QSpinBox>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <ctime>
#include <functional>
#include <map>

using summit::desktop::Browser;
using summit::desktop::ContextMenuInfo;
using summit::desktop::PermissionAnswer;
using summit::desktop::PermissionPrompt;
using summit::desktop::Tab;
using summit::desktop::Capture;

namespace summit::kde {

class ThemeTabBar final : public QTabBar {
public:
    using QTabBar::QTabBar;
    bool vertical() const { return shape() == RoundedWest; }
    bool compact() const { return vertical() && m_compact; }
    void setCompact(bool compact)
    {
        if (m_compact == compact)
            return;
        m_compact = compact;
        // Recalculate QTabBar's cached row widths as well as the size hint.
        setIconSize(compact ? QSize(20, 20) : QSize(16, 16));
        updateGeometry();
    }
    // A tab pulled up or down out of the strip (onto the page, to tile it):
    // the strip's own move ends and this starts the drag. shown: the tab
    // selected before the press (which selected index).
    std::function<void(int index, int shown)> dragOut;
    // A tab's container colour (#528), invalid for none: a line of it along
    // the tab's bottom, as Firefox marks a container's tabs; dashed for a
    // temporary container (#634).
    std::function<QColor(int index)> containerColor;
    std::function<bool(int index)> containerTemporary;
    // A tab's group colour, invalid for none: a line of it along the tab's
    // top, as Chrome marks a group's tabs.
    std::function<QColor(int index)> groupColor;
    // In the sidebar: the group headers above a row, its indent, and whether
    // the tab itself shows (#736); told when the rows were laid out.
    struct Row {
        int above = 0, indent = 0;
        bool shown = true;
    };
    std::function<Row(int index)> rowOf;
    std::function<void()> laidOut;
    // Many tabs are being changed: Qt lays all of them out for each one, so
    // their looks wait until they are drawn (#1233).
    bool many = false;
    void clearMeasurements()
    {
        for (auto& sizes : m_manySize)
            sizes[0] = sizes[1] = QSize();
    }
    std::function<void(int index)> pressed; // a drag may begin
    // The tab a click closes with the tabs across the top, 0 for none (#930).
    uint64_t closedByPointer = 0;
    // Leaves this much room free after the bar, at once.
    std::function<void(int room)> setEnd;
    // Before that tab goes: the others keep their widths while the pointer
    // stays here, and the next one takes this one's, so that its cross comes
    // under the pointer. After the last tab of the row the others grow to
    // where it ended.
    void holdWidths(int index)
    {
        if (vertical() || !isTabVisible(index))
            return;
        // Qt tells nobody that the pointer left when what was under it, the
        // closed tab's cross, is gone: look now and then, too.
        m_heldTimer.start(250, this);
        std::vector<int> others;
        int next = -1, total = 0;
        for (int i = 0; i < count(); ++i) {
            if (i == index || !isTabVisible(i))
                continue;
            const int width = tabRect(i).width();
            m_held[tabData(i).toULongLong()] = width;
            total += width;
            if (tabText(i).isEmpty())
                continue; // pinned, its icon alone
            others.push_back(i);
            if (i > index && next < 0)
                next = i;
        }
        if (others.empty())
            return;
        auto held = [this](int i) -> int& { return m_held[tabData(i).toULongLong()]; };
        const int width = tabRect(index).width();
        held(index) = width; // until it's gone
        if (next < 0) {
            const int count = static_cast<int>(others.size());
            for (int i : others)
                held(i) += width / count;
            held(others.back()) += width % count;
            return;
        }
        total += width - std::exchange(held(next), width);
        // A row that got shorter than it is scrolled would be scrolled back.
        // From the end where it begins, left or right.
        const bool rightToLeft = isRightToLeft();
        const int scrolled = !isTabVisible(0) ? 0 : rightToLeft ? tabRect(0).right() + 1 - this->width() : -tabRect(0).left();
        if (scrolled <= 0)
            return;
        QStyleOption option;
        option.initFrom(this);
        int shown = this->width();
        for (auto arrow : { QStyle::SE_TabBarScrollLeftButton, QStyle::SE_TabBarScrollRightButton })
            if (const QRect rect = style()->subElementRect(arrow, &option, this); rect.isValid()) {
                if (const int start = rightToLeft ? this->width() - rect.right() - 1 : rect.left(); start > 0)
                    shown = std::min(shown, start);
            }
        if (others.back() != next) {
            held(others.back()) += std::max(0, scrolled + shown - total);
            return;
        }
        // The very last one has nothing after it: the bar ends where the
        // closed tab did.
        const int end = rightToLeft ? this->width() - tabRect(index).left() : tabRect(index).right() + 1;
        if (setEnd && shown > end)
            setEnd(m_cut += shown - end);
    }
    void releaseWidths()
    {
        m_heldTimer.stop();
        if (m_held.empty())
            return;
        m_held.clear();
        if (std::exchange(m_cut, 0) && setEnd)
            setEnd(0);
        setIconSize(iconSize()); // lays them out
        // Qt looks after its scrolling here.
        QResizeEvent same(size(), size());
        resizeEvent(&same);
    }
    // A tab can also be dragged out over the first row, where the pins are; and
    // Up and Down go through the rows (#1030). False: not here.
    std::function<bool()> outAbove;
    std::function<bool(QPoint global)> outBelow; // over the spaces' marks (#1360)
    std::function<void(int index)> rename;
    std::function<bool(bool down)> step;
    Row rowInfo(int index) const { return vertical() && rowOf ? rowOf(index) : Row(); }
    QRect rowRect(int index) const
    {
        const Row row = rowInfo(index);
        return tabRect(index).adjusted(row.indent, row.above, 0, 0);
    }
    // For a field over its title (#1359); none: it shows its icon alone.
    QRect titleRect(int index) const
    {
        if (index < 0 || compact() || !isTabVisible(index) || !rowInfo(index).shown || tabText(index).isEmpty())
            return {};
        const QRect row = rowRect(index);
        const auto* left = tabButton(index, LeftSide);
        const auto* right = tabButton(index, RightSide);
        const QRect title = row.adjusted(8 + (left ? left->width() : 0) + (tabIcon(index).isNull() ? 0 : iconSize().width() + 2), 3,
            right ? -right->width() - 6 : -4, -3);
        return vertical() ? title : QStyle::visualRect(layoutDirection(), row, title);
    }
    void setFrameImage(const std::string& bytes)
    {
        m_frame = QPixmap();
        if (!bytes.empty())
            m_frame.loadFromData(QByteArray::fromRawData(bytes.data(), bytes.size()));
        update();
    }
protected:
    void tabLayoutChange() override
    {
        QTabBar::tabLayoutChange();
        if (laidOut)
            laidOut();
    }
    // Qt scrolls to the selected tab while the bar is too short for its rows,
    // and back when it has grown, without laying them out again (#1238).
    void resizeEvent(QResizeEvent* event) override
    {
        QTabBar::resizeEvent(event);
        if (laidOut)
            laidOut();
    }
    void leaveEvent(QEvent* event) override
    {
        QTabBar::leaveEvent(event);
        releaseWidths();
    }
    void timerEvent(QTimerEvent* event) override
    {
        if (event->timerId() != m_heldTimer.timerId())
            QTabBar::timerEvent(event);
        else if (!rect().contains(mapFromGlobal(QCursor::pos())))
            releaseWidths();
    }
    // Keep QTabBar's scrolling, keyboard navigation, drag and close buttons.
    // West stacks the tabs, but each label should read horizontally.
    void initStyleOption(QStyleOptionTab* option, int index) const override
    {
        if (many)
            return;
        // Qt asks for every row, the hidden ones too, whenever it places their
        // buttons: without the text then, whose shaping took most of the time
        // that a window with many tabs needs to open (#1233). While a button
        // is held, Qt may draw the row it drags with this.
        if (vertical() && !m_painting && !(QGuiApplication::mouseButtons() & Qt::LeftButton)) {
            option->initFrom(this);
            option->rect = rowRect(index);
            option->shape = RoundedNorth;
            option->position = QStyleOptionTab::OnlyOneTab;
            option->iconSize = iconSize();
            if (const auto* button = tabButton(index, LeftSide))
                option->leftButtonSize = button->size();
            if (const auto* button = tabButton(index, RightSide))
                option->rightButtonSize = button->size();
            return;
        }
        QTabBar::initStyleOption(option, index);
        if (vertical()) {
            option->rect = rowRect(index);
            option->shape = RoundedNorth;
            option->position = QStyleOptionTab::OnlyOneTab;
            option->selectedPosition = QStyleOptionTab::NotAdjacent;
            const int space = option->rect.width() - 28 - option->rightButtonSize.width() - option->leftButtonSize.width()
                - (option->icon.isNull() ? 0 : iconSize().width() + 4);
            option->text = compact() ? QString() : fontMetrics().elidedText(tabText(index), Qt::ElideRight, std::max(0, space));
        }
    }
    QSize tabSizeHint(int index) const override
    {
        if (!vertical()) {
            if (const auto held = m_held.empty() ? m_held.end() : m_held.find(tabData(index).toULongLong()); held != m_held.end())
                return QSize(held->second, fontMetrics().height() + 16);
            const bool empty = tabText(index).isEmpty();
            // Without their looks one is like the other: measured once, since
            // Qt asks for all of them again after each new tab.
            QSize& known = m_manySize[empty][m_smallest];
            if (many && known.isValid())
                return known;
            auto size = QTabBar::tabSizeHint(index);
            if (!empty)
                size.setWidth(std::clamp(size.width(), 150, 240));
            size = size.expandedTo(QSize(0, fontMetrics().height() + 16));
            if (many)
                known = size;
            return size;
        }
        // As wide as the sidebar, which sets the bar's width.
        const Row row = rowInfo(index);
        return QSize(std::max(width(), 40), row.above + (row.shown ? std::max(34, fontMetrics().height() + 16) : 0));
    }
    // In the sidebar the wheel scrolls the sidebar, not the selected tab.
    void wheelEvent(QWheelEvent* event) override
    {
        if (vertical())
            event->ignore();
        else
            QTabBar::wheelEvent(event);
    }
    QSize minimumTabSizeHint(int index) const override
    {
        // Qt shortens the title even if we already know the minimum.
        if (many && !vertical() && m_held.empty()) {
            const auto known = m_manySize[tabText(index).isEmpty()][1];
            if (known.isValid())
                return known;
        }
        const QScopedValueRollback smallest(m_smallest, true); // it asks tabSizeHint
        return vertical() ? tabSizeHint(index) : QTabBar::minimumTabSizeHint(index);
    }
    void paintEvent(QPaintEvent* event) override
    {
        if (std::exchange(many, false)) {
            clearMeasurements();
            setIconSize(iconSize()); // lays them out
        }
        if (!m_frame.isNull()) {
            QPainter painter(this);
            painter.drawPixmap(width() - m_frame.width(), 0, m_frame);
        }
        if (vertical()) {
            // Each row has its own bounds. The normal north-facing paint
            // pass clips neighbours of the selected tab along the wrong axis.
            QPainter painter(this);
            const QScopedValueRollback painting(m_painting, true);
            for (int i = 0; i < count(); ++i) {
                if (!isTabVisible(i))
                    continue; // a pinned tab, in the sidebar's grid
                if (!rowInfo(i).shown)
                    continue; // only its group's header
                if (m_dragged && m_dragged->isVisible() && i == currentIndex()) {
                    placeDraggedButtons();
                    continue; // over the others (below)
                }
                const QRect row = rowRect(i);
                // Qt normally positions side buttons for rotated labels. Use
                // the same scrolled, horizontal row for paint and hit testing.
                for (auto side : { LeftSide, RightSide }) {
                    if (auto* button = tabButton(i, side)) {
                        int x = side == LeftSide ? row.left() + 4 : row.right() - button->width() - 4;
                        button->move(x, row.center().y() - button->height() / 2);
                    }
                }
                if (!event->rect().intersects(row))
                    continue;
                QStyleOptionTab option;
                initStyleOption(&option, i);
                style()->drawControl(QStyle::CE_TabBarTabShape, &option, &painter, this);
                drawRow(painter, option, i);
            }
        } else
            QTabBar::paintEvent(event);
        if (containerColor || groupColor) {
            QPainter painter(this);
            for (int i = 0; i < count(); ++i) {
                if (!isTabVisible(i) || !rowInfo(i).shown)
                    continue;
                const QRect tab = rowRect(i);
                if (const QColor color = containerColor ? containerColor(i) : QColor(); color.isValid()) {
                    if (containerTemporary && containerTemporary(i)) {
                        for (int x = tab.left() + 4; x < tab.right() - 4; x += 8)
                            painter.fillRect(QRect(x, tab.bottom() - 2, std::min(5, tab.right() - 4 - x), 3), color);
                    } else
                        painter.fillRect(QRect(tab.left() + 4, tab.bottom() - 2, tab.width() - 8, 3), color);
                }
                if (const QColor color = groupColor && !vertical() ? groupColor(i) : QColor(); color.isValid())
                    painter.fillRect(QRect(tab.left(), tab.top(), tab.width(), 3), color);
            }
        }
    }
    // Qt shows the tab that is dragged in a widget of its own, with a picture
    // that its style makes: in the sidebar that has no title (#1261). The row
    // is drawn there as here.
    void childEvent(QChildEvent* event) override
    {
        QTabBar::childEvent(event);
        auto* widget = event->type() == QEvent::ChildPolished ? qobject_cast<QWidget*>(event->child()) : nullptr;
        if (!widget || widget->metaObject() != &QWidget::staticMetaObject)
            return;
        for (int i = 0; i < count(); ++i)
            if (tabButton(i, LeftSide) == widget || tabButton(i, RightSide) == widget)
                return;
        m_dragged = widget;
        widget->installEventFilter(this);
    }
    bool eventFilter(QObject* object, QEvent* event) override
    {
        const int index = currentIndex();
        if (object != m_dragged || event->type() != QEvent::Paint || !vertical() || index < 0)
            return QTabBar::eventFilter(object, event);
        QPainter painter(m_dragged);
        painter.translate(-tabRect(index).topLeft());
        const QScopedValueRollback painting(m_painting, true);
        QStyleOptionTab option;
        initStyleOption(&option, index);
        style()->drawControl(QStyle::CE_TabBarTabShape, &option, &painter, this);
        drawRow(painter, option, index);
        return true;
    }
    // Its buttons go with it, over it.
    void placeDraggedButtons()
    {
        const int index = currentIndex();
        const QRect row = rowRect(index).translated(-tabRect(index).topLeft());
        for (auto side : { LeftSide, RightSide }) {
            auto* button = tabButton(index, side);
            if (!button)
                continue;
            const QPoint place(side == LeftSide ? row.left() + 4 : row.right() - button->width() - 4, row.center().y() - button->height() / 2);
            if (button->parentWidget() == m_dragged)
                button->move(place);
            else {
                button->move(m_dragged->pos() + place);
                button->raise();
            }
        }
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        m_pressed = event->button() == Qt::LeftButton ? tabAt(event->position().toPoint()) : -1;
        m_shown = currentIndex();
        m_pressedData = tabData(m_pressed);
        m_shownData = tabData(m_shown);
        if (m_pressed >= 0)
            m_grab = event->position().toPoint().y() - tabRect(m_pressed).top();
        setProperty("summitHeld", m_pressed >= 0);
        if (pressed)
            pressed(m_pressed);
        QTabBar::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        const int across = vertical() ? event->position().toPoint().x() : event->position().toPoint().y();
        const int extent = vertical() ? width() : height();
        const int slop = QApplication::startDragDistance() * 2;
        const bool above = vertical() && event->position().toPoint().y() < -slop && outAbove && outAbove();
        const bool below = vertical() && outBelow && outBelow(event->globalPosition().toPoint());
        if (m_pressed >= 0 && (event->buttons() & Qt::LeftButton) && dragOut && (across > extent + slop || across < -slop || above || below)) {
            m_pressed = -1;
            setProperty("summitHeld", false);
            QMouseEvent release(QEvent::MouseButtonRelease, event->position(), event->globalPosition(), Qt::LeftButton,
                Qt::NoButton, event->modifiers());
            QTabBar::mouseReleaseEvent(&release);
            // (The drag may have moved it along the strip first.)
            const int index = indexOfData(m_pressedData);
            if (index >= 0)
                dragOut(index, m_shown < 0 ? -1 : indexOfData(m_shownData));
            return;
        }
        if (!vertical() || !(event->buttons() & Qt::LeftButton) || currentIndex() < 0) {
            QTabBar::mouseMoveEvent(event);
            return;
        }
        // Past the first or the last row, the tab stays there: Qt would leave
        // it at the row before.
        const auto top = [this, y = event->position().toPoint().y()] {
            return std::clamp(y - m_grab, 0, std::max(0, height() - tabRect(currentIndex()).height()));
        };
        QMouseEvent inside(event->type(), QPointF(event->position().x(), top() + m_grab), event->globalPosition(), event->button(),
            event->buttons(), event->modifiers(), event->pointingDevice());
        QTabBar::mouseMoveEvent(&inside);
        // Qt places the dragged tab while it paints, which this class does
        // itself in the sidebar.
        if (m_dragged && m_dragged->isVisible() && currentIndex() >= 0) {
            m_dragged->setGeometry(QRect(QPoint(0, top()), tabRect(currentIndex()).size()));
            placeDraggedButtons();
        }
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_F2 && !event->modifiers() && rename && currentIndex() >= 0)
            return rename(currentIndex());
        const bool down = event->key() == Qt::Key_Down;
        if ((!down && event->key() != Qt::Key_Up) || (event->modifiers() & ~Qt::KeypadModifier) || !step || !step(down))
            QTabBar::keyPressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        m_pressed = -1;
        setProperty("summitHeld", false);
        // A middle click closes the tab (a pinned one as Preferences say, #632).
        if (event->button() == Qt::MiddleButton) {
            if (const int index = tabAt(event->position().toPoint()); index >= 0) {
                Q_EMIT tabCloseRequested(index);
                return;
            }
        }
        QTabBar::mouseReleaseEvent(event);
    }
private:
    int indexOfData(const QVariant& data) const
    {
        for (int i = 0; i < count(); ++i)
            if (tabData(i) == data)
                return i;
        return -1;
    }
    // A row's icon and title, side by side at its left: the style's own label
    // is centred, which hides the groups' indent, and in the tab's whole
    // height, the headers above it included.
    void drawRow(QPainter& painter, const QStyleOptionTab& option, int index) const
    {
        QRect place = option.rect.adjusted(8 + (option.leftButtonSize.width() > 0 ? option.leftButtonSize.width() : 0), 0,
            -(option.rightButtonSize.width() > 0 ? option.rightButtonSize.width() + 8 : 8), 0);
        if (!option.icon.isNull()) {
            const QSize size = option.iconSize;
            const int left = compact() ? option.rect.center().x() - size.width() / 2 : place.left();
            option.icon.paint(&painter, QRect(QPoint(left, place.center().y() - size.height() / 2), size), Qt::AlignCenter,
                option.state & QStyle::State_Enabled ? QIcon::Normal : QIcon::Disabled);
            place.setLeft(place.left() + size.width() + 6);
        }
        const QColor color = tabTextColor(index);
        painter.setPen(color.isValid() ? color : option.palette.color(foregroundRole()));
        painter.drawText(place, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, option.text);
        if (option.state & QStyle::State_HasFocus) {
            QStyleOptionFocusRect focus;
            focus.initFrom(this);
            focus.rect = option.rect.adjusted(3, 3, -3, -3);
            style()->drawPrimitive(QStyle::PE_FrameFocusRect, &focus, &painter, this);
        }
    }

    QPixmap m_frame;
    QPointer<QWidget> m_dragged;
    bool m_painting = false;
    bool m_compact = false;
    std::map<qulonglong, int> m_held; // by tab id (holdWidths)
    QBasicTimer m_heldTimer;
    int m_cut = 0; // the room after the bar
    // While many: a tab with a title and one without, each its usual size and
    // its smallest.
    mutable QSize m_manySize[2][2];
    mutable bool m_smallest = false;
    int m_pressed = -1, m_shown = -1, m_grab = 0;
    QVariant m_pressedData, m_shownData;
};

// The vertical tabs' sidebar's widths (points): collapsed, the expanded
// one's range and default, and the edge drag that collapses or expands it.
constexpr int kCollapsedTabWidth = 64;
constexpr int kMinimumTabWidth = 150;
constexpr int kMaximumTabWidth = 480;
constexpr int kDefaultTabWidth = 220;
constexpr int kCollapseTabWidth = 120;

// The sidebar's inner edge: a splitter handle's drag sizes the sidebar
// (BrowserWindow::tabEdgeDragged), and its line separates it from the page.
class SidebarEdge final : public QWidget {
public:
    SidebarEdge(BrowserWindow* window, QWidget* sidebar, QWidget* parent)
        : QWidget(parent)
        , m_window(window)
        , m_sidebar(sidebar)
    {
        setCursor(Qt::SplitHCursor);
        setFixedWidth(4);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        QColor line = palette().color(QPalette::WindowText);
        line.setAlphaF(m_dragging ? 0.35 : 0.15);
        painter.fillRect(QRect(Browser::shared().sidebarOnRight() ? width() - 1 : 0, 0, 1, height()), line);
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton)
            return QWidget::mousePressEvent(event);
        m_dragging = true;
        update();
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!m_dragging)
            return;
        const int left = m_sidebar->mapToGlobal(QPoint(0, 0)).x(), at = static_cast<int>(event->globalPosition().x());
        m_window->tabEdgeDragged(Browser::shared().sidebarOnRight() ? left + m_sidebar->width() - at : at - left);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (!m_dragging || event->button() != Qt::LeftButton)
            return;
        m_dragging = false;
        update();
        m_window->tabEdgeReleased();
    }
private:
    BrowserWindow* m_window;
    QWidget* m_sidebar;
    bool m_dragging = false;
};

// The sidebar header's toggle: the theme's sidebar icon, else one drawn in
// the text colour (a rounded rectangle with a line near its left side).
QIcon SidebarIcon(const QColor& color, bool right)
{
    const auto facing = [right](const QIcon& icon) {
        if (!right)
            return icon;
        QIcon turned;
        for (const int size : { 16, 22, 32, 44, 64 })
            turned.addPixmap(icon.pixmap(size).transformed(QTransform::fromScale(-1, 1)));
        return turned;
    };
    for (const char* name : { "sidebar-show", "sidebar-show-symbolic", "view-split-left-right" }) {
        QIcon icon = QIcon::fromTheme(QString::fromLatin1(name));
        if (!icon.isNull())
            return facing(icon);
    }
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 2.5));
    painter.drawRoundedRect(QRectF(4, 6, 24, 20), 4, 4);
    painter.drawLine(QPointF(12, 6), QPointF(12, 26));
    painter.end();
    return facing(QIcon(pixmap));
}

// A tab's drag from the strip: "window:tab".
constexpr auto kTabMime = "application/x-summit-tab";
// A bookmarks bar button's drag: its bookmark's id.
constexpr auto kBookmarkMime = "application/x-summit-bookmark";

namespace {

void FillBookmarkMenuLive(QMenu*, int64_t id, BrowserWindow*, const std::function<void(const std::string&)>& open,
    const std::function<void(int64_t)>& openAll);

Browser& browser()
{
    return Browser::shared();
}

class AddressField final : public QLineEdit {
public:
    explicit AddressField(QWidget* parent)
        : QLineEdit(parent)
    {
        using namespace summit::ui;
        const QImage image(reinterpret_cast<const uchar*>(robotPixels.data()), robotSize, robotSize, QImage::Format_ARGB32);
        robot->setPixmap(QPixmap::fromImage(image));
        robot->setFixedSize(robotSize, robotSize);
        robot->setAccessibleName(QStringLiteral("Remote control"));
        robot->hide();
    }

    QLabel* robot = new QLabel(this);
    QAction* padlock = nullptr; // before it, while it shows

    void placeRobot()
    {
        if (robot->parentWidget() != this)
            return;
        // (The room QLineEdit gives an action.)
        const int before = padlock && padlock->isVisible() ? style()->pixelMetric(QStyle::PM_LineEditIconSize, nullptr, this) + 10 : 0;
        robot->move(11 + before, (height() - robot->height()) / 2);
    }

private:
    // What is left of the address where the field is too narrow for its host
    // (#1332). text(), which screen readers have too, stays the whole address.
    // False: the field paints as ever.
    bool paintShort()
    {
        QStyleOptionFrame panel;
        initStyleOption(&panel);
        QRect room = style()->subElementRect(QStyle::SE_LineEditContents, &panel, this).marginsRemoved(textMargins()).adjusted(2, 0, -2, 0);
        // Between the actions' icons, as far from them as QLineEdit's text.
        for (const auto* icon : findChildren<QToolButton*>(Qt::FindDirectChildrenOnly)) {
            if (!icon->isVisible())
                continue;
            const int taken = icon->width() + style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, this) / 4;
            if (icon->geometry().center().x() < width() / 2)
                room.setLeft(room.left() + taken);
            else
                room.setRight(room.right() - taken);
        }
        const std::string address = text().toStdString();
        const auto shown = summit::AddressForRoom(address, [&](std::string_view part) {
            return fontMetrics().horizontalAdvance(QString::fromUtf8(part.data(), qsizetype(part.size()))) <= room.width();
        });
        if (shown == address)
            return false;
        QPainter painter(this);
        style()->drawPrimitive(QStyle::PE_PanelLineEdit, &panel, &painter, this);
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(room, int(QStyle::visualAlignment(layoutDirection(), Qt::AlignLeft)) | Qt::AlignVCenter | Qt::TextSingleLine, QString::fromStdString(shown));
        return true;
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLineEdit::resizeEvent(event);
        placeRobot();
    }

    void paintEvent(QPaintEvent* event) override
    {
        if (hasFocus() || !paintShort())
            QLineEdit::paintEvent(event);
        if (robot->isHidden() || robot->parentWidget() != this)
            return;
        // Leave the theme's field colour and focus ring in place.
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath field;
        field.addRoundedRect(rect().adjusted(2, 2, -2, -2), 13, 13);
        painter.setClipPath(field);
        painter.setPen(QPen(QColor(255, 159, 10, 51), 8));
        for (int x = -height(); x < width(); x += 23)
            painter.drawLine(x, height(), x + height(), 0);
    }
};

// The address field's key: the theme's, else a key drawn in the text color
// (desktops without an icon theme that has one).
QIcon PasswordIcon(const QColor& color)
{
    QIcon icon = QIcon::fromTheme(QStringLiteral("dialog-password"));
    if (!icon.isNull())
        return icon;
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawEllipse(QPointF(10, 16), 6, 6);
    painter.drawLine(QPointF(16, 16), QPointF(28, 16));
    painter.drawLine(QPointF(24, 16), QPointF(24, 21));
    painter.drawLine(QPointF(28, 16), QPointF(28, 21));
    return QIcon(pixmap);
}

// An open padlock, in the same way.
QIcon InsecureIcon(const QColor& color)
{
    QIcon icon = QIcon::fromTheme(QStringLiteral("object-unlocked"));
    if (!icon.isNull())
        return icon;
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawArc(QRectF(9, 3, 12, 14), 10 * 16, 170 * 16);
    painter.drawLine(QPointF(9, 10), QPointF(9, 15));
    painter.setBrush(color);
    painter.drawRoundedRect(QRectF(6, 15, 20, 13), 2, 2);
    return QIcon(pixmap);
}

QString qt(const std::string& text)
{
    return QString::fromStdString(text);
}

QIcon iconFor(const summit::desktop::Icon& icon)
{
    if (icon.empty())
        return {};
    QImage image(icon.pixels.data(), icon.width, icon.height, icon.stride, QImage::Format_ARGB32_Premultiplied);
    return QIcon(QPixmap::fromImage(image.copy()));
}

} // namespace

// A tab's icon (#632): faded (grey, half opacity) while the tab has no page,
// with a red dot at its top right while a pinned tab has unread items.
QIcon TabIcon(const summit::desktop::Icon& icon, bool faded, bool unread)
{
    // A site without an icon still shows its unread mark: the dot alone.
    if (icon.empty() && !unread)
        return {};
    // The same icon again is the same QIcon: the tab bar then has nothing to
    // lay out, and hundreds of pinned tabs are drawn from few of them.
    static QHash<size_t, QIcon> made;
    const size_t key = qHashMulti(0, qHashBits(icon.pixels.data(), icon.pixels.size()), icon.width, icon.height, icon.stride, faded, unread);
    if (const auto found = made.constFind(key); found != made.constEnd())
        return *found;
    if (made.size() >= 512)
        made.clear();
    QImage image = icon.empty() ? QImage(32, 32, QImage::Format_ARGB32_Premultiplied)
        : QImage(icon.pixels.data(), icon.width, icon.height, icon.stride, QImage::Format_ARGB32_Premultiplied).copy();
    if (icon.empty())
        image.fill(Qt::transparent);
    if (faded) {
        for (int y = 0; y < image.height(); ++y) {
            auto* pixel = reinterpret_cast<uint8_t*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x, pixel += 4) {
                const auto grey = static_cast<uint8_t>((0.11 * pixel[0] + 0.59 * pixel[1] + 0.3 * pixel[2]) * 0.45);
                pixel[0] = pixel[1] = pixel[2] = grey;
                pixel[3] = static_cast<uint8_t>(pixel[3] * 0.45);
            }
        }
    }
    if (unread) {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0xe0, 0x1b, 0x24));
        const double radius = std::max(image.width(), image.height()) * 0.22;
        painter.drawEllipse(QPointF(image.width() - radius - 0.5, radius + 0.5), radius, radius);
    }
    return *made.insert(key, QIcon(QPixmap::fromImage(image)));
}

// An icon in one colour (its own without `ink`), and faded.
QIcon InkedIcon(const QIcon& icon, const QSize& size, double ratio, const QColor& ink, double opacity)
{
    QPixmap inked = icon.pixmap(size, ratio);
    QPainter painter(&inked);
    if (ink.isValid()) {
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(inked.rect(), ink);
    }
    painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    painter.fillRect(inked.rect(), QColor::fromRgbF(0, 0, 0, opacity));
    return QIcon(inked);
}

namespace {

// The background of the tabs across the top: "tabStrip" in the style sheet.
QColor StripBackground(const QPalette& palette)
{
    const QColor window = palette.color(QPalette::Window);
    auto part = [](int from, int to) { return from + (to - from) * 32 / 255; };
    return QColor(part(window.red(), 99), part(window.green(), 130), part(window.blue(), 150));
}

QString permissionQuestion(const PermissionPrompt& prompt)
{
    if (!prompt.question.empty())
        return qt(prompt.question);
    QStringList what;
    for (auto& permission : prompt.permissions) {
        what << (permission == "geolocation" ? QStringLiteral("know your location")
            : permission == "notifications" ? QStringLiteral("show notifications")
            : permission == "camera" ? QStringLiteral("use your camera")
            : permission == "microphone" ? QStringLiteral("use your microphone")
            : permission == "screen" ? QStringLiteral("share your screen")
            : permission == "clipboard" ? QStringLiteral("read your clipboard")
            : permission == "local-network" ? QStringLiteral("connect to devices on your local network")
            : permission == "loopback-network" ? QStringLiteral("connect to servers on this computer")
            : qt(permission));
    }
    QString list = what.size() > 1 ? what.mid(0, what.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" and ") + what.last() : what.value(0);
    return QStringLiteral("Allow %1 to %2?").arg(qt(prompt.site), list);
}

constexpr const char* kTabId = "summitTabId";

// Where the line of a loading page is: without a height of its own, so the
// line lies over what follows and the page keeps its size. In the layout, the
// line made every page lay itself out again as it began and as it ended to load.
class LoadingLinePlace final : public QWidget {
public:
    LoadingLinePlace(QWidget* line, QWidget* parent)
        : QWidget(parent)
        , m_line(line)
    {
        setFixedHeight(0);
        m_line->setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void moveEvent(QMoveEvent*) override { place(); }
    void resizeEvent(QResizeEvent*) override { place(); }

private:
    void place()
    {
        m_line->setGeometry(x(), y(), width(), 2);
        m_line->raise();
    }

    QWidget* m_line;
};

} // namespace

// A key press as an extension command's keys (Ctrl is Command, Alt is
// Control, as Linux browsers read the commands API's "Ctrl" and "Alt").
std::optional<summit::ExtensionShortcutKeys> ExtensionKeys(const QKeyEvent& event)
{
    using Keys = summit::ExtensionShortcutKeys;
    unsigned modifiers = 0;
    if (event.modifiers() & Qt::ControlModifier)
        modifiers |= Keys::Command;
    if (event.modifiers() & Qt::AltModifier)
        modifiers |= Keys::Control;
    if (event.modifiers() & Qt::ShiftModifier)
        modifiers |= Keys::Shift;
    const int code = event.key();
    unsigned key = 0;
    if (code >= Qt::Key_A && code <= Qt::Key_Z)
        key = 'a' + (code - Qt::Key_A);
    else if (code >= Qt::Key_0 && code <= Qt::Key_9)
        key = '0' + (code - Qt::Key_0);
    else if (code == Qt::Key_Comma || code == Qt::Key_Period || code == Qt::Key_Space)
        key = code == Qt::Key_Comma ? ',' : code == Qt::Key_Period ? '.' : ' ';
    else if (code >= Qt::Key_F1 && code <= Qt::Key_F19)
        key = Keys::F1 + (code - Qt::Key_F1);
    else {
        static const std::pair<int, unsigned> special[] = {
            { Qt::Key_Insert, Keys::Insert }, { Qt::Key_Delete, Keys::Delete }, { Qt::Key_Home, Keys::Home },
            { Qt::Key_End, Keys::End }, { Qt::Key_PageUp, Keys::PageUp }, { Qt::Key_PageDown, Keys::PageDown },
            { Qt::Key_Up, Keys::Up }, { Qt::Key_Down, Keys::Down }, { Qt::Key_Left, Keys::Left }, { Qt::Key_Right, Keys::Right },
            { Qt::Key_MediaNext, Keys::MediaNextTrack }, { Qt::Key_MediaPlay, Keys::MediaPlayPause },
            { Qt::Key_MediaTogglePlayPause, Keys::MediaPlayPause }, { Qt::Key_MediaPause, Keys::MediaPlayPause },
            { Qt::Key_MediaPrevious, Keys::MediaPrevTrack }, { Qt::Key_MediaStop, Keys::MediaStop },
        };
        for (auto [qtKey, ours] : special) {
            if (code == qtKey)
                key = ours;
        }
        // Qt's codes of characters are their Unicode ones.
        if (!key && code < Qt::Key_Escape)
            key = summit::ShortcutKeyByPlace(event.nativeScanCode(), char32_t(code), modifiers);
    }
    // Media keys work alone; the others need Ctrl or Alt.
    if (!key || (key < Keys::MediaNextTrack && !(modifiers & (Keys::Command | Keys::Control))))
        return std::nullopt;
    return Keys { key, modifiers };
}

namespace {

// Extensions' keyboard commands (commands API), for every window: key presses
// no menu action took (their keys are never Summit's own), before the page or
// a field gets them.
class ExtensionShortcutFilter final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::WindowDeactivate) {
            // Qt can deactivate a window after closeEvent detached the model.
            if (auto* window = qobject_cast<BrowserWindow*>(object); window && window->windowIfOpen())
                window->window().endCycle(true);
        }
        if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease && event->type() != QEvent::ShortcutOverride)
            return QObject::eventFilter(object, event);
        auto* window = qobject_cast<BrowserWindow*>(QApplication::activeWindow());
        if (!window || !window->windowIfOpen()) return false;
        auto* key = static_cast<QKeyEvent*>(event);
        if (event->type() == QEvent::KeyRelease && key->key() == Qt::Key_Control && !key->isAutoRepeat())
            return window->window().endCycle(false);
        if ((key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) && window->window().cyclesTabs(key->modifiers() & Qt::ShiftModifier)
            && (key->modifiers() & ~Qt::ShiftModifier) == Qt::ControlModifier) {
            if (event->type() == QEvent::ShortcutOverride) { event->accept(); return true; }
            if (event->type() == QEvent::KeyPress) return window->window().cycleTab(key->modifiers() & Qt::ShiftModifier);
        }
        // Where + is on the key of = (the one before Backspace), Ctrl+Shift+= is
        // Zoom In's Ctrl++ too. A command that has Ctrl+Shift+= as its keys gets
        // it (#1373).
        constexpr quint32 kEqualKey = 21;
        if (event->type() != QEvent::KeyRelease && key->key() == Qt::Key_Plus && key->nativeScanCode() == kEqualKey
            && key->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) {
            if (const auto command = summit::shortcuts::CommandWith(browser().profile().shortcuts, "Mod+Shift+="); !command.empty()) {
                if (event->type() == QEvent::KeyPress)
                    window->runShiftedEqual(command);
                event->accept();
                return true;
            }
        }
        // Find, Save, Print and the like: the page first (#1224), but not for
        // the keys of an extension.
        if (event->type() == QEvent::ShortcutOverride && object == QApplication::focusWidget()) {
            const auto keys = ExtensionKeys(*key);
            if (!(keys && browser().extensions().hasShortcut(*keys)) && window->offerKey(*key)) {
                event->accept();
                return true;
            }
        }
        // Qt can take keys with Shift for those without it: on a French keyboard,
        // whose digits need Shift, Ctrl+Shift+8 for Summit's Ctrl+8. The
        // extension that has such keys gets them; Summit's own, such as KDE's
        // Ctrl+Shift+, for its settings, are never an extension's.
        if (event->type() == QEvent::ShortcutOverride && (key->modifiers() & Qt::ShiftModifier) && !window->window().isTor()) {
            if (const auto keys = ExtensionKeys(*key); keys && browser().extensions().hasShortcut(*keys)) { event->accept(); return true; }
        }
        if (event->type() != QEvent::KeyPress) return false;
        if (key->key() == Qt::Key_Escape && window->window().endCycle(true)) return true;
        if (window->switcherKey(key->key())) return true;
        auto keys = ExtensionKeys(*key);
        if (!keys)
            return false;
        if (browser().extensions().handleShortcut(*keys, window->window()))
            return true;
        const auto tab = key->key() < Qt::Key_0 || key->key() > Qt::Key_9 ? summit::TabOfShortcut(*keys) : 0;
        if (tab)
            window->window().selectNumber(int(tab));
        return tab != 0;
    }
};

} // namespace

BrowserWindow::BrowserWindow(bool isPrivate, bool tor)
{
    setAttribute(Qt::WA_DeleteOnClose);
    m_model = &browser().newWindow(isPrivate, this, tor);
    isPrivate = m_model->isPrivate();
    // One filter for every window.
    static auto* shortcuts = [] {
        auto* filter = new ExtensionShortcutFilter(qApp);
        qApp->installEventFilter(filter);
        return filter;
    }();
    (void)shortcuts;
    setFrame(m_model->frame());
    setWindowIcon(QIcon::fromTheme(QStringLiteral("works.airos.Summit")));

    // Keep the strip above navigation, including when the bookmarks bar
    // is shown. Its contents move to the sidebar in vertical mode.
    auto* strip = addToolBar(QStringLiteral("Tabs"));
    strip->setObjectName(QStringLiteral("tabStrip"));
    strip->setMovable(false);
    strip->setFloatable(false);
    strip->setContextMenuPolicy(Qt::PreventContextMenu);
    addToolBarBreak();
    m_toolbar = addToolBar(QStringLiteral("Navigation"));
    m_toolbar->setObjectName(QStringLiteral("navigation"));
    m_toolbar->setMovable(false);
    m_toolbar->setIconSize(QSize(19, 19));
    m_toolbar->setFloatable(false);
    m_toolbar->setContextMenuPolicy(Qt::PreventContextMenu);
    addToolBarBreak();
    m_bookmarksBar = addToolBar(QStringLiteral("Bookmarks Bar"));
    m_bookmarksBar->setObjectName(QStringLiteral("bookmarks-bar"));
    m_bookmarksBar->setMovable(false);
    m_bookmarksBar->setFloatable(false);
    m_bookmarksBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_bookmarksBar->setIconSize(QSize(16, 16));
    m_bookmarksBar->setContextMenuPolicy(Qt::CustomContextMenu);
    m_bookmarksBar->setAcceptDrops(true);
    m_bookmarksBar->installEventFilter(this);
    m_barMark = new QWidget(m_bookmarksBar);
    m_barMark->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_barMark->setAutoFillBackground(true);
    m_barMark->hide();
    // The secondary button: the bookmark's or folder's menu, as air/OS's.
    connect(m_bookmarksBar, &QToolBar::customContextMenuRequested, this, [this](const QPoint& where) {
        QAction* action = m_bookmarksBar->actionAt(where);
        showBookmarkMenu(action ? action->data().toLongLong() : 0, m_bookmarksBar->mapToGlobal(where));
    });

    auto* field = new AddressField(this);
    m_address = field;
    m_remoteControl = field->robot;
    m_address->setPlaceholderText(QStringLiteral("Search or enter an address"));
    // An input method is not to learn from a private window.
    if (m_model->isPrivate())
        m_address->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    m_address->setAccessibleName(QStringLiteral("Address and search"));
    m_address->setMinimumWidth(110);
    m_address->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_address->setClearButtonEnabled(false);
    m_address->installEventFilter(this);
    m_address->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_address, &QLineEdit::customContextMenuRequested, this, [this](QPoint point) {
        auto* menu = m_address->createStandardContextMenu();
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addSeparator();
        menu->addAction(QStringLiteral("Paste and Go"), this, [this] {
            const QString text = QApplication::clipboard()->text().trimmed();
            if (text.isEmpty() || text.contains('\n') || text.contains('\r') || text.contains(QChar::Null)) return;
            hideSuggestions();
            const auto url = summit::WebActionURL(text.toStdString());
            if (url.empty()) {
                m_address->setFocus();
                m_editingAddress = true;
                m_address->setText(text);
                m_typed = text;
            } else {
                m_editingAddress = false;
                m_model->goResolved(url);
                if (auto* tab = selectedTab(); tab && pageWidget(*tab)) pageWidget(*tab)->setFocus();
            }
        });
        menu->addAction(QStringLiteral("Add Search Engine…"), this, [this] { addSearchEngine(); })
            ->setEnabled(browser().canAddSearchEngine(selectedTab()));
        menu->popup(m_address->mapToGlobal(point));
    });
    m_passwords = m_address->addAction(PasswordIcon(palette().color(QPalette::Text)), QLineEdit::TrailingPosition);
    m_passwords->setToolTip(QStringLiteral("Fill a Saved Password"));
    m_passwords->setVisible(false);
    connect(m_passwords, &QAction::triggered, this, [this] { showPasswordMenu(); });
    m_insecure = m_address->addAction(InsecureIcon(palette().color(QPalette::Text)), QLineEdit::LeadingPosition);
    static_cast<AddressField*>(m_address)->padlock = m_insecure;
    m_insecure->setText(QStringLiteral("Not secure"));
    m_insecure->setToolTip(QStringLiteral("Not secure: others on the network can see and change this page"));
    m_insecure->setVisible(false);
    connect(m_insecure, &QAction::triggered, this, [this] { m_shield->click(); });

    buildActions();
    m_toolbar->addSeparator();
    buildShieldButton();
    // The selected tab's container (#528), before the address as Firefox
    // shows it in the address bar.
    m_containerChip = new QLabel(m_toolbar);
    m_containerChip->setVisible(false);
    m_containerChipAction = m_toolbar->addWidget(m_containerChip);
    m_containerChipAction->setVisible(false);
    m_siteChip = new QLabel(m_toolbar);
    m_siteChipAction = m_toolbar->addWidget(m_siteChip);
    m_siteChipAction->setVisible(false);
    m_addressAction = m_toolbar->addWidget(m_address);
    m_toolbar->addAction(m_bookmark);
    m_toolbar->addSeparator();
    auto actionBar = [](QWidget* parent) {
        auto* bar = new QWidget(parent);
        auto* row = new QHBoxLayout(bar);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(0);
        row->setAlignment(Qt::AlignLeft);
        return bar;
    };
    m_actionBar = actionBar(m_toolbar);
    m_toolbar->addWidget(m_actionBar);
    m_actionMenuButton = new QToolButton(m_toolbar);
    m_actionMenuButton->setIcon(navigationIcon(NavigationIcon::More));
    m_actionMenuButton->setText(QStringLiteral("Extension actions"));
    m_actionMenuButton->setToolTip(QStringLiteral("Extension actions"));
    m_actionMenuButton->setPopupMode(QToolButton::InstantPopup);
    m_actionMenuButton->setMenu(new QMenu(m_actionMenuButton));
    m_actionMenu = m_toolbar->addWidget(m_actionMenuButton);
    m_actionMenu->setVisible(false);
    // Reader view, shown for pages with an article.
    m_reader = new QAction(navigationIcon(NavigationIcon::Reader),
        QStringLiteral("Show Reader View"), this);
    m_reader->setCheckable(true);
    m_reader->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R));
    m_reader->setShortcutContext(Qt::WindowShortcut);
    connect(m_reader, &QAction::triggered, this, [this] {
        auto* tab = selectedTab();
        if (!tab)
            return;
        QPointer<BrowserWindow> self(this);
        browser().extensions().toggleReader(*tab, [self](const std::string& error) {
            if (self && !error.empty())
                self->showNotice(qt(error));
        });
        updateToolbar();
    });
    addAction(m_reader);
    m_onion = new QAction(QStringLiteral(".onion"), this);
    connect(m_onion, &QAction::triggered, this, [this] {
        if (auto* tab = selectedTab())
            browser().openOnionLocation(*tab);
    });
    m_onion->setVisible(false);
    m_feedButton = new QToolButton(m_toolbar);
    m_feedButton->setAutoRaise(true);
    {
        QIcon icon = QIcon::fromTheme(QStringLiteral("application-rss+xml"), QIcon::fromTheme(QStringLiteral("application-rss+xml-symbolic")));
        m_feedButton->setIcon(icon);
        m_feedButton->setText(QStringLiteral("Feed"));
        m_feedButton->setToolButtonStyle(icon.isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    }
    connect(m_feedButton, &QToolButton::clicked, this, [this] {
        auto* tab = selectedTab();
        if (!tab)
            return;
        auto links = browser().feeds().links(*tab);
        if (links.size() == 1) {
            browser().feeds().openPreview(*tab, links.front().url);
            return;
        }
        if (links.empty())
            return;
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addSection(QStringLiteral("Feeds of This Page"));
        for (const auto& link : links) {
            QString label = QString::fromStdString(link.title.empty() ? link.url : link.title);
            if (label.size() > 80)
                label = label.left(77) + QStringLiteral("…");
            auto* action = menu->addAction(label);
            action->setCheckable(true);
            action->setChecked(browser().feeds().follows(link.url));
            const std::string url = link.url;
            connect(action, &QAction::triggered, this, [this, url] {
                if (auto* tab = selectedTab())
                    browser().feeds().openPreview(*tab, url);
            });
        }
        const QWidget* anchor = m_feedButton->isVisible() ? static_cast<QWidget*>(m_feedButton) : m_address;
        menu->popup(anchor->mapToGlobal(QPoint(0, anchor->height())));
    });
    m_feedAction = m_toolbar->addWidget(m_feedButton);
    m_feedAction->setVisible(false);
    m_profileLabel = new QLabel(m_toolbar);
    m_profileLabelAction = m_toolbar->addWidget(m_profileLabel);
    m_profileLabelAction->setVisible(false);
    profilesChanged();
    // An MCP client in control of the tab (#648): Stop ends its session.
    m_stopAgent = m_toolbar->addAction(QIcon::fromTheme(QStringLiteral("process-stop")), QStringLiteral("Stop"));
    m_stopAgent->setVisible(false);
    connect(m_stopAgent, &QAction::triggered, this, [this] {
        if (!m_agentSession.empty())
            browser().mcp().stop(m_agentSession);
    });
    if (auto* button = qobject_cast<QToolButton*>(m_toolbar->widgetForAction(m_stopAgent)))
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    // Translation (#334): shown for a page in another language.
    m_translateButton = new QToolButton(m_toolbar);
    m_translateButton->setAutoRaise(true);
    m_translateButton->setCheckable(true);
    {
        QIcon icon = QIcon::fromTheme(QStringLiteral("languages"), QIcon::fromTheme(QStringLiteral("preferences-desktop-locale")));
        m_translateButton->setIcon(icon);
        m_translateButton->setText(QStringLiteral("Translate"));
        m_translateButton->setToolButtonStyle(icon.isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    }
    connect(m_translateButton, &QToolButton::clicked, this, [this] { showTranslateMenu(); });
    m_translateAction = m_toolbar->addWidget(m_translateButton);
    m_translateAction->setVisible(false);
    m_captureButton = new QToolButton(m_toolbar);
    m_captureButton->setAutoRaise(true);
    m_captureButton->setPopupMode(QToolButton::InstantPopup);
    m_captureButton->setMenu(new QMenu(m_captureButton));
    m_captureAction = m_toolbar->addWidget(m_captureButton);
    m_captureAction->setVisible(false);
    m_toolbar->addAction(m_reader);
    m_toolbar->addAction(m_onion);
    // An off-the-record tab (#345): its mark, whose menu names the site and
    // ends the visit (as air/OS's address-field indicator).
    m_otrButton = new QToolButton(m_toolbar);
    m_otrButton->setText(QStringLiteral("Off the Record"));
    m_otrButton->setAutoRaise(true);
    m_otrButton->setPopupMode(QToolButton::InstantPopup);
    m_otrButton->setMenu(new QMenu(m_otrButton));
    m_otrButton->setStyleSheet(QStringLiteral("QToolButton { color: palette(highlight); font-weight: bold; }"));
    m_otrAction = m_toolbar->addWidget(m_otrButton);
    m_otrAction->setVisible(false);
    // The VPN button (#333).
    m_vpnButton = new QToolButton(m_toolbar);
    m_vpnButton->setAutoRaise(true);
    m_vpnButton->setPopupMode(QToolButton::InstantPopup);
    m_vpnButton->setMenu(new QMenu(m_vpnButton));
    connect(m_vpnButton->menu(), &QMenu::aboutToShow, this, [this] { fillVpnMenu(); });
    m_vpnAction = m_toolbar->addWidget(m_vpnButton);
    vpnChanged(browser().vpn().state());
    // Page Tweaks (#637) and what other tabs play (#646).
    buildTweaksButton();
    buildMediaButton();
    m_downloadsButton = new QToolButton(m_toolbar);
    m_downloadsButton->setIcon(navigationIcon(NavigationIcon::Download));
    m_downloadsButton->setToolTip(QStringLiteral("Downloads"));
    m_downloadsButton->setAutoRaise(true);
    connect(m_downloadsButton, &QToolButton::clicked, this, [this] { showDownloads(); });
    m_downloadsAction = m_toolbar->addWidget(m_downloadsButton);
    m_downloadsAction->setVisible(!browser().downloads().items().empty());

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_tabBar = new ThemeTabBar(central);
    m_tabBar->setMovable(true);
    m_tabBar->setDocumentMode(true);
    m_tabBar->setExpanding(false);
    m_tabBar->setElideMode(Qt::ElideRight);
    m_tabBar->setUsesScrollButtons(true);
    m_tabBar->setSelectionBehaviorOnRemove(QTabBar::SelectRightTab);
    m_tabRow = new QWidget(strip);
    m_tabRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* tabRow = new QHBoxLayout(m_tabRow);
    tabRow->setContentsMargins(6, 4, 6, 4);
    tabRow->setSpacing(3);
    tabRow->addWidget(m_tabBar, 1);
    m_tabRowEnd = new QWidget(m_tabRow);
    m_tabRowEnd->hide();
    tabRow->addWidget(m_tabRowEnd);
    m_tabBar->setEnd = [this](int room) {
        auto* row = m_tabRow->layout();
        m_tabRowEnd->setFixedWidth(std::max(0, room - row->spacing()));
        m_tabRowEnd->setVisible(room > row->spacing());
        row->activate();
    };
    auto* newTab = new QToolButton(central);
    m_newTabButton = newTab;
    newTab->setIcon(navigationIcon(NavigationIcon::NewTab));
    newTab->setAutoRaise(true);
    newTab->setToolTip(QStringLiteral("New Tab"));
    newTab->setAccessibleName(QStringLiteral("New Tab"));
    // In the container Preferences › Containers chose (#634); its secondary
    // click offers the others.
    connect(newTab, &QToolButton::clicked, this, [this] { browser().openNewTab(*m_model); });
    newTab->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(newTab, &QToolButton::customContextMenuRequested, this, [this, newTab](const QPoint& point) {
        showNewTabMenu(newTab->mapToGlobal(point));
    });
    tabRow->addWidget(newTab);
    m_tabActions = actionBar(central);
    tabRow->addWidget(m_tabActions);
    auto* listTabs = new QToolButton(m_tabRow);
    listTabs->setIcon(navigationIcon(NavigationIcon::Tabs));
    listTabs->setAutoRaise(true);
    listTabs->setToolTip(QStringLiteral("List All Tabs"));
    listTabs->setAccessibleName(listTabs->toolTip());
    connect(listTabs, &QToolButton::clicked, this, [this, listTabs] {
        QMenu menu(this);
        fillAllTabsMenu(&menu);
        menu.exec(listTabs->mapToGlobal(QPoint(0, listTabs->height())));
    });
    tabRow->addWidget(listTabs);
    strip->addWidget(m_tabRow);
    strip->setStyleSheet(QStringLiteral(
        "QToolBar#tabStrip { border: none; padding: 0; background: rgba(99, 130, 150, 32); }"
        "QToolBar#tabStrip > QWidget > QToolButton { border: none; border-radius: 7px; padding: 7px; }"
        "QToolButton:hover, QToolButton:focus { background: rgba(99, 130, 150, 40); }"));
    // The vertical tabs' sidebar, left of the pages: a fixed
    // header, then the pinned tabs' tiles, the bookmarks bar's items, a
    // divider and the other tabs, which scroll together.
    m_tabSidebar = new TabSidebar(central);
    m_tabSidebar->setObjectName(QStringLiteral("tabSidebar"));
    // The secondary button where nothing is: the sidebar's own menu.
    m_tabSidebar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tabSidebar, &QWidget::customContextMenuRequested, this, [this](const QPoint& point) {
        if (qobject_cast<QAbstractButton*>(m_tabSidebar->childAt(point)))
            return;
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addAction(QStringLiteral("New Tab"), this, [this] { browser().openNewTab(*m_model); });
        menu->addSection(QStringLiteral("Sidebar"));
        for (auto* side : m_sidebarSides->actions())
            menu->addAction(side);
        menu->addSeparator();
        menu->addAction(m_collapseTabs);
        menu->addAction(m_verticalTabs);
        menu->popup(m_tabSidebar->mapToGlobal(point));
    });
    m_tabSidebar->fadedChanged = [this] {
        if (m_model && m_tabBar)
            for (const auto& tab : m_model->tabs())
                updateTab(*tab);
    };
    m_tabSidebar->hide();
    {
        auto* sidebarLayout = new QVBoxLayout(m_tabSidebar);
        sidebarLayout->setContentsMargins(0, 0, 0, 0);
        sidebarLayout->setSpacing(0);
        m_tabHeader = new QWidget(m_tabSidebar);
        m_tabHeader->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto* header = new QBoxLayout(QBoxLayout::LeftToRight, m_tabHeader);
        header->setContentsMargins(4, 4, 4, 2);
        header->setSpacing(2);
        m_collapseButton = new QToolButton(m_tabHeader);
        m_collapseButton->setAutoRaise(true);
        m_collapseButton->setFocusPolicy(Qt::StrongFocus);
        m_collapseButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
        header->addWidget(m_collapseButton);
        header->addStretch(1);
        m_allTabsButton = new QToolButton(m_tabHeader);
        m_allTabsButton->setAutoRaise(true);
        m_allTabsButton->setIcon(navigationIcon(NavigationIcon::Tabs));
        m_allTabsButton->setToolTip(QStringLiteral("List All Tabs"));
        m_allTabsButton->setAccessibleName(QStringLiteral("List All Tabs"));
        connect(m_allTabsButton, &QToolButton::clicked, this, [this] {
            QMenu menu(this);
            fillAllTabsMenu(&menu);
            m_allTabsButton->setDown(true);
            menu.exec(m_allTabsButton->mapToGlobal(QPoint(0, m_allTabsButton->height())));
            m_allTabsButton->setDown(false);
        });
        header->addWidget(m_allTabsButton);
        // The address field's place in the sidebar (placeAddress).
        m_sideBar = new QWidget(m_tabSidebar);
        m_sideBar->setObjectName(QStringLiteral("sideToolbar"));
        auto* sideBar = new QHBoxLayout(m_sideBar);
        sideBar->setContentsMargins(0, 0, 4, 0);
        sideBar->setSpacing(0);
        m_sideBar->hide();
        sidebarLayout->addWidget(m_sideBar);
        m_sideAddress = new QWidget(m_tabSidebar);
        m_sideAddress->setObjectName(QStringLiteral("sideToolbar"));
        m_sideAddress->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto* sideAddress = new QHBoxLayout(m_sideAddress);
        sideAddress->setContentsMargins(4, 0, 6, 2);
        sideAddress->setSpacing(2);
        m_sideAddress->hide();
        sidebarLayout->addWidget(m_sideAddress);
        sidebarLayout->addWidget(m_tabHeader);
        m_tabScroll = new QScrollArea(m_tabSidebar);
        m_tabScroll->setFrameShape(QFrame::NoFrame);
        m_tabScroll->setWidgetResizable(true);
        m_tabScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_tabScroll->viewport()->setAutoFillBackground(false);
        auto* sections = new QWidget(m_tabScroll);
        sections->setAutoFillBackground(false);
        m_tabSections = new QVBoxLayout(sections);
        m_tabSections->setContentsMargins(0, 0, 0, 0);
        m_tabSections->setSpacing(0);
        m_pinnedGrid = new QWidget(sections);
        auto* grid = new QGridLayout(m_pinnedGrid);
        grid->setContentsMargins(8, 4, 8, 4);
        grid->setSpacing(4);
        m_pinnedGrid->hide();
        m_tabSections->addWidget(m_pinnedGrid);
        // In a box that gives the rows the tiles' margins.
        auto* bookmarksBox = new QWidget(sections);
        auto* bookmarksLayout = new QVBoxLayout(bookmarksBox);
        bookmarksLayout->setContentsMargins(6, 0, 6, 0);
        m_sidebarBookmarks = new QListWidget(bookmarksBox);
        bookmarksLayout->addWidget(m_sidebarBookmarks);
        m_sidebarBookmarks->setFrameShape(QFrame::NoFrame);
        m_sidebarBookmarks->setSelectionMode(QAbstractItemView::NoSelection);
        m_sidebarBookmarks->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_sidebarBookmarks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_sidebarBookmarks->setTextElideMode(Qt::ElideRight);
        m_sidebarBookmarks->setIconSize(QSize(16, 16));
        m_sidebarBookmarks->setMouseTracking(true);
        m_sidebarBookmarks->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        m_sidebarBookmarks->setContextMenuPolicy(Qt::CustomContextMenu);
        m_sidebarBookmarks->viewport()->setAutoFillBackground(false);
        m_sidebarBookmarks->viewport()->installEventFilter(this);
        {
            QPalette palette = m_sidebarBookmarks->palette();
            palette.setColor(QPalette::Base, Qt::transparent);
            m_sidebarBookmarks->setPalette(palette);
        }
        connect(m_sidebarBookmarks, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
            sidebarBookmarkActivated(item, QGuiApplication::keyboardModifiers() & Qt::ControlModifier);
        });
        connect(m_sidebarBookmarks, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
            // Enter (a click is itemClicked's).
            if (QGuiApplication::mouseButtons() == Qt::NoButton)
                sidebarBookmarkActivated(item, QGuiApplication::keyboardModifiers() & Qt::ControlModifier);
        });
        connect(m_sidebarBookmarks, &QListWidget::customContextMenuRequested, this, [this](const QPoint& where) {
            QListWidgetItem* item = m_sidebarBookmarks->itemAt(where);
            if (!item)
                return;
            showBookmarkMenu(item->data(Qt::UserRole).toLongLong(), m_sidebarBookmarks->viewport()->mapToGlobal(where));
        });
        bookmarksBox->hide();
        m_tabSections->addWidget(bookmarksBox);
        installPins(sections);
        m_sidebarDivider = new QFrame(sections);
        m_sidebarDivider->setFrameShape(QFrame::HLine);
        m_sidebarDivider->setFrameShadow(QFrame::Sunken);
        m_sidebarDivider->setContentsMargins(10, 0, 10, 0);
        m_tabSections->addSpacing(2);
        m_tabSections->addWidget(m_sidebarDivider);
        m_tabSections->addSpacing(2);
        m_tabSections->addWidget(buildLiveFolders(sections));
        m_tabSections->addStretch(1);
        m_tabScroll->setWidget(sections);
        // (setWidget turns it on: the space's tint is under the tabs, #685.)
        sections->setAutoFillBackground(false);
        sidebarLayout->addWidget(m_tabScroll, 1);
        // Tabs that no longer fit bring a scroll bar, which takes its width
        // from them. (Not from within the layout that finds it out.)
        connect(m_tabScroll->verticalScrollBar(), &QScrollBar::actionTriggered, this, [this] { m_revealing = QDeadlineTimer(); });
        connect(m_tabScroll->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this, shown = false, height = 0](int, int last) mutable {
            const int previousHeight = std::exchange(height, m_tabScroll->viewport()->height());
            if (!m_revealing.hasExpired())
                revealSelectedTab();
            else if (m_model && m_groups && height < previousHeight && m_tabBar->vertical()) {
                // A notice can arrive after restore and take a row from the
                // sidebar (#1289). Keep a visible selection in view, without
                // jumping back if the user has already scrolled away.
                const int index = m_tabBar->currentIndex();
                if (index >= 0 && m_tabBar->isTabVisible(index)) {
                    const QRect row = this->tabRow(index).translated(0, m_tabBar->y() - m_tabScroll->verticalScrollBar()->value());
                    if (row.top() >= 0 && row.bottom() < previousHeight && row.bottom() >= height)
                        revealSelectedTab();
                }
            }
            if (shown == (last > 0))
                return;
            shown = last > 0;
            QTimer::singleShot(0, this, [this] { tabScrollBarChanged(); });
        });
        // The media and call cards (#646) at its foot.
        m_mediaCards = new QWidget(m_tabSidebar);
        auto* cardsLayout = new QVBoxLayout(m_mediaCards);
        cardsLayout->setContentsMargins(6, 4, 6, 6);
        cardsLayout->setSpacing(6);
        m_mediaCards->hide();
        sidebarLayout->addWidget(m_mediaCards);
        installSpaces();
    }
    m_tabEdge = new SidebarEdge(this, m_tabSidebar, central);
    m_tabEdge->hide();
    if (const int width = browser().profile().verticalTabsWidth)
        m_expandedTabWidth = std::clamp(width, kMinimumTabWidth, kMaximumTabWidth);
    else
        m_expandedTabWidth = kDefaultTabWidth;
    m_bookmarkActions = actionBar(central);
    layout->addWidget(m_bookmarkActions);
    m_bookmarkActions->hide();
    m_progress = new QProgressBar(central);
    m_progress->setTextVisible(false);
    m_progress->setRange(0, 100);
    m_progress->setVisible(false);
    layout->addWidget(new LoadingLinePlace(m_progress, central));
    m_notice = new QLabel(central);
    m_notice->setWordWrap(true);
    m_notice->setContentsMargins(10, 6, 10, 6);
    m_notice->setAutoFillBackground(true);
    m_notice->setBackgroundRole(QPalette::ToolTipBase);
    m_notice->setForegroundRole(QPalette::ToolTipText);
    m_notice->setVisible(false);
    m_noticeTimer = new QTimer(this);
    m_noticeTimer->setSingleShot(true);
    connect(m_noticeTimer, &QTimer::timeout, m_notice, &QWidget::hide);
    // showUndoNotice's link: tabs closed together come back.
    connect(m_notice, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link != QLatin1String("summit:undo"))
            return;
        m_notice->hide();
        if (const auto undo = std::exchange(m_noticeUndo, {}))
            undo();
        else
            m_model->undoClose();
    });
    layout->addWidget(m_notice);
    m_blockingBar = new QFrame(central);
    m_blockingBar->setAutoFillBackground(true);
    m_blockingBar->setBackgroundRole(QPalette::ToolTipBase);
    auto* blocking = new QHBoxLayout(m_blockingBar);
    blocking->setContentsMargins(10, 6, 10, 6);
    m_blockingNotice = new QLabel(m_blockingBar);
    m_blockingNotice->setTextFormat(Qt::PlainText);
    m_blockingNotice->setWordWrap(true);
    m_blockingNotice->setForegroundRole(QPalette::ToolTipText);
    blocking->addWidget(m_blockingNotice, 1);
    // In words: an icon for it is not in every theme, nor always seen on this color.
    m_blockingClose = new QPushButton(QStringLiteral("Dismiss"), m_blockingBar);
    m_blockingClose->setFocusPolicy(Qt::TabFocus);
    connect(m_blockingClose, &QPushButton::clicked, this, [this] { browser().extensions().dismissBlockingFaults(); });
    blocking->addWidget(m_blockingClose);
    m_blockingBar->setVisible(false);
    layout->addWidget(m_blockingBar);
    // Translation's offer and progress, over the page.
    m_translationBar = new QFrame(central);
    m_translationBar->setFrameShape(QFrame::StyledPanel);
    m_translationBar->setAutoFillBackground(true);
    m_translationBar->setBackgroundRole(QPalette::AlternateBase);
    {
        auto* barLayout = new QHBoxLayout(m_translationBar);
        barLayout->setContentsMargins(8, 4, 4, 4);
        m_translationText = new QLabel(m_translationBar);
        m_translationText->setWordWrap(true);
        barLayout->addWidget(m_translationText, 1);
        m_translationButtons = new QHBoxLayout;
        barLayout->addLayout(m_translationButtons);
    }
    m_translationBar->setVisible(false);
    // A message with buttons (actionNotice: Safe Mode's, a form a website
    // rule did not move), until a button or Close.
    m_actionNotice = new QFrame(central);
    m_actionNotice->setFrameShape(QFrame::StyledPanel);
    m_actionNotice->setAutoFillBackground(true);
    m_actionNotice->setBackgroundRole(QPalette::AlternateBase);
    {
        auto* barLayout = new QHBoxLayout(m_actionNotice);
        barLayout->setContentsMargins(8, 4, 4, 4);
        m_actionNoticeText = new QLabel(m_actionNotice);
        m_actionNoticeText->setWordWrap(true);
        barLayout->addWidget(m_actionNoticeText, 1);
        m_actionNoticeButtons = new QHBoxLayout;
        barLayout->addLayout(m_actionNoticeButtons);
        auto* close = new QToolButton(m_actionNotice);
        close->setIcon(QIcon::fromTheme(QStringLiteral("window-close"), style()->standardIcon(QStyle::SP_TitleBarCloseButton)));
        close->setAutoRaise(true);
        close->setToolTip(QStringLiteral("Close"));
        close->setAccessibleName(QStringLiteral("Close"));
        connect(close, &QToolButton::clicked, this, [this] {
            m_actionNotice->hide();
            if (auto closed = std::exchange(m_actionNoticeClosed, {}))
                closed();
        });
        barLayout->addWidget(close);
    }
    m_actionNotice->setVisible(false);
    layout->addWidget(m_actionNotice);
    layout->addWidget(m_translationBar);
    m_stack = new QStackedWidget(central);
    // The extension sidebar's place, left of the pages (#389, as air/OS's).
    m_sidebarSplitter = new QSplitter(Qt::Horizontal, central);
    m_sidebar = new QWidget(m_sidebarSplitter);
    m_sidebar->setObjectName(QStringLiteral("extensionSidebar"));
    m_sidebar->setMinimumWidth(180);
    {
        auto* sidebarLayout = new QVBoxLayout(m_sidebar);
        sidebarLayout->setContentsMargins(0, 0, 0, 0);
        sidebarLayout->setSpacing(0);
        auto* row = new QHBoxLayout;
        row->setContentsMargins(8, 2, 2, 2);
        m_sidebarTitle = new QLabel(m_sidebar);
        m_sidebarTitle->setTextFormat(Qt::PlainText);
        auto* close = new QToolButton(m_sidebar);
        close->setIcon(QIcon::fromTheme(QStringLiteral("dialog-close")));
        close->setText(QStringLiteral("×"));
        close->setAutoRaise(true);
        close->setToolTip(QStringLiteral("Close the sidebar"));
        connect(close, &QToolButton::clicked, this, [this] { browser().extensions().closeSidebar(*m_model); });
        row->addWidget(m_sidebarTitle, 1);
        row->addWidget(close);
        sidebarLayout->addLayout(row);
    }
    m_sidebar->hide();
    m_sidebarSplitter->addWidget(m_sidebar);
    m_sidebarSplitter->addWidget(m_stack);
    m_sidebarSplitter->setStretchFactor(1, 1);
    m_sidebarSplitter->setCollapsible(0, false);
    m_sidebarSplitter->setCollapsible(1, false);
    m_pageRow = new QHBoxLayout;
    m_pageRow->setSpacing(0);
    m_pageRow->addWidget(m_tabSidebar);
    m_pageRow->addWidget(m_tabEdge);
    m_pageRow->addWidget(m_sidebarSplitter, 1);
    layout->addLayout(m_pageRow, 1);
    {
        TileArea::Callbacks callbacks;
        callbacks.focus = [this](int64_t id) {
            if (auto* tab = m_model->find(static_cast<uint64_t>(id)))
                m_model->select(*tab);
        };
        callbacks.splitter = [this](size_t index, float position, const summit::TileRect& area) {
            if (auto* tab = selectedTab())
                m_model->moveTileSplitter(*tab, index, position, area);
        };
        callbacks.equalize = [this](size_t index, const summit::TileRect& area) {
            if (auto* tab = selectedTab())
                m_model->equalizeTiles(*tab, index, area);
        };
        m_tiles = new TileArea(std::move(callbacks), m_stack);
        m_stack->addWidget(m_tiles);
    }

    // Find bar.
    m_findBar = new QWidget(central);
    auto* findLayout = new QHBoxLayout(m_findBar);
    findLayout->setContentsMargins(6, 3, 6, 3);
    m_findEntry = new QLineEdit(m_findBar);
    m_findEntry->setPlaceholderText(QStringLiteral("Find in page"));
    m_findEntry->setAccessibleName(QStringLiteral("Find in page"));
    m_findEntry->setMaximumWidth(320);
    m_findEntry->installEventFilter(this);
    auto* previous = new QToolButton(m_findBar);
    previous->setIcon(QIcon::fromTheme(QStringLiteral("go-up"), style()->standardIcon(QStyle::SP_ArrowUp)));
    previous->setAutoRaise(true);
    auto* next = new QToolButton(m_findBar);
    next->setIcon(QIcon::fromTheme(QStringLiteral("go-down"), style()->standardIcon(QStyle::SP_ArrowDown)));
    next->setAutoRaise(true);
    m_findCount = new QLabel(m_findBar);
    auto* closeFind = new QToolButton(m_findBar);
    closeFind->setIcon(QIcon::fromTheme(QStringLiteral("dialog-close"), style()->standardIcon(QStyle::SP_TitleBarCloseButton)));
    closeFind->setAutoRaise(true);
    findLayout->addWidget(m_findEntry);
    findLayout->addWidget(previous);
    findLayout->addWidget(next);
    findLayout->addWidget(m_findCount);
    findLayout->addStretch(1);
    findLayout->addWidget(closeFind);
    m_findBar->setVisible(false);
    layout->addWidget(m_findBar);
    layout->addWidget(buildReplaceBar(central));
    connect(m_findEntry, &QLineEdit::textChanged, this, [this] { find(true, false); });
    connect(m_findEntry, &QLineEdit::returnPressed, this, [this] { find(!(QApplication::keyboardModifiers() & Qt::ShiftModifier), true); });
    connect(previous, &QToolButton::clicked, this, [this] { find(false, true); });
    connect(next, &QToolButton::clicked, this, [this] { find(true, true); });
    connect(closeFind, &QToolButton::clicked, this, [this] { showFindBar(false); });
    setCentralWidget(central);

    // The link under the pointer, over the page's bottom left corner.
    // A tab dragged from the strip onto the page tiles it (as air/OS): the
    // panel covers the half of the tile it would take.
    m_tileDrop = new QLabel(QStringLiteral("Drop to tile"), m_stack);
    m_tileDrop->setAlignment(Qt::AlignCenter);
    m_tileDrop->setAttribute(Qt::WA_TransparentForMouseEvents);
    {
        const QColor accent = palette().color(QPalette::Highlight);
        m_tileDrop->setStyleSheet(QStringLiteral("QLabel { background: rgba(%1, %2, %3, 80); border: 2px solid %4;"
            " border-radius: 8px; color: %5; font-weight: bold; }")
            .arg(accent.red()).arg(accent.green()).arg(accent.blue()).arg(accent.name(), palette().color(QPalette::HighlightedText).name()));
    }
    m_tileDrop->setVisible(false);
    m_stack->setAcceptDrops(true);
    m_stack->installEventFilter(this);
    // Another window's tab dropped anywhere on this one (dropEvent).
    setAcceptDrops(true);
    installTabCards(m_tabBar);
    installDrops(m_tabBar);
    installGroups(m_tabBar);
    if (m_pins) { // before the others: a pin dragged over the rows
        m_tabBar->setAcceptDrops(true);
        m_tabBar->installEventFilter(this);
    }
    m_tabBar->rowOf = [this](int index) {
        return ThemeTabBar::Row { tabHeaders(index), tabIndent(index), m_sidebarRows.empty() || tabRowShown(m_tabBar->tabData(index).toULongLong()) };
    };
    m_tabBar->pressed = [this](int index) {
        m_pressedTab = index >= 0 ? m_tabBar->tabData(index).toULongLong() : 0;
        if (m_model)
            m_model->beginTabDrag(m_model->find(m_pressedTab));
    };
    m_tabBar->rename = [this](int index) {
        const Tab* tab = tabAt(index);
        if (!tab)
            return;
        const uint64_t id = tab->id();
        if (!m_tabBar->titleRect(index).isValid())
            return askTabName(id);
        editName(m_tabBar, [this, id] {
            const Tab* tab = m_model->find(id);
            return tab ? m_tabBar->titleRect(indexOf(*tab)) : QRect();
        }, tab->displayTitle(), summit::TabLabel({}, tab->title(), tab->url()), QStringLiteral("Tab name"), [this, id](const std::string& name) {
            if (Tab* tab = m_model->find(id))
                m_model->renameTab(*tab, name);
        });
    };
    m_tabBar->laidOut = [this] {
        placeNameSoon();
        if (!m_sidebarRows.empty())
            placeGroupHeaders();
    };
    installLinkCommands();
    m_tabBar->containerColor = [this](int index) {
        Tab* tab = tabAt(index);
        const auto* container = tab ? browser().findContainer(tab->container()) : nullptr;
        return container ? QColor(qt(Browser::containerColorCode(container->color))) : QColor();
    };
    m_tabBar->containerTemporary = [this](int index) {
        Tab* tab = tabAt(index);
        return tab && browser().isTemporaryContainer(tab->container());
    };
    m_tabBar->groupColor = [this](int index) {
        Tab* tab = tabAt(index);
        const auto* group = tab ? m_model->group(tab->group()) : nullptr;
        return group ? QColor(QRgb(summit::desktop::TabGroupRGB(group->color))) : QColor();
    };
    m_tabBar->outAbove = [this] { return pinsShown(); };
    m_tabBar->outBelow = [this](QPoint global) {
        return m_spaceMarks && m_spaceMarks->isVisible() && m_spaceMarks->rect().contains(m_spaceMarks->mapFromGlobal(global));
    };
    m_tabBar->step = [this](bool down) { return stepTabRow(down, false); };
    m_tabBar->dragOut = [this](int index, int shown) {
        Tab* tab = tabAt(index);
        if (!tab)
            return;
        // The page shows another tab while this one is dragged (as GNOME's
        // tab bar): the one shown before, else a neighbour. It comes back if
        // the tab is not dropped.
        Tab* other = shown != index ? tabAt(shown) : nullptr;
        if (!other)
            other = tabAt(index + 1) ? tabAt(index + 1) : tabAt(index - 1);
        if (!other && !m_model->pinsOn())
            return;
        if (other)
            m_model->select(*other);
        const uint64_t id = tab->id();
        auto* drag = new QDrag(m_tabBar);
        auto* data = new QMimeData;
        data->setData(QString::fromLatin1(kTabMime), QByteArray::number(static_cast<qulonglong>(m_model->id())) + ':'
            + QByteArray::number(static_cast<qulonglong>(tab->id())));
        drag->setMimeData(data);
        drag->setPixmap(m_tabBar->grab(m_tabBar->rowRect(index)));
        // Whether the drag ended outside Summit's windows: the last drag
        // event any of them saw was the pointer leaving it.
        struct DragWatch final : QObject {
            bool outside = false;
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove || event->type() == QEvent::Drop)
                    outside = false;
                else if (event->type() == QEvent::DragLeave)
                    outside = true;
                return false;
            }
        } watch;
        qApp->installEventFilter(&watch);
        const Qt::DropAction action = drag->exec(Qt::MoveAction);
        qApp->removeEventFilter(&watch);
        if (action == Qt::MoveAction)
            return;
        Tab* again = m_model->find(id);
        if (!again)
            return;
        if (watch.outside && m_model->tabs().size() > 1 && m_model->webApp().empty()) {
            // Dropped outside the windows, as on air/OS: a new window of the
            // same kind takes the tab, with its page.
            auto* window = new BrowserWindow(m_model->isPrivate(), m_model->isTor());
            if (browser().transferTab(*again, window->window(), 0)) {
                window->window().select(*again);
                window->show();
                return;
            }
            window->deleteLater();
        }
        m_model->select(*again);
    };

    m_status = new QLabel(m_stack);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setAutoFillBackground(true);
    m_status->setFrameShape(QFrame::StyledPanel);
    m_status->setMargin(2);
    m_status->setVisible(false);
    m_status->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_messageTimer = new QTimer(this);
    m_messageTimer->setSingleShot(true);
    connect(m_messageTimer, &QTimer::timeout, this, &BrowserWindow::updateStatus);

    // Suggestions under the address field.
    m_suggestions = new QListWidget(this);
    m_suggestions->setWindowFlags(Qt::ToolTip);
    m_suggestions->setFocusPolicy(Qt::NoFocus);
    m_suggestions->setUniformItemSizes(true);
    m_suggestions->setMouseTracking(true);
    m_suggestions->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_suggestions->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_suggestions, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        m_suggestions->setCurrentItem(item);
        acceptSuggestion();
    });
    m_suggestions->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_suggestions, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        if (const auto* item = m_suggestions->itemAt(at))
            showSuggestionMenu(*item, m_suggestions->viewport()->mapToGlobal(at));
    });

    connect(m_address, &QLineEdit::returnPressed, this, &BrowserWindow::activateAddress);
    connect(m_address, &QLineEdit::textEdited, this, [this](const QString& text) {
        m_editingAddress = true;
        // A paste or a drop, which adds more than a character at once, is
        // taken as it is (#664).
        bool forward = text.size() > m_typed.size() && text.toUcs4().size() == m_typed.toUcs4().size() + 1
            && text.startsWith(m_typed) && m_address->cursorPosition() == text.size();
        m_typed = text;
        QString completed = qt(updateSuggestions(text, forward));
        if (completed.size() <= text.size() || !completed.startsWith(text, Qt::CaseInsensitive))
            return;
        m_settingAddress = true;
        m_address->setText(text + completed.mid(text.size()));
        m_address->setSelection(m_address->text().size(), text.size() - m_address->text().size());
        m_settingAddress = false;
    });

    // Tabs.
    connect(m_tabBar, &QTabBar::currentChanged, this, [this](int index) {
        if (m_updatingTabs || index < 0)
            return;
        if (auto* tab = tabAt(index); tab && tab != m_model->selected())
            m_model->select(*tab);
    });
    connect(m_tabBar, &QTabBar::tabCloseRequested, this, [this](int index) {
        if (auto* tab = tabAt(index)) {
            m_tabBar->closedByPointer = tab->id(); // a middle click
            m_model->closeByUser(*tab);
        }
    });
    connect(m_tabBar, &QTabBar::tabMoved, this, [this](int from, int to) {
        if (m_updatingTabs)
            return;
        // A drag moves each tab it passes to the other side of the dragged
        // one: that is the dragged tab's move, whose group may change.
        if (std::abs(from - to) == 1 && draggingTab() && m_pressedTab && m_tabBar->tabData(from).toULongLong() == m_pressedTab)
            std::swap(from, to);
        if (auto* tab = tabAt(to)) {
            m_updatingTabs = true;
            m_model->moveByUser(*tab, to);
            m_updatingTabs = false;
        }
    });
    m_tabBar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tabBar, &QTabBar::customContextMenuRequested, this, [this](const QPoint& point) {
        showTabMenu(tabAt(m_tabBar->tabAt(point)), m_tabBar->mapToGlobal(point));
    });

    buildMenus();
    // A changed action gives its button the action's icon again.
    for (auto* action : { m_back, m_forward, m_reload, m_bookmark, m_reader })
        connect(action, &QAction::changed, this, [this] { tintIcons(); });
    // Share the existing menus, including extensions and custom shortcuts.
    auto* menuButton = new QToolButton(m_toolbar);
    m_menuButton = menuButton;
    menuButton->setIcon(navigationIcon(NavigationIcon::Menu));
    menuButton->setAccessibleName(QStringLiteral("Main Menu"));
    menuButton->setToolTip(QStringLiteral("Main Menu (F10)"));
    menuButton->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(menuButton);
    menu->addActions(menuBar()->actions());
    menu->addSeparator();
    menu->addAction(m_showMenuBar);
    menuBar()->setVisible(menuBarWanted());
    menuButton->setMenu(menu);
    auto* openMenu = new QAction(this);
    openMenu->setShortcut(QKeySequence(Qt::Key_F10));
    connect(openMenu, &QAction::triggered, this, [this, menuButton, menu] {
        if (!m_fullscreenPage)
            withChrome([this, menuButton, menu] {
                auto* anchor = menuButton->isVisible() ? static_cast<QWidget*>(menuButton) : m_toolbar;
                const QPoint corner = anchor->mapToGlobal(QPoint(anchor->width() - menu->sizeHint().width(), anchor->height()));
                menu->popup(QPoint(std::max(corner.x(), mapToGlobal(QPoint()).x()), corner.y()));
            });
    });
    addAction(openMenu);
    m_menuAction = m_toolbar->addWidget(menuButton);
    updateTabLayout();
    updateToolbar();
    updateBookmarksBar();
    installChrome();
    setExtensionTheme(browser().extensions().defaultTheme());
    if (m_model->isTor()) {
        setWindowTitle(QStringLiteral("Summit — Private with Tor"));
        // Tor windows' purple toolbar and badge (#556).
        auto* badge = new QLabel(QStringLiteral(" Tor "), this);
        badge->setObjectName(QStringLiteral("torBadge"));
        badge->setToolTip(QStringLiteral("A private window with Tor: its pages go through the Tor network"));
        badge->setStyleSheet(QStringLiteral("QLabel { background: #7d4698; color: white; border-radius: 6px; padding: 1px 6px; font-weight: bold; }"));
        if (m_toolbar)
            m_toolbar->addWidget(badge);
    } else if (isPrivate)
        setWindowTitle(QStringLiteral("Summit — Private"));
}

void BrowserWindow::showTorSettings()
{
    showPreferences(this);
}

void BrowserWindow::showClearData()
{
    showClearDataDialog(this);
}

void BrowserWindow::setExtensionTheme(const desktop::ExtensionTheme& given)
{
    // With the selected tab's website colour (#643), when Preferences use them.
    if (&given != &m_extensionTheme)
        m_extensionTheme = given;
    const auto theme = m_model ? desktop::Look::withWebsiteColor(m_extensionTheme, browser().look().websiteColor(*m_model)) : m_extensionTheme;
    auto rule = [&](const char* selector, const char* background, const char* foreground) {
        return qt(theme.rule(desktop::ExtensionTheme::Syntax::Qt, selector, background, foreground));
    };
    // On a coloured bar a pointed at or pressed button is that colour with some
    // of its text's (an icon keeps 3:1 at least): the desktop's own shades may
    // be as dark, or as light, as the icon (#695).
    auto states = [&](const char* selector, uint32_t alpha) {
        const auto text = theme.colors.find("toolbar_text");
        if (!theme.colors.count("toolbar") || text == theme.colors.end())
            return QString();
        desktop::ExtensionTheme shade;
        shade.colors["shade"] = (text->second & 0xffffff00) | alpha;
        return qt(shade.rule(desktop::ExtensionTheme::Syntax::Qt, selector, "shade", nullptr));
    };
    // A colour set on the bar is not its buttons' (style sheets do not pass
    // it down).
    m_toolbar->setStyleSheet(QStringLiteral(
        "QToolBar#navigation { border: none; padding: 5px 7px; spacing: 2px; }"
        "QToolBar#navigation::separator { width: 1px; background: palette(mid); margin: 7px 5px; }"
        "QToolBar#navigation > QToolButton { border: none; padding: 7px; border-radius: 7px; }"
        "QToolBar#navigation > QToolButton:hover, QToolBar#navigation > QToolButton:focus { background: palette(midlight); }"
        "QToolBar#navigation > QToolButton:pressed, QToolBar#navigation > QToolButton#keepAbove:checked { background: palette(mid); }"
        "QToolBar#navigation > QToolButton::menu-indicator { image: none; }")
        + rule("QToolBar", "toolbar", "toolbar_text") + rule("QToolBar QToolButton", nullptr, "toolbar_text")
        + states("QToolBar#navigation > QToolButton:hover, QToolBar#navigation > QToolButton:focus", 0x1f)
        + states("QToolBar#navigation > QToolButton:pressed, QToolBar#navigation > QToolButton#keepAbove:checked", 0x33));
    // The rows in the sidebar look as the toolbar does.
    const auto side = QStringLiteral(
        "QWidget#sideToolbar > QToolButton { border: none; padding: 7px; border-radius: 7px; }"
        "QWidget#sideToolbar > QToolButton:hover, QWidget#sideToolbar > QToolButton:focus { background: palette(midlight); }"
        "QWidget#sideToolbar > QToolButton:pressed { background: palette(mid); }"
        "QWidget#sideToolbar > QToolButton::menu-indicator { image: none; }")
        + rule("QWidget#sideToolbar", "toolbar", "toolbar_text") + rule("QWidget#sideToolbar QToolButton", nullptr, "toolbar_text")
        + states("QWidget#sideToolbar > QToolButton:hover, QWidget#sideToolbar > QToolButton:focus", 0x1f)
        + states("QWidget#sideToolbar > QToolButton:pressed", 0x33);
    m_sideBar->setStyleSheet(side);
    m_sideAddress->setStyleSheet(side);
    m_address->setStyleSheet(QStringLiteral(
        "QLineEdit { background: rgba(99, 130, 150, 23); border: 2px solid transparent; padding: 5px 11px; border-radius: 15px; }"
        "QLineEdit:focus { background: palette(base); border-color: palette(highlight); }")
        // On a coloured bar the field keeps the desktop's own colours, for its
        // text and its icons (#695).
        + (theme.colors.count("toolbar") && !theme.colors.count("toolbar_field") ? QStringLiteral("QLineEdit { background: palette(base); color: palette(text); }") : QString())
        + rule("QLineEdit", "toolbar_field", "toolbar_field_text")
        + rule("QLineEdit:focus", "toolbar_field_focus", "toolbar_field_text_focus"));
    m_tabBar->setFrameImage(theme.frameImage);
    m_tabBar->setDrawBase(false);
    m_tabBar->setStyleSheet(QStringLiteral(
        "QTabBar::tab { border: 1px solid transparent; padding: 3px 9px; margin: 0 2px; border-radius: 8px; }"
        "QTabBar::tab:hover { background: palette(window); }"
        "QTabBar::tab:selected { background: palette(base); border-color: rgba(99, 130, 150, 65); border-bottom: 2px solid palette(highlight); color: palette(text); }"
        "QTabBar::tab:selected:focus { border-color: palette(highlight); }"
        "QTabBar > QToolButton { padding: 0; border: none; border-radius: 6px; }"
        "QTabBar > QToolButton:hover { background: rgba(99, 130, 150, 50); }")
        + rule("QTabBar", "frame", "tab_background_text")
        + rule("QTabBar::tab", "frame", "tab_background_text")
        + rule("QTabBar::tab:selected", "tab_selected", "tab_text"));
    auto ink = [&](std::initializer_list<const char*> names) {
        for (const char* name : names)
            if (auto it = theme.colors.find(name); it != theme.colors.end())
                return QColor((it->second >> 24) & 0xff, (it->second >> 16) & 0xff, (it->second >> 8) & 0xff);
        return QColor();
    };
    m_toolbarInk = ink({ "icons", "toolbar_text" });
    m_tabInk = ink({ "tab_text" });
    tintIcons();
}

void BrowserWindow::tintIcons()
{
    // The button's icon as it was set, drawn over in the ink when all of it is
    // the desktop's text or highlight colour (Summit's own glyphs, not an
    // extension's picture nor the VPN's green). An action's icon stays as it
    // is: menus show it too.
    const QRgb text = palette().color(QPalette::WindowText).rgb(), highlight = palette().color(QPalette::Highlight).rgb();
    auto tint = [&](QToolButton* button, const QColor& ink) {
        const auto tinted = button->property("summitTintedIcon");
        const bool ours = tinted.isValid() && button->icon().cacheKey() == tinted.toLongLong();
        if (!ink.isValid() && !ours)
            return;
        const QIcon plain = ours ? button->property("summitPlainIcon").value<QIcon>() : button->icon();
        if (!ink.isValid()) {
            button->setProperty("summitTintedIcon", QVariant());
            button->setIcon(plain);
            return;
        }
        if (ours && button->property("summitIconInk").value<QColor>() == ink)
            return;
        QImage image = plain.pixmap(QSize(60, 60), 1.0).toImage().convertToFormat(QImage::Format_ARGB32);
        auto near = [](QRgb a, QRgb b) {
            return std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) + std::abs(qBlue(a) - qBlue(b)) < 48;
        };
        for (int y = 0; y < image.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                if (qAlpha(line[x]) > 128 && !near(line[x], text) && !near(line[x], highlight))
                    return;
                line[x] = qRgba(ink.red(), ink.green(), ink.blue(), qAlpha(line[x]));
            }
        }
        QIcon icon(QPixmap::fromImage(image));
        // Off: fainter (the style's grey is made for the desktop's own bar).
        QImage faint(image.size(), QImage::Format_ARGB32_Premultiplied);
        faint.fill(Qt::transparent);
        QPainter painter(&faint);
        painter.setOpacity(0.45);
        painter.drawImage(0, 0, image);
        painter.end();
        icon.addPixmap(QPixmap::fromImage(faint), QIcon::Disabled);
        button->setProperty("summitPlainIcon", QVariant::fromValue(plain));
        button->setProperty("summitIconInk", ink);
        button->setIcon(icon);
        button->setProperty("summitTintedIcon", static_cast<qlonglong>(button->icon().cacheKey()));
    };
    for (QWidget* bar : { static_cast<QWidget*>(m_toolbar), m_sideBar, m_sideAddress })
        for (auto* button : bar->findChildren<QToolButton*>(Qt::FindDirectChildrenOnly))
            tint(button, m_toolbarInk);
    for (int i = 0; i < m_tabBar->count(); ++i)
        if (auto* close = qobject_cast<QToolButton*>(m_tabBar->tabButton(i, QTabBar::RightSide)))
            tint(close, i == m_tabBar->currentIndex() ? m_tabInk : QColor());
}

BrowserWindow::~BrowserWindow()
{
    // While the members still are: ~QWidget deletes the children after them,
    // and this panel clears m_downloadsShape as it goes.
    delete m_downloadsPanel;
    if (m_model) {
        auto* model = m_model;
        m_model = nullptr;
        browser().closeWindow(*model);
    }
}

void BrowserWindow::changeEvent(QEvent* event)
{
    // Extensions act in the window last used.
    if (event->type() == QEvent::ActivationChange && isActiveWindow() && m_model)
        browser().windowFocused(*m_model);
    else if (event->type() == QEvent::ActivationChange && m_model)
        browser().windowLeft(*m_model);
    // windows.Window.state, as the desktop changes it.
    if (event->type() == QEvent::WindowStateChange && m_model) {
        auto state = windowState();
        m_model->setState(state & Qt::WindowFullScreen ? "fullscreen" : state & Qt::WindowMinimized ? "minimized"
                : state & Qt::WindowMaximized ? "maximized" : "normal");
        reportCoverage();
    }
    QMainWindow::changeEvent(event);
}

// Out of view (#619): minimised. On X11 Qt tells no more: isExposed() stays
// false after a restore until something paints, and KWin tells clients nothing
// of windows covering theirs. On Wayland Qt drops the minimised state as soon
// as it has asked for it, and a window the compositor calls suspended
// (minimised, on another desktop) is one that is no longer exposed (#695).
void BrowserWindow::reportCoverage()
{
    if (!m_model)
        return;
    static const bool wayland = QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
    const auto* window = windowHandle();
    m_wasExposed = m_wasExposed || (window && window->isExposed());
    const bool suspended = wayland && m_wasExposed && window && !window->isExposed();
    browser().setWindowCovered(*m_model, isVisible() && (suspended || (windowState() & Qt::WindowMinimized)));
}

void BrowserWindow::setPagesOccluded(bool occluded)
{
    WebViewWidget::setWindowOccluded(this, occluded);
}

void BrowserWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    if (QObject* window = windowHandle(); window && m_chromeWindow != window) {
        m_chromeWindow = window;
        window->installEventFilter(this);
    }
    // A Tor window's page rounded to Tor Browser's steps once it is laid out (#556).
    if (m_model && m_model->isTor() && !m_torSized) {
        m_torSized = true;
        QTimer::singleShot(300, this, [this] { roundTorSize(); });
    }
}

void BrowserWindow::roundTorSize()
{
    // As air/OS's Tor windows and Tor Browser's letterboxing: the page's
    // size, which sites can read, is rounded down to steps of 200 x 100. A
    // window that fills the screen keeps its size.
    summit::desktop::Tab* tab = selectedTab();
    QWidget* page = tab ? static_cast<QWidget*>(pageWidget(*tab)) : nullptr;
    if (!page || isMaximized() || isFullScreen() || page->width() <= 0 || page->height() <= 0)
        return;
    const int chromeWidth = width() - page->width(), chromeHeight = height() - page->height();
    QSize available(1 << 14, 1 << 14);
    if (QScreen* display = screen())
        available = display->availableGeometry().size();
    const auto size = summit::tor::RoundedContentSize({ page->width(), page->height() },
        { available.width() - chromeWidth - 10, available.height() - chromeHeight - 40 });
    if (size.width == page->width() && size.height == page->height())
        return;
    if (log::Names())
        qInfo("Summit: Tor: window page %dx%d rounded to %dx%d", page->width(), page->height(), size.width, size.height);
    resize(size.width + chromeWidth, size.height + chromeHeight);
}

void BrowserWindow::closeEvent(QCloseEvent* event)
{
    if (m_model && browser().askBeforeClosing(*m_model, [this] { requestClose(); })) {
        event->ignore();
        return;
    }
    hideSuggestions();
    if (m_model) {
        frameSettled();
        auto* model = m_model;
        m_model = nullptr;
        browser().closeWindow(*model);
    }
    event->accept();
}

// ---------------------------------------------------------------- actions and menus

void BrowserWindow::buildActions()
{
    m_back = new QAction(navigationIcon(NavigationIcon::Back), QStringLiteral("Back"), this);
    m_back->setShortcuts({ QKeySequence(Qt::ALT | Qt::Key_Left), QKeySequence(Qt::Key_Back) });
    connect(m_back, &QAction::triggered, this, [this] {
        if (auto* tab = selectedTab())
            browser().goBack(*tab);
    });
    m_forward = new QAction(navigationIcon(NavigationIcon::Forward), QStringLiteral("Forward"), this);
    m_forward->setShortcuts({ QKeySequence(Qt::ALT | Qt::Key_Right), QKeySequence(Qt::Key_Forward) });
    connect(m_forward, &QAction::triggered, this, [this] {
        if (auto* tab = selectedTab())
            browser().goForward(*tab);
    });
    m_reload = new QAction(navigationIcon(NavigationIcon::Reload), QStringLiteral("Reload"), this);
    // The keys always reload; only the button stops while a page loads (#812).
    m_reloadKeys = new QAction(QStringLiteral("Reload"), this);
    m_reloadKeys->setShortcuts({ QKeySequence(Qt::CTRL | Qt::Key_R), QKeySequence(Qt::Key_F5) });
    connect(m_reloadKeys, &QAction::triggered, this, [this] {
        if (auto* tab = selectedTab())
            browser().reload(*tab);
    });
    addAction(m_reloadKeys);
    connect(m_reload, &QAction::triggered, this, [this] {
        if (auto* tab = selectedTab()) {
            if (tab->loading())
                browser().stop(*tab);
            else
                browser().reload(*tab);
        }
    });
    m_bookmark = new QAction(navigationIcon(NavigationIcon::Star), QStringLiteral("Bookmark This Page"), this);
    m_bookmark->setCheckable(true);
    m_bookmark->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    connect(m_bookmark, &QAction::triggered, this, [this] {
        if (auto* tab = selectedTab())
            browser().toggleBookmark(*tab);
        updateToolbar();
    });
    m_toolbar->addAction(m_back);
    m_toolbar->addAction(m_forward);
    m_toolbar->addAction(m_reload);
    // A middle click, or one with Ctrl: in a tab beside this one (#1370).
    struct BesideClicks final : QObject {
        using QObject::QObject;
        std::function<bool()> stops;
        std::function<void(bool front)> open;
        Qt::MouseButton down = Qt::NoButton;
        bool eventFilter(QObject* object, QEvent* event) override
        {
            if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonDblClick && event->type() != QEvent::MouseButtonRelease)
                return false;
            const auto* mouse = static_cast<QMouseEvent*>(event);
            if (event->type() == QEvent::MouseButtonRelease) {
                if (down == Qt::NoButton || mouse->button() != down)
                    return false;
                down = Qt::NoButton;
                if (static_cast<QWidget*>(object)->rect().contains(mouse->position().toPoint()))
                    // (The new tab may change the toolbar.)
                    QTimer::singleShot(0, this, [this, front = bool(mouse->modifiers() & Qt::ShiftModifier)] { open(front); });
                return true;
            }
            const bool middle = mouse->button() == Qt::MiddleButton;
            if (!middle && !(mouse->button() == Qt::LeftButton && (mouse->modifiers() & Qt::ControlModifier) && !stops()))
                return false;
            down = mouse->button();
            return true;
        }
    };
    using Step = summit::desktop::Window::Step;
    for (const auto& [action, step] : { std::pair { m_back, Step::Back }, { m_forward, Step::Forward }, { m_reload, Step::Copy } }) {
        auto* button = m_toolbar->widgetForAction(action);
        auto* clicks = new BesideClicks(button);
        clicks->stops = [this, step] { return step == Step::Copy && selectedTab() && selectedTab()->loading(); };
        clicks->open = [this, step](bool front) {
            if (auto* tab = selectedTab())
                m_model->openBeside(*tab, step, front);
        };
        button->installEventFilter(clicks);
    }
    // Their lists of pages (as air/OS's): a long press or a right click.
    for (QAction* action : { m_back, m_forward }) {
        auto* button = qobject_cast<QToolButton*>(m_toolbar->widgetForAction(action));
        if (!button)
            continue;
        const bool back = action == m_back;
        auto* list = new QMenu(button);
        connect(list, &QMenu::aboutToShow, this, [this, list, back] {
            list->clear();
            auto* tab = selectedTab();
            if (!tab)
                return;
            for (const auto& entry : browser().historyEntries(*tab, back)) {
                QString label = qt(entry.title.empty() ? entry.url : entry.title);
                if (label.size() > 60)
                    label = label.left(57) + QStringLiteral("…");
                const int offset = entry.offset;
                list->addAction(label, this, [this, offset] {
                    if (auto* tab = selectedTab())
                        browser().goToHistoryOffset(*tab, offset);
                });
            }
        });
        button->setMenu(list);
        button->setPopupMode(QToolButton::DelayedPopup);
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QToolButton::customContextMenuRequested, button, [button] { button->showMenu(); });
    }
}

// What only this interface has, beside the profile's settings.
static QSettings shellSettings()
{
    return QSettings(qt((browser().configDirectory() / "kde.conf").string()), QSettings::IniFormat);
}

void BrowserWindow::buildMenus()
{
    auto add = [this](QMenu* menu, const QString& text, QList<QKeySequence> keys, auto function, const char* icon = nullptr) {
        auto* action = menu->addAction(icon ? QIcon::fromTheme(QString::fromLatin1(icon)) : QIcon(), text);
        action->setShortcuts(keys);
        action->setShortcutContext(Qt::WindowShortcut);
        connect(action, &QAction::triggered, this, function);
        addAction(action);
        return action;
    };
    auto* file = menuBar()->addMenu(QStringLiteral("&File"));
    m_newTabAction = add(file, QStringLiteral("New &Tab"), { QKeySequence(Qt::CTRL | Qt::Key_T) }, [this] { browser().openNewTab(*m_model); }, "tab-new");
    // Containers (#528): none in private and Tor windows.
    // Filled again as extensions change them (containersChanged).
    if (!m_model->isPrivate()) {
        m_containersMenu = file->addMenu(QStringLiteral("New Container Ta&b"));
        containersChanged();
    }
    add(file, QStringLiteral("&New Window"), { QKeySequence(Qt::CTRL | Qt::Key_N) }, [] {
        Browser::shared().openWaitingSession(); // (only an app's or private windows are open, #978)
        auto* window = new BrowserWindow(false);
        window->window().newTab();
        window->show();
    }, "window-new");
    add(file, QStringLiteral("New &Private Window"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P) }, [] {
        auto* window = new BrowserWindow(true);
        window->window().newTab();
        window->show();
    }, "view-private");
    // Private windows with Tor (#556).
    add(file, QStringLiteral("New Pri&vate Window with Tor"), { QKeySequence(Qt::SHIFT | Qt::ALT | Qt::Key_N) }, [] {
        auto* window = new BrowserWindow(true, true);
        window->window().newTab();
        window->show();
    }, "security-high");
    if (!m_model->isTor())
        // For a quick search: a blank page, the address field ready.
        add(file, QStringLiteral("New S&mall Window"), { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N) },
            [this] { browser().openSmallWindow("about:blank", m_model->isPrivate(), 0); }, "window-new");
    if (m_model->isTor()) {
        add(file, QStringLiteral("New Tor Connection &for This Site"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_U) }, [this] {
            if (auto* tab = selectedTab())
                browser().newTorConnection(*tab);
        }, "view-refresh");
    }
    file->addSeparator();
    add(file, QStringLiteral("&Open File…"), { QKeySequence::Open }, [this] { browser().openFileIn(*m_model); }, "document-open");
    add(file, QStringLiteral("Open &Location"), { QKeySequence(Qt::CTRL | Qt::Key_L), QKeySequence(Qt::ALT | Qt::Key_D), QKeySequence(Qt::Key_F6) },
        [this] { focusAddressField(); }, "go-jump-locationbar");
    m_reopenTab = add(file, QStringLiteral("&Reopen Closed Tab"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T) }, [this] {
        // The newest closed tab or window.
        if (auto closed = browser().lastClosed())
            browser().reopen(*closed, m_model->isPrivate() ? nullptr : m_model);
    }, "edit-undo");
    file->addSeparator();
    add(file, QStringLiteral("&Save Page As…"), { QKeySequence::Save }, [this] { browser().savePageIn(*m_model); }, "document-save-as");
    add(file, QStringLiteral("Pr&int…"), { QKeySequence::Print }, [this] {
        if (auto* tab = selectedTab())
            browser().printTab(*tab, 0);
    }, "document-print");
    add(file, QStringLiteral("Save as P&DF…"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S) }, [this] { browser().savePageAsPDF(*m_model); },
        "application-pdf");
    addCaptures(file);
    file->addSeparator();
    // As air/OS's File menu (summit#145).
    add(file, QStringLiteral("S&hare…"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().sharePage(*tab);
    }, "document-share");
    add(file, QStringLiteral("&E-mail Page Address"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().emailPage(*tab);
    }, "mail-message-new");
    // This page to another device (#725).
    if (!m_model->isPrivate()) {
        auto* send = file->addMenu(QStringLiteral("Send to Device"));
        send->menuAction()->setVisible(false);
        connect(file, &QMenu::aboutToShow, this, [this, send] {
            send->clear();
            if (auto* tab = selectedTab(); tab && !tab->unrecorded())
                addSendToDevice(*send, tab->url(), tab->title());
            send->menuAction()->setVisible(!send->isEmpty());
        });
    }
    m_installApp = add(file, QStringLiteral("Install as &App…"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().webApps().install(*tab);
    }, "applications-internet");
    m_openInBrowser = add(file, QStringLiteral("&Open in Summit"), {}, [this] {
        if (auto* tab = selectedTab(); tab && !tab->url().empty())
            browser().openInBrowser(tab->url());
    }, "internet-web-browser");
    m_openInBrowser->setVisible(false);
    file->addSeparator();
    add(file, QStringLiteral("Import from Another Browser…"), {}, [this] { showImport(); }, "document-import");
    add(file, QStringLiteral("E&xport Bookmarks…"), {}, [this] { browser().exportBookmarksIn(*m_model); }, "document-export");
    add(file, QStringLiteral("Export Spaces…"), {}, [this] { browser().exportSpacesIn(*m_model); }, "document-export");
    file->addSeparator();
    // Profiles (#157): each opens a window of its own Summit.
    auto* profiles = file->addMenu(QIcon::fromTheme(QStringLiteral("system-users")), QStringLiteral("Pro&files"));
    connect(profiles, &QMenu::aboutToShow, this, [this, profiles] {
        profiles->clear();
        for (const auto& entry : browser().profiles().entries) {
            const bool mine = entry.id == summit::desktop::CurrentProfileID();
            auto* action = profiles->addAction(qt(mine ? entry.name + " (this window's)" : entry.name));
            const std::string id = entry.id;
            connect(action, &QAction::triggered, this, [this, id] {
                if (auto error = browser().openProfile(id); !error.empty())
                    QMessageBox::warning(this, QStringLiteral("Profiles"), qt(error));
            });
        }
        profiles->addSeparator();
        connect(profiles->addAction(QStringLiteral("&New Profile…")), &QAction::triggered, this, [this] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, QStringLiteral("New Profile"),
                QStringLiteral("A profile has its own history, bookmarks, settings, extensions, cookies and website data, in windows "
                               "of its own.\n\nName:"),
                QLineEdit::Normal, QString(), &ok);
            if (!ok)
                return;
            std::string id;
            auto error = browser().createProfile(name.toStdString(), id);
            if (error.empty())
                error = browser().openProfile(id);
            if (!error.empty())
                QMessageBox::warning(this, QStringLiteral("Profiles"), qt(error));
        });
        // As air/OS's: Settings, whose General tab has the profiles.
        connect(profiles->addAction(QStringLiteral("&Manage Profiles…")), &QAction::triggered, this, [this] { showPreferences(this); });
    });
    m_mergeWindows = add(file, QStringLiteral("Mer&ge All Windows"), {}, [this] { mergeWindows(); }, "window-duplicate");
    // As air/OS's Window menu (#430).
    add(file, QStringLiteral("Loc&k Private Windows"), {}, [] { browser().lockPrivateWindows(); }, "object-locked");
    m_muteSite = new QAction(QStringLiteral("Mute Site"), this);
    connect(m_muteSite, &QAction::triggered, this, [this] {
        if (auto* tab = selectedTab())
            toggleMuteSite(tab->id());
    });
    file->addSeparator();
    add(file, QStringLiteral("Close &Window"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_W) }, [this] { close(); }, "window-close");
    add(file, QStringLiteral("&Close Tab"), { QKeySequence(Qt::CTRL | Qt::Key_W), QKeySequence(Qt::CTRL | Qt::Key_F4) }, [this] {
        if (auto* tab = selectedTab())
            m_model->closeByUser(*tab);
    }, "tab-close");
    add(file, QStringLiteral("&Quit"), { QKeySequence(Qt::CTRL | Qt::Key_Q) }, [] {
        auto quit = [] {
            browser().quit();
            QApplication::closeAllWindows();
            QApplication::quit();
        };
        // Once the question's own window is gone.
        if (!browser().askBeforeQuitting([quit] { QTimer::singleShot(0, qApp, quit); }))
            quit();
    }, "application-exit");

    auto* edit = menuBar()->addMenu(QStringLiteral("&Edit"));
    addTabEditMenu(edit);
    pageMayUse("find", add(edit, QStringLiteral("&Find…"), { QKeySequence::Find, QKeySequence(Qt::Key_Slash) }, [this] { showFindBar(true); }, "edit-find"));
    add(edit, QStringLiteral("Find and &Replace…"), {}, [this] { showReplaceBar(true); }, "edit-find-replace");
    pageMayUse("find", add(edit, QStringLiteral("Find &Next"), { QKeySequence::FindNext }, [this] { findAgain(true); }, "go-down-search"));
    pageMayUse("find", add(edit, QStringLiteral("Find Pre&vious"), { QKeySequence::FindPrevious }, [this] { findAgain(false); }, "go-up-search"));
    add(edit, QStringLiteral("&Use Selection for Find"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().selectionForFind(*tab, [window = QPointer<BrowserWindow>(this)](const std::string& text) {
                if (window)
                    window->useForFind(text);
            });
    });
    add(edit, QStringLiteral("&Jump to Selection"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().jumpToSelection(*tab);
    });
    edit->addSeparator();
    // Copy Address, Copy as Markdown (Zen's keys; nothing else here has
    // Ctrl+Shift+C) and Copy Link with Highlight (#644).
    add(edit, QStringLiteral("Copy &Address"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C) }, [this] {
        const auto address = selectedTab() ? browser().sharingAddress(*selectedTab(), false) : std::string();
        if (address.empty())
            return;
        QGuiApplication::clipboard()->setText(qt(address));
        showStatus(QStringLiteral("Copied the page’s address"), 4000);
    }, "edit-copy");
    // Not Ctrl+Shift+L: Bitwarden fills a login with it (#1045).
    add(edit, QStringLiteral("Copy &Clean Link"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::ALT | Qt::Key_L) }, [this] {
        // The page's address without its tracking parameters (#324).
        if (auto* tab = selectedTab(); tab && !tab->url().empty()) {
            QGuiApplication::clipboard()->setText(qt(browser().protections().cleanForSharing(tab->url())));
            showStatus(QStringLiteral("Copied a clean link to the page"), 4000);
        }
    }, "edit-copy-path");
    add(edit, QStringLiteral("Copy Link with &Highlight"), {}, [this] { copyLinkWithHighlight(); }, "draw-highlight");
    add(edit, QStringLiteral("Copy as &Markdown"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::ALT | Qt::Key_C) }, [this] {
        auto* tab = selectedTab();
        const auto address = tab ? browser().sharingAddress(*tab, false) : std::string();
        if (address.empty())
            return;
        QGuiApplication::clipboard()->setText(qt(summit::MarkdownLink(tab->title(), address, tab->url())));
        showStatus(QStringLiteral("Copied the page as a Markdown link"), 4000);
    }, "text-markdown");
    add(edit, QStringLiteral("F&orce Paste"), {}, [this] { forcePaste(); }, "edit-paste");
    // As air/OS's Edit › Speech.
    edit->addSeparator();
    auto* speech = edit->addMenu(QStringLiteral("S&peech"));
    add(speech, QStringLiteral("&Start Speaking"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().speak(*tab, true);
    }, "media-playback-start");
    add(speech, QStringLiteral("S&top Speaking"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().speak(*tab, false);
    }, "media-playback-stop");
    // As air/OS's Edit menu (also Preferences › General).
    auto* spelling = edit->addAction(QStringLiteral("Check Spelling While &Typing"));
    spelling->setCheckable(true);
    connect(edit, &QMenu::aboutToShow, spelling, [spelling] { spelling->setChecked(browser().profile().spellChecking); });
    connect(spelling, &QAction::triggered, this, [](bool on) {
        browser().profile().spellChecking = on;
        browser().applySettings();
        browser().saveSoon();
    });

    auto* view = menuBar()->addMenu(QStringLiteral("&View"));
    add(view, QStringLiteral("Zoom &In"), { QKeySequence(Qt::CTRL | Qt::Key_Plus), QKeySequence(Qt::CTRL | Qt::Key_Equal) }, [this] {
        if (auto* tab = selectedTab())
            browser().zoom(*tab, 1);
    }, "zoom-in");
    add(view, QStringLiteral("Zoom &Out"), { QKeySequence(Qt::CTRL | Qt::Key_Minus) }, [this] {
        if (auto* tab = selectedTab())
            browser().zoom(*tab, -1);
    }, "zoom-out");
    add(view, QStringLiteral("&Actual Size"), { QKeySequence(Qt::CTRL | Qt::Key_0) }, [this] {
        if (auto* tab = selectedTab())
            browser().zoom(*tab, 0);
    }, "zoom-original");
    add(view, QStringLiteral("&Full Screen"), { QKeySequence(Qt::Key_F11) }, [this] {
        setWindowState(windowState() ^ Qt::WindowFullScreen);
    }, "view-fullscreen");
    view->addSeparator();
    // The toolbar button's action has the keys, which this shows, and is Stop
    // while a page loads.
    auto* reload = add(view, QStringLiteral("&Reload"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().reload(*tab);
    });
    connect(view, &QMenu::aboutToShow, reload, [this, reload] {
        const auto key = m_reload->shortcut().toString(QKeySequence::NativeText);
        reload->setText(key.isEmpty() ? QStringLiteral("&Reload") : QStringLiteral("&Reload\t") + key);
    });
    add(view, QStringLiteral("Reload Ignorin&g Cache"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R), QKeySequence(Qt::SHIFT | Qt::Key_F5) }, [this] {
        if (auto* tab = selectedTab())
            browser().reload(*tab, true);
    });
    add(view, QStringLiteral("&Stop"), { QKeySequence(Qt::Key_Escape) }, [this] {
        // From bars that Compact Mode hides, back to the page (#686).
        if (m_model->chromeHides() && focusInChrome()) {
            focusPage();
            return;
        }
        if (auto* tab = selectedTab())
            browser().stop(*tab);
    }, "process-stop");
    view->addSeparator();
    m_bookmarksBarToggle = add(view, QStringLiteral("&Bookmarks Bar"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B) }, [] {
        browser().setBookmarksBarShown(!browser().bookmarksBarShown());
    });
    m_bookmarksBarToggle->setCheckable(true);
    m_bookmarksBarToggle->setChecked(browser().bookmarksBarShown());
    m_verticalTabs = add(view, QStringLiteral("&Vertical Tabs"), { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V) }, [] {
        browser().setVerticalTabs(!browser().profile().verticalTabs);
    });
    m_verticalTabs->setCheckable(true);
    m_collapseTabs = add(view, QStringLiteral("Collaps&e Sidebar"), { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_B) }, [] {
        browser().setVerticalTabsCollapsed(!browser().profile().verticalTabsCollapsed);
    });
    m_collapseButton->setDefaultAction(m_collapseTabs);
    m_sidebarSides = new QActionGroup(this);
    auto* sides = view->addMenu(QStringLiteral("S&idebar"));
    for (const bool right : { false, true }) {
        auto* side = sides->addAction(right ? QStringLiteral("&Right") : QStringLiteral("&Left"), this, [right] { browser().setSidebarOnRight(right); });
        side->setCheckable(true);
        side->setData(right);
        m_sidebarSides->addAction(side);
    }
    // Compact Mode and Focus Mode (#686), as air/OS's.
    m_compactMode = add(view, QStringLiteral("Compact &Mode"), { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S) }, [this] {
        m_model->setCompactMode(!m_model->compactMode());
        m_compactMode->setChecked(m_model->compactMode());
    });
    m_compactMode->setCheckable(true);
    m_focusMode = add(view, QStringLiteral("Foc&us Mode"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F) }, [this] {
        m_model->setFocusMode(!m_model->focusMode());
        m_focusMode->setChecked(m_model->focusMode());
    });
    m_focusMode->setCheckable(true);
    auto* site = new QMenu(QStringLiteral("T&his Site"), view);
    // This site's look (#637), as the toolbar's paintbrush.
    add(site, QStringLiteral("Page &Tweaks…"), {}, [this] { showTweaksPanel(); }, "draw-brush");
    // Hardened mode for the selected page's site (#456), checked as the
    // profile says (updateToolbar).
    m_hardened = add(site, QStringLiteral("&Hardened Mode for This Site"), {}, [this](bool on) {
        if (auto* tab = selectedTab())
            browser().setSiteHardened(*tab, on);
        updateToolbar();
    }, "security-high");
    m_hardened->setCheckable(true);
    installPageTools(view, site);
    view->addSeparator();
    // Spaces (#685): filled as it opens. Air/OS's keys are the desktops'
    // (Ctrl+Alt and Ctrl+Super with the arrows), so Page Up and Down.
    m_nextSpace = new QAction(QStringLiteral("Ne&xt Space"), this);
    m_nextSpace->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_PageDown));
    connect(m_nextSpace, &QAction::triggered, this, [this] { m_model->switchSpace(1); });
    m_previousSpace = new QAction(QStringLiteral("&Previous Space"), this);
    m_previousSpace->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_PageUp));
    connect(m_previousSpace, &QAction::triggered, this, [this] { m_model->switchSpace(-1); });
    addAction(m_nextSpace);
    addAction(m_previousSpace);
    m_spacesMenu = view->addMenu(QStringLiteral("Spa&ces"));
    connect(m_spacesMenu, &QMenu::aboutToShow, this, [this] { spacesMenuOpens(); });
    // Tab tiling (#336).
    {
        auto* tiling = view->addMenu(QStringLiteral("&Tiling"));
        add(tiling, QStringLiteral("Tile with &Previous Tab"), {}, [this] {
            auto* tab = selectedTab();
            const auto strip = m_model->stripTabs();
            const auto at = std::find(strip.begin(), strip.end(), tab);
            if (at == strip.end() || at == strip.begin()) {
                tileWithMessage("There is no tab before this one.");
                return;
            }
            tileWithMessage(m_model->tile(*tab, **(at - 1)));
        });
        add(tiling, QStringLiteral("&Untile"), {}, [this] {
            if (auto* tab = selectedTab())
                m_model->endTiling(*tab);
        });
        tiling->addSeparator();
        const std::pair<const char*, summit::TileArrangement> arrangements[] = { { "&Side by Side", summit::TileArrangement::SideBySide },
            { "S&tacked", summit::TileArrangement::Stacked }, { "&Grid", summit::TileArrangement::Grid } };
        for (const auto& [label, arrangement] : arrangements) {
            const auto chosen = arrangement;
            add(tiling, QString::fromUtf8(label), {}, [this, chosen] {
                if (auto* tab = selectedTab())
                    m_model->arrangeTiling(*tab, chosen);
            });
        }
        tiling->addSeparator();
        add(tiling, QStringLiteral("&Next Tile"), { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_BracketRight) }, [this] { m_model->stepTile(1); });
        add(tiling, QStringLiteral("P&revious Tile"), { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_BracketLeft) }, [this] { m_model->stepTile(-1); });
        add(tiling, QStringLiteral("&Follower Mode"), {}, [this] {
            // Links clicked in this tile load in the next one; again: off.
            auto* tab = selectedTab();
            const auto* tiled = tab ? m_model->tilingOf(*tab) : nullptr;
            if (!tiled) {
                tileWithMessage("Follower mode is for a tiled tab.");
                return;
            }
            const bool on = tiled->leader != static_cast<int64_t>(tab->id());
            m_model->setFollower(*tab, on);
            if (on && !m_model->tilingOf(*tab)->leader)
                tileWithMessage("Follower mode is for two tiles.");
        });
    }
    // View › Sidebar, as air/OS's: the extensions' sidebars (#389).
    {
        auto* sidebar = view->addMenu(QStringLiteral("Si&debar"));
        connect(sidebar, &QMenu::aboutToShow, this, [this, sidebar] {
            sidebar->clear();
            auto& extensions = browser().extensions();
            const auto shown = extensions.shownSidebar(*m_model);
            const bool allowed = extensions.sidebarAllowed(*m_model);
            const auto sidebars = allowed ? extensions.sidebars() : std::vector<summit::desktop::Extensions::Sidebar>();
            for (const auto& item : sidebars) {
                auto* action = sidebar->addAction(qt(item.title));
                action->setCheckable(true);
                action->setChecked(item.extension == shown);
                connect(action, &QAction::triggered, this, [this, extension = item.extension] {
                    browser().extensions().toggleSidebar(*m_model, extension);
                });
            }
            if (sidebars.empty())
                sidebar->addAction(allowed ? QStringLiteral("No Extension Has a Sidebar") : QStringLiteral("No Sidebar in This Window"))->setEnabled(false);
            sidebar->addSeparator();
            auto* close = sidebar->addAction(QStringLiteral("&Close Sidebar"));
            close->setEnabled(!shown.empty());
            connect(close, &QAction::triggered, this, [this] { browser().extensions().closeSidebar(*m_model); });
        });
    }
    if (!m_model->isPrivate())
        add(view, QStringLiteral("New &Live Folder…"), {}, [this] { editLiveFolder({}); });
    view->addSeparator();
    view->addAction(m_reader);
    // How its articles look (#1366), also on its button.
    auto* look = view->addMenu(QStringLiteral("Reader Appeara&nce"));
    connect(look, &QMenu::aboutToShow, this, [this, look] { fillReaderMenu(look); });
    if (auto* button = m_toolbar->widgetForAction(m_reader)) {
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QWidget::customContextMenuRequested, this, [this, button](const QPoint& at) {
            auto* menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            fillReaderMenu(menu);
            menu->popup(button->mapToGlobal(at));
        });
    }
    // The page's largest video (as air/OS's View menu).
    add(view, QStringLiteral("&Picture in Picture"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().pictureInPicture().startLargest(*tab);
    }, "view-restore");
    // What is kept for the page's site.
    view->addMenu(site);
    // Accessibility aids, as air/OS's View menu (Browser::setAid).
    {
        auto* aids = view->addMenu(QStringLiteral("Accessibilit&y"));
        using Aid = summit::desktop::Browser::Aid;
        const std::pair<const char*, Aid> entries[] = { { "&Caret Browsing", Aid::CaretBrowsing }, { "&Zoom Text Only", Aid::ZoomTextOnly },
            { "&Reduce Motion", Aid::ReduceMotion }, { "Increase &Contrast", Aid::IncreaseContrast }, { "&Override Page Colors", Aid::OverrideColors } };
        for (const auto& [label, aid] : entries) {
            const Aid which = aid;
            auto* action = aids->addAction(QString::fromUtf8(label), this, [which] { browser().setAid(which, !browser().aid(which)); });
            action->setCheckable(true);
            action->setChecked(browser().aid(which));
            if (which == Aid::CaretBrowsing)
                action->setShortcut(QKeySequence(Qt::Key_F7));
            m_aidActions.push_back({ action, static_cast<int>(which) });
        }
    }

    auto* go = menuBar()->addMenu(QStringLiteral("&Go"));
    go->addAction(m_back);
    go->addAction(m_forward);
    add(go, QStringLiteral("&Home"), { QKeySequence(Qt::ALT | Qt::Key_Home) }, [this] { m_model->go(browser().homeUrl()); }, "go-home");
    add(go, QStringLiteral("Show Histor&y"), { QKeySequence(Qt::CTRL | Qt::Key_H) }, [this] {
        browser().pages().show(*m_model, summit::kHistoryPage);
    }, "view-history");
    // Other devices' tabs (#725).
    if (!m_model->isPrivate())
        add(go, QStringLiteral("Tabs from Other &Devices"), {}, [this] { showDeviceTabs(); }, "computer");
    // Tabs the clean-up closed (#633), newest first; filled as it opens.
    if (!m_model->isPrivate()) {
        auto* cleaned = go->addMenu(QStringLiteral("Recently &Cleaned"));
        connect(cleaned, &QMenu::aboutToShow, this, [this, cleaned] {
            cleaned->clear();
            const auto pages = browser().cleanedMenu();
            for (const auto& [id, name] : pages) {
                QString label = qt(name);
                if (label.size() > 60)
                    label = label.left(57) + QStringLiteral("…");
                cleaned->addAction(label.replace(QLatin1Char('&'), QStringLiteral("&&")), this, [this, id] {
                    browser().reopenCleaned(*m_model, id);
                });
            }
            if (pages.empty())
                cleaned->addAction(QStringLiteral("No Tabs Cleaned Up"))->setEnabled(false);
            cleaned->addSeparator();
            cleaned->addAction(QStringLiteral("Show All…"), this, [this] { browser().pages().show(*m_model, summit::kArchivePage); });
        });
    }
    add(go, QStringLiteral("C&lear History and Website Data…"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Delete) },
        [this] { showClearDataDialog(this); }, "edit-clear-history");
    add(go, QStringLiteral("Show &Feeds"), {}, [this] {
        browser().feeds().show(*m_model);
    }, "application-rss+xml");
    // What the toolbar has buttons for while there is one: with the address
    // field in the sidebar only the menus do.
    auto* pageFeeds = add(go, QStringLiteral("Feeds of This Page…"), {}, [this] { m_feedButton->click(); }, "application-rss+xml");
    auto* onion = add(go, QStringLiteral("Open .onion Address"), {}, [this] { m_onion->trigger(); });
    connect(go, &QMenu::aboutToShow, this, [this, pageFeeds, onion] {
        pageFeeds->setVisible(m_feedAction->isVisible());
        onion->setVisible(m_onion->isVisible());
    });
    go->addSeparator();
    add(go, QStringLiteral("&Next Tab"), { QKeySequence(Qt::CTRL | Qt::Key_Tab), QKeySequence(Qt::CTRL | Qt::Key_PageDown) }, [this] {
        m_model->selectBeside(1);
    }, "go-next-view-page");
    add(go, QStringLiteral("&Previous Tab"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), QKeySequence(Qt::CTRL | Qt::Key_PageUp) }, [this] {
        m_model->selectBeside(-1);
    }, "go-previous-view-page");
    for (int i = 1; i <= 9; ++i) {
        auto* action = new QAction(this);
        action->setShortcuts({ QKeySequence(Qt::ALT | (Qt::Key_0 + i)), QKeySequence(Qt::CTRL | (Qt::Key_0 + i)) });
        connect(action, &QAction::triggered, this, [this, i] { m_model->selectNumber(i); });
        addAction(action);
    }

    auto* bookmarks = menuBar()->addMenu(QStringLiteral("&Bookmarks"));
    bookmarks->addAction(m_bookmark);
    add(bookmarks, QStringLiteral("Add to Bookmarks &Bar"), {}, [this] {
        if (auto* tab = selectedTab())
            if (auto message = browser().addToBookmarksBar(*tab); !message.empty())
                showNotice(qt(message));
    }, "bookmark-new");
    add(bookmarks, QStringLiteral("&Edit Bookmark…"), {}, [this] {
        if (auto* tab = selectedTab())
            editBookmark(browser().bookmarkOf(*tab));
    }, "bookmark-edit");
    add(bookmarks, QStringLiteral("Add to &Folder…"), {}, [this] { addToFolder(); }, "folder-bookmark");
    add(bookmarks, QStringLiteral("Show &All Bookmarks"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O) }, [this] {
        browser().pages().show(*m_model, summit::kBookmarksPage);
    }, "bookmarks-organize");
    bookmarks->addSeparator();
    m_addReadingList = add(bookmarks, QStringLiteral("Add to &Reading List"), { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_D) }, [this] {
        if (auto* tab = selectedTab()) {
            auto message = browser().pages().addToReadingList(*tab);
            if (!message.empty())
                showNotice(qt(message));
        }
    }, "mail-mark-unread");
    auto* readingList = bookmarks->addMenu(QIcon::fromTheme(QStringLiteral("view-list-text")), QStringLiteral("Reading &List"));
    connect(readingList, &QMenu::aboutToShow, this, [this, readingList] {
        // Show Reading List, then the unread pages, newest first.
        readingList->clear();
        readingList->addAction(QStringLiteral("Show Reading List"), this, [this] {
            browser().pages().show(*m_model, summit::kReadingListPage);
        });
        readingList->addSeparator();
        auto unread = browser().pages().unread();
        if (unread.empty())
            readingList->addAction(QStringLiteral("No Unread Pages"))->setEnabled(false);
        for (const auto& item : unread) {
            QString id = qt(item.id);
            readingList->addAction(qt(item.title).left(80), this, [this, id] {
                if (auto* tab = selectedTab())
                    browser().pages().openReadingListItem(*tab, id.toStdString());
            });
        }
        if (size_t count = browser().pages().unreadCount(); count > unread.size())
            readingList->addAction(QStringLiteral("All %1 Unread Pages…").arg(count), this, [this] {
                browser().pages().show(*m_model, summit::kReadingListPage);
            });
    });
    // A placeholder so the menu has an arrow before it is first shown.
    readingList->addAction(QStringLiteral("Show Reading List"));
    bookmarks->addSeparator();
    connect(bookmarks, &QMenu::aboutToShow, this, [this, bookmarks, kept = bookmarks->actions().size()] {
        // The bookmarks, newest at the end, as the profile keeps them.
        const auto actions = bookmarks->actions();
        for (auto i = kept; i < actions.size(); ++i) {
            bookmarks->removeAction(actions[i]);
            delete actions[i];
        }
        auto pages = browser().profile().bookmarks.Pages();
        size_t shown = 0;
        for (auto it = pages.rbegin(); it != pages.rend() && shown < 30; ++it, ++shown) {
            QString title = qt(it->title.empty() ? summit::ShortAddress(it->url) : it->title);
            QString url = qt(it->url);
            if (const auto* query = summit::IsBookmarkQueryURL(it->url) ? browser().profile().bookmarks.FindURL(it->url) : nullptr) {
                // A smart folder: its live results (the submenu goes with its item).
                auto* sub = bookmarks->addMenu(QIcon::fromTheme(QStringLiteral("folder-saved-search")), title);
                connect(sub->menuAction(), &QObject::destroyed, sub, &QObject::deleteLater);
                FillBookmarkMenuLive(sub, query->id, this, [this](const std::string& page) { m_model->go(page); },
                    [this](int64_t folder) { browser().openFolderInTabs(*m_model, folder); });
                continue;
            }
            bookmarks->addAction(title, this, [this, url] { m_model->go(url.toStdString()); });
        }
    });

    auto* tools = menuBar()->addMenu(QStringLiteral("&Tools"));
    add(tools, QStringLiteral("&Downloads"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Y) }, [this] { showDownloads(); }, "folder-downloads");
    add(tools, QStringLiteral("&Extensions"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A) }, [this] { showExtensions(); }, "preferences-plugin");
    // What the protections did in the last 30 days (#342, #483).
    add(tools, QStringLiteral("&Privacy Report"), {}, [this] { m_model->newTab(summit::desktop::Browser::kPrivacyReportURL, true, selectedTab()); },
        "security-high");
    // Summit's processes, their CPU and memory (#640); Chrome's and air/OS's key.
    add(tools, QStringLiteral("Task &Manager"), { QKeySequence(Qt::SHIFT | Qt::Key_Escape) }, [this] { showTaskManager(this); },
        "utilities-system-monitor");
    tools->addSeparator();
    auto* vpn = m_vpnButton->menu();
    vpn->setTitle(QStringLiteral("VPN"));
    tools->addMenu(vpn);
    connect(tools, &QMenu::aboutToShow, this, [this, vpn] { vpn->menuAction()->setVisible(m_vpnAction->isVisible()); });
    add(tools, QStringLiteral("&Translate Page…"), {}, [this] {
        if (auto* tab = selectedTab())
            browser().translation().translatePage(*tab);
    }, "languages");
    add(tools, QStringLiteral("Translate Te&xt…"), {}, [this] { showTranslateText(); }, "languages");
    add(tools, QStringLiteral("Add Searc&h Engine…"), {}, [this] { addSearchEngine(); }, "edit-find");
    tools->addSeparator();
    m_viewSource = add(tools, QStringLiteral("View Page &Source"), { QKeySequence(Qt::CTRL | Qt::Key_U) }, [this] {
        if (auto* tab = selectedTab()) {
            auto message = browser().pages().viewSource(*tab);
            if (!message.empty())
                showNotice(QString::fromStdString(message));
        }
    }, "text-html");
    add(tools, QStringLiteral("Web &Inspector"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I), QKeySequence(Qt::Key_F12) }, [this] {
        // The Web Inspector's own window (main.cpp, InspectorWindow).
        if (auto* tab = selectedTab())
            browser().showInspector(*tab);
    }, "tools-report-bug");
    // Responsive Design Mode (#155): Firefox's and Chrome's keys, and
    // air/OS's Shift+Alt+M.
    add(tools, QStringLiteral("&Responsive Design Mode"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M), QKeySequence(Qt::SHIFT | Qt::ALT | Qt::Key_M) }, [this] {
        auto* tab = selectedTab();
        if (!tab)
            return;
        auto state = tab->responsive().active ? tab->responsive() : m_model->lastResponsive;
        state.active = !tab->responsive().active;
        browser().setResponsive(*tab, state);
    }, "smartphone");

    auto* settings = menuBar()->addMenu(QStringLiteral("&Settings"));
    // Remembered, for every window.
    m_showMenuBar = add(settings, QStringLiteral("Show &Menubar"), { QKeySequence(Qt::CTRL | Qt::Key_M) }, [](bool shown) {
        shellSettings().setValue(QStringLiteral("ShowMenubar"), shown);
        for (auto* widget : QApplication::topLevelWidgets())
            if (auto* window = dynamic_cast<BrowserWindow*>(widget)) {
                window->m_showMenuBar->setChecked(shown);
                window->showChromeParts();
            }
    });
    m_showMenuBar->setCheckable(true);
    m_showMenuBar->setChecked(shellSettings().value(QStringLiteral("ShowMenubar"), false).toBool());
    settings->addSeparator();
    add(settings, QStringLiteral("Configure &Keyboard Shortcuts…"), {}, [this] { showPreferences(this, "shortcuts"); }, "configure-shortcuts");
    add(settings, QStringLiteral("Configure &Summit…"), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Comma) }, [this] { showPreferences(this); }, "configure");

    auto* help = menuBar()->addMenu(QStringLiteral("&Help"));
    // As GNOME's Keyboard Shortcuts window: every menu command with keys,
    // by menu, read from the menus themselves so it never goes stale.
    add(help, QStringLiteral("&Keyboard Shortcuts"), { QKeySequence(Qt::CTRL | Qt::Key_Question), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Slash) }, [this] {
        auto* dialog = new QDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(QStringLiteral("Keyboard Shortcuts"));
        auto* layout = new QVBoxLayout(dialog);
        auto* tree = new QTreeWidget(dialog);
        tree->setColumnCount(2);
        tree->setHeaderLabels({ QStringLiteral("Command"), QStringLiteral("Keys") });
        tree->setRootIsDecorated(false);
        std::function<void(QMenu*, const QString&)> collect = [&](QMenu* menu, const QString& prefix) {
            for (QAction* action : menu->actions()) {
                if (action->menu()) {
                    collect(action->menu(), prefix + action->text().remove(QLatin1Char('&')) + QStringLiteral(" › "));
                    continue;
                }
                if (action->isSeparator() || action->shortcuts().isEmpty())
                    continue;
                QStringList keys;
                for (const auto& key : action->shortcuts())
                    keys << key.toString(QKeySequence::NativeText);
                auto* item = new QTreeWidgetItem(tree, { prefix + action->text().remove(QLatin1Char('&')), keys.join(QStringLiteral(", ")) });
                item->setToolTip(0, item->text(0));
            }
        };
        for (QAction* top : menuBar()->actions()) {
            if (top->menu())
                collect(top->menu(), top->text().remove(QLatin1Char('&')) + QStringLiteral(" › "));
        }
        // Keys no menu shows.
        new QTreeWidgetItem(tree, { QStringLiteral("Select tab 1 to 8, the last tab"), QStringLiteral("Alt+1 … Alt+9, Ctrl+1 … Ctrl+9") });
        tree->resizeColumnToContents(0);
        layout->addWidget(tree);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
        connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
        layout->addWidget(buttons);
        dialog->resize(640, 560);
        dialog->show();
    }, "input-keyboard");
    // First-run setup again (#647), as in GNOME's More Tools.
    add(help, QStringLiteral("Run &Setup Again…"), {}, [this] { showFirstRun(false); }, "preferences-system");
    // As air/OS's: the outcome in the window, up to date too.
    add(help, QStringLiteral("Check for &Updates…"), {}, [this] { browser().checkForUpdates(true, m_model); }, "system-software-update");
    help->addSeparator();
    add(help, QStringLiteral("Report &Bug…"), {}, [this] { m_model->newTab("https://github.com/airos-works/summit/issues"); }, "tools-report-bug");
    help->addSeparator();
    add(help, QStringLiteral("&About Summit"), {}, [this] {
        QMessageBox::about(this, QStringLiteral("About Summit"),
            QStringLiteral("<h3>Summit %1</h3><p>A fast, private web browser.</p><p>WebKit %2.%3.%4</p>"
                           "<p><a href=\"https://summitbrowser.works\">summitbrowser.works</a></p>"
                           "<p>Summit is free software under the MIT License. WebKit has the LGPL 2.1 and BSD licenses. "
                           "Qt %5 has the LGPL 3.</p>")
                .arg(QStringLiteral(SUMMIT_VERSION))
                .arg(webkit_get_major_version())
                .arg(webkit_get_minor_version())
                .arg(webkit_get_micro_version())
                .arg(QString::fromLatin1(qVersion())));
    }, "help-about");
    const auto actions = menuActions();
    const QScopedValueRollback known(m_menuActions, &actions);
    for (const auto id : summit::desktop::PageKeyCommands())
        if (auto* action = shortcutAction(id); action && !action->property("summitPageKey").isValid())
            pageMayUse(id, action);
    pageMayUse("save-page", shortcutAction("save-pdf"));
    // The keys the user gave commands (#642).
    applyShortcuts();
}

void BrowserWindow::pageMayUse(std::string_view command, QAction* action)
{
    if (!action)
        return;
    action->setProperty("summitPageKey", qt(std::string(command)));
    m_pageKeyActions.push_back(action);
}

bool BrowserWindow::offerKey(const QKeyEvent& event)
{
    auto* tab = selectedTab();
    auto* page = tab ? pageWidget(*tab) : nullptr;
    if (!page || !page->hasFocus() || !(event.modifiers() & Qt::ControlModifier))
        return false;
    // Ctrl++ needs Shift on many keyboards, and the keypad has a plus too.
    const auto modifiers = event.modifiers() & ~Qt::KeypadModifier;
    const auto key = static_cast<Qt::Key>(event.key());
    const bool letter = key >= Qt::Key_A && key <= Qt::Key_Z;
    const QKeySequence pressed(QKeyCombination(modifiers, key)), unshifted(QKeyCombination(modifiers & ~Qt::ShiftModifier, key));
    for (auto* action : m_pageKeyActions) {
        const auto keys = action->shortcuts();
        if (!action->isEnabled() || (!keys.contains(pressed) && (letter || !keys.contains(unshifted))))
            continue;
        summit::desktop::PageKey offer;
        offer.keyval = event.nativeVirtualKey();
        offer.command = action->property("summitPageKey").toString().toStdString();
        offer.keysLabel = pressed.toString(QKeySequence::NativeText).toStdString();
        QString label = action->text();
        label.remove(QLatin1Char('&')).remove(QStringLiteral("…"));
        offer.label = label.toStdString();
        // Only while the page is still the one that is shown.
        offer.run = [self = QPointer<BrowserWindow>(this), action = QPointer<QAction>(action), view = page->webView()] {
            auto* tab = self && self->windowIfOpen() ? self->selectedTab() : nullptr;
            if (tab && action && tab->view() == view)
                action->trigger();
        };
        offer.notice = [self = QPointer<BrowserWindow>(this)](const std::string& text) {
            if (self)
                self->showStatus(qt(text), int(summit::shortcuts::kPressAgainMs));
        };
        return summit::desktop::OfferKey(page->webView(), std::move(offer));
    }
    return false;
}

// ---------------------------------------------------------------- lookup

Tab* BrowserWindow::selectedTab() const
{
    return m_model ? m_model->selected() : nullptr;
}

Tab* BrowserWindow::tabAt(int index) const
{
    if (!m_model || index < 0 || index >= m_tabBar->count())
        return nullptr;
    return m_model->find(m_tabBar->tabData(index).toULongLong());
}

int BrowserWindow::indexOf(const Tab& tab) const
{
    for (int i = 0; i < m_tabBar->count(); ++i) {
        if (m_tabBar->tabData(i).toULongLong() == tab.id())
            return i;
    }
    return -1;
}

QWidget* BrowserWindow::container(const Tab& tab) const
{
    return static_cast<QWidget*>(tab.interfaceData);
}

WebViewWidget* BrowserWindow::pageWidget(const Tab& tab) const
{
    auto* box = container(tab);
    if (!box)
        return nullptr;
    if (auto* page = box->findChild<WebViewWidget*>(QString(), Qt::FindDirectChildrenOnly))
        return page;
    // A tile's page is in the tile area (#336).
    if (m_tiles) {
        for (auto* page : m_tiles->findChildren<WebViewWidget*>(QString(), Qt::FindDirectChildrenOnly))
            if (page->property(kTabId).toULongLong() == tab.id())
                return page;
    }
    return nullptr;
}

// ---------------------------------------------------------------- updating

void BrowserWindow::becomeWebApp()
{
    if (!m_model || m_model->webApp().empty())
        return;
    m_tabRow->parentWidget()->hide();
    placeAddress();
    // Web apps have no address field. Keep the warning in their toolbar.
    if (!m_remoteControlAction)
        m_remoteControlAction = m_toolbar->insertWidget(m_addressAction, m_remoteControl);
    m_addressAction->setVisible(false);
    m_bookmark->setVisible(false);
    m_newTabAction->setEnabled(false);
    m_installApp->setVisible(false);
    m_openInBrowser->setVisible(true);
    updateToolbar();
}

void BrowserWindow::showBlockElement(const summit::desktop::ElementPicker::Request& request)
{
    using summit::desktop::ElementPicker;
    closeBlockElement(m_blockSession);
    m_blockSession = request.session;
    const uint64_t session = request.session;
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle(QStringLiteral("Block Element"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(dialog);
    auto* text = new QLabel(QStringLiteral("Choose a rule for what you picked, or edit it. It goes to My filters (Settings › Configure Summit › Privacy)."), dialog);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* list = new QListWidget(dialog);
    QStringList rules;
    for (const auto& [selector, count] : request.candidates) {
        auto* item = new QListWidgetItem(qt(selector) + QStringLiteral("  (%1)").arg(count == 1 ? QStringLiteral("1 element") : QStringLiteral("%1 elements").arg(count)), list);
        item->setData(Qt::UserRole, qt(request.host + "##" + selector));
        rules << qt(request.host + "##" + selector);
    }
    layout->addWidget(list);
    auto* rule = new QLineEdit(rules.isEmpty() ? qt(request.host + "##") : rules.front(), dialog);
    layout->addWidget(rule);
    auto* row = new QHBoxLayout;
    auto* note = new QLabel(qt(browser().nameSettings(ElementPicker::idleNote())), dialog);
    note->setWordWrap(true);
    auto* preview = new QPushButton(QStringLiteral("Preview"), dialog);
    preview->setCheckable(true);
    row->addWidget(note, 1);
    row->addWidget(preview);
    layout->addLayout(row);
    auto* buttons = new QDialogButtonBox(dialog);
    auto* create = buttons->addButton(QStringLiteral("Create Rule"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    create->setDefault(true);
    layout->addWidget(buttons);
    if (list->count())
        list->setCurrentRow(0);
    QPointer<QLabel> noteGuard(note);
    auto showPreview = [session, rule, preview, noteGuard] {
        const bool on = preview->isChecked();
        preview->setText(on ? QStringLiteral("Show Again") : QStringLiteral("Preview"));
        browser().elementPicker().preview(session, on ? ElementPicker::selector(rule->text().toStdString()) : std::string(), [noteGuard, on](int count) {
            if (!noteGuard || !on)
                return;
            noteGuard->setText(count < 0 ? QStringLiteral("That is not a selector the page understands.")
                    : count == 0         ? QStringLiteral("The rule matches nothing on this page.")
                                         : QStringLiteral("Hides %1 on this page.").arg(count == 1 ? QStringLiteral("1 element") : QStringLiteral("%1 elements").arg(count)));
        });
        if (!on)
            noteGuard->setText(qt(browser().nameSettings(ElementPicker::idleNote())));
    };
    connect(list, &QListWidget::currentItemChanged, dialog, [rule](QListWidgetItem* item) {
        if (item)
            rule->setText(item->data(Qt::UserRole).toString());
    });
    connect(rule, &QLineEdit::textChanged, dialog, [create, note, preview, showPreview](const QString& text) {
        const std::string problem = ElementPicker::problem(text.toStdString());
        create->setEnabled(problem.empty());
        if (!problem.empty())
            note->setText(qt(problem));
        else if (preview->isChecked())
            showPreview();
        else
            note->setText(qt(browser().nameSettings(ElementPicker::idleNote())));
    });
    connect(preview, &QPushButton::toggled, dialog, [showPreview](bool) { showPreview(); });
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, dialog, rule, session](int result) {
        if (dialog->property("summitClosed").toBool())
            return;
        if (m_blockElement == dialog) {
            m_blockElement = nullptr;
            m_blockSession = 0;
        }
        browser().elementPicker().finish(session, result == QDialog::Accepted ? rule->text().toStdString() : std::string());
    });
    m_blockElement = dialog;
    dialog->open();
}

void BrowserWindow::showAutoFill(const summit::desktop::AutoFillList& list)
{
    Tab* tab = selectedTab();
    QWidget* host = tab ? static_cast<QWidget*>(pageWidget(*tab)) : nullptr;
    if (!host)
        return;
    if (m_autoFill && m_autoFillHost != host)
        hideAutoFill();
    if (!m_autoFill) {
        m_autoFill = new QListWidget(host);
        m_autoFill->setFocusPolicy(Qt::NoFocus);
        m_autoFill->setFrameShape(QFrame::StyledPanel);
        m_autoFill->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_autoFill->setUniformItemSizes(false);
        connect(m_autoFill, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
            browser().autoFill().choose(m_autoFillSerial, m_autoFill->row(item));
        });
        m_autoFillHost = host;
        host->installEventFilter(this);
    }
    m_autoFillSerial = list.serial;
    m_autoFill->clear();
    for (const auto& row : list.rows) {
        auto* item = new QListWidgetItem(row.detail.empty() ? qt(row.label) : qt(row.label) + QLatin1Char('\n') + qt(row.detail), m_autoFill);
        item->setToolTip(item->text());
    }
    const int width = std::max(220, static_cast<int>(list.right - list.left));
    int height = m_autoFill->frameWidth() * 2;
    for (int i = 0; i < m_autoFill->count(); ++i)
        height += m_autoFill->sizeHintForRow(i);
    height = std::min(height, 280);
    int x = static_cast<int>(list.left), y = static_cast<int>(list.bottom) + 2;
    // Above the field when it does not fit below.
    if (y + height > host->height() && list.top - height - 2 >= 0)
        y = static_cast<int>(list.top) - height - 2;
    x = std::max(0, std::min(x, host->width() - width));
    m_autoFill->setGeometry(x, y, width, height);
    m_autoFill->show();
    m_autoFill->raise();
}

void BrowserWindow::hideAutoFill()
{
    if (!m_autoFill)
        return;
    if (m_autoFillHost)
        m_autoFillHost->removeEventFilter(this);
    m_autoFill->deleteLater();
    m_autoFill = nullptr;
    m_autoFillHost = nullptr;
}

void BrowserWindow::offerToSaveAddress(const summit::desktop::AddressSaveOffer& offer)
{
    const bool card = !offer.heading.empty();
    auto* box = new QMessageBox(QMessageBox::Question, card ? QStringLiteral("Save Card") : QStringLiteral("Save Address"),
        card ? qt(offer.heading) : QStringLiteral("Save this address for AutoFill?"), QMessageBox::NoButton, this);
    box->setInformativeText(qt(offer.summary) + (offer.summary.empty() ? QString() : QStringLiteral("\n\n"))
        + (offer.explanation.empty() ? QStringLiteral("Summit fills it into forms when you choose it in the list under a field.") : qt(offer.explanation)));
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* save = box->addButton(offer.save.empty() ? QStringLiteral("Save") : qt(offer.save), QMessageBox::AcceptRole);
    box->addButton(QStringLiteral("Not Now"), QMessageBox::RejectRole);
    box->setDefaultButton(save);
    auto answer = std::make_shared<std::function<void(bool)>>(offer.answer);
    connect(box, &QMessageBox::finished, this, [box, save, answer](int) {
        if (*answer) {
            auto once = std::move(*answer);
            *answer = nullptr;
            once(box->clickedButton() == save);
        }
    });
    box->open();
}

void BrowserWindow::confirmUser(const std::string& what, std::function<void(bool)> done)
{
    RunWhenAllowed(this, what, std::move(done));
}

void BrowserWindow::tilingChanged()
{
    applyTiling();
}

summit::TileRect BrowserWindow::tileAreaRect() const
{
    // (Not laid out before it is shown for the first time.)
    if (m_stack->currentWidget() != m_tiles || m_tiles->width() <= 1) {
        const float margin = summit::kTileMargin;
        return { margin, margin, static_cast<float>(m_stack->width() - 1) - margin, static_cast<float>(m_stack->height() - 1) - margin };
    }
    return m_tiles->area();
}

void BrowserWindow::tileWithMessage(const std::string& error)
{
    if (!error.empty())
        showStatus(qt(error), 5000);
}

void BrowserWindow::applyTiling()
{
    if (!m_tiles)
        return;
    auto release = [this](int64_t id, QWidget* widget) {
        // Back to its tab, when the tab is still this window's.
        auto* tab = m_model->find(static_cast<uint64_t>(id));
        auto* box = tab ? container(*tab) : nullptr;
        if (box) {
            widget->setParent(box);
            box->layout()->addWidget(widget);
            widget->show();
        }
    };
    const auto* tiling = m_model->shownTiling();
    Tab* selected = selectedTab();
    if (!tiling || !selected) {
        m_tiles->clear(release);
        if (selected)
            if (auto* box = container(*selected))
                m_stack->setCurrentWidget(box);
        return;
    }
    std::vector<QWidget*> widgets;
    for (int64_t id : tiling->Tabs()) {
        auto* tab = m_model->find(static_cast<uint64_t>(id));
        auto* box = tab ? container(*tab) : nullptr;
        // Only a page still in its tab, or already a tile.
        auto* page = tab ? pageWidget(*tab) : nullptr;
        widgets.push_back(box || page ? static_cast<QWidget*>(page) : nullptr);
    }
    m_tiles->setTiles(*tiling, widgets, static_cast<int64_t>(selected->id()), release);
    m_stack->setCurrentWidget(m_tiles);
    if (auto* page = pageWidget(*selected); page && !m_address->hasFocus())
        page->setFocus();
}

void BrowserWindow::profilesChanged()
{
    if (!m_profileLabel)
        return;
    const auto label = browser().profileLabel();
    m_profileLabelAction->setVisible(label.shown);
    const bool dark = label.red * 299 + label.green * 587 + label.blue * 114 < 140000;
    m_profileLabel->setText(qt(label.name));
    m_profileLabel->setToolTip(QStringLiteral("This window is the profile %1's (File › Profiles)").arg(qt(label.name)));
    m_profileLabel->setStyleSheet(QStringLiteral("QLabel { color: %1; background: rgb(%2, %3, %4); border-radius: 4px; padding: 2px 6px; font-weight: bold; }")
                                      .arg(dark ? QStringLiteral("white") : QStringLiteral("#1e1e1e"))
                                      .arg(label.red)
                                      .arg(label.green)
                                      .arg(label.blue));
}

void BrowserWindow::closeBlockElement(uint64_t session)
{
    if (!m_blockElement || session != m_blockSession)
        return;
    QDialog* dialog = m_blockElement;
    m_blockElement = nullptr;
    m_blockSession = 0;
    // No answer goes back: the picker has stopped.
    dialog->setProperty("summitClosed", true);
    dialog->close();
}

void BrowserWindow::updateTranslation()
{
    auto* tab = selectedTab();
    const auto button = tab ? browser().translation().button(*tab) : summit::desktop::Translation::Button {};
    m_translateAction->setVisible(button.visible);
    m_translateButton->setChecked(button.active);
    m_translateButton->setToolTip(QString::fromStdString(button.tip));
    const auto notice = tab ? browser().translation().notice(*tab) : std::nullopt;
    // The keyboard goes back to the page with the button that had it.
    const auto* focused = QApplication::focusWidget();
    const bool hadFocus = focused && m_translationBar->isAncestorOf(focused);
    // A translated page says every second whether it has new text. Buttons
    // that stay the same stay in place: a new one would lose the click that is
    // under way, and the keyboard's focus.
    const auto buttons = notice ? notice->buttons : decltype(notice->buttons) {};
    const bool same = buttons == m_translationShown;
    if (!same) {
        m_translationShown = buttons;
        while (auto* item = m_translationButtons->takeAt(0)) {
            delete item->widget();
            delete item;
        }
    }
    if (notice)
        m_translationText->setText(QString::fromStdString(notice->text));
    if (notice && !same) {
        for (const auto& [label, command] : notice->buttons) {
            auto* button = new QPushButton(QString::fromStdString(label), m_translationBar);
            if (command == "translate")
                button->setDefault(true);
            const std::string chosen = command;
            connect(button, &QPushButton::clicked, this, [this, chosen] {
                if (auto* tab = selectedTab())
                    browser().translation().command(*tab, chosen);
            });
            m_translationButtons->addWidget(button);
        }
    }
    m_translationBar->setVisible(notice.has_value());
    if (hadFocus && !same)
        focusPage();
}

void BrowserWindow::showTranslateMenu()
{
    auto* tab = selectedTab();
    const auto items = tab ? browser().translation().menu(*tab) : std::vector<summit::desktop::Translation::MenuItem> {};
    // The button keeps showing whether the page is translated.
    updateTranslation();
    if (items.empty())
        return;
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto add = [this](QMenu* into, const summit::desktop::Translation::MenuItem& item) {
        auto* action = into->addAction(QString::fromStdString(item.label));
        action->setEnabled(item.enabled);
        action->setCheckable(item.checkable);
        action->setChecked(item.checked);
        const std::string command = item.command, code = item.code;
        connect(action, &QAction::triggered, this, [this, command, code] {
            if (auto* tab = selectedTab())
                browser().translation().command(*tab, command, code);
        });
    };
    for (const auto& item : items) {
        if (item.label.empty())
            menu->addSeparator();
        else if (!item.children.empty()) {
            auto* submenu = menu->addMenu(QString::fromStdString(item.label));
            for (const auto& child : item.children)
                add(submenu, child);
        } else
            add(menu, item);
    }
    const QWidget* anchor = m_translateButton->isVisible() ? static_cast<QWidget*>(m_translateButton) : m_address;
    menu->popup(anchor->mapToGlobal(QPoint(0, anchor->height())));
}

void BrowserWindow::updateOnion()
{
    auto* tab = selectedTab();
    const bool shown = tab && !tab->onionLocation().empty();
    m_onion->setVisible(shown);
    m_onion->setToolTip(tab && tab->isTor() ? QStringLiteral("This site has a .onion address: open it")
                                            : QStringLiteral("This site has a .onion address: open it in a Tor window"));
    // The off-the-record mark (#345).
    const auto* visit = tab ? tab->offTheRecord() : nullptr;
    m_otrAction->setVisible(visit != nullptr);
    if (visit) {
        m_otrButton->setToolTip(QStringLiteral("This tab is off the record: it keeps no history, and its cookies and site data "
                                               "are forgotten when it leaves the site"));
        auto* menu = m_otrButton->menu();
        menu->clear();
        menu->addAction(QStringLiteral("Off the record: ") + qt(visit->site))->setEnabled(false);
        menu->addAction(QStringLiteral("No history; cookies and site data are forgotten when the tab leaves the site"))->setEnabled(false);
        menu->addSeparator();
        const uint64_t id = tab->id();
        menu->addAction(QStringLiteral("End Off-the-Record Visit"), this, [this, id] {
            if (auto* tab = m_model->find(id))
                browser().endOffTheRecord(*tab);
        });
    }
}

void BrowserWindow::updateFeed()
{
    auto* tab = selectedTab();
    const std::string title = tab ? browser().feeds().buttonTitle(*tab) : std::string();
    m_feedAction->setVisible(!title.empty());
    m_feedButton->setToolTip(QString::fromStdString(title));
}

void BrowserWindow::updateCapture()
{
    struct Kind {
        Capture kind;
        const char* label;
        const char* icon;
    };
    static const Kind kinds[] = {
        { Capture::Camera, "Camera", "camera-web" },
        { Capture::Microphone, "Microphone", "audio-input-microphone" },
        { Capture::Display, "Screen", "video-display" },
    };
    Tab* tab = selectedTab();
    QMenu* menu = m_captureButton->menu();
    menu->clear();
    const char* icon = nullptr;
    const char* firstLabel = nullptr;
    bool active = false;
    QString tip;
    for (const auto& kind : kinds) {
        auto state = tab ? tab->capture(kind.kind) : WEBKIT_MEDIA_CAPTURE_STATE_NONE;
        if (state == WEBKIT_MEDIA_CAPTURE_STATE_NONE)
            continue;
        const bool paused = state == WEBKIT_MEDIA_CAPTURE_STATE_MUTED;
        if (!icon) {
            icon = kind.icon;
            firstLabel = kind.label;
        }
        active = active || !paused;
        const QString label = QString::fromLatin1(kind.label);
        tip += (tip.isEmpty() ? QStringLiteral("This page is using your ") : QStringLiteral(", ")) + label.toLower()
            + (paused ? QStringLiteral(" (paused)") : QString());
        if (!menu->isEmpty())
            menu->addSeparator();
        const uint64_t id = tab->id();
        const Capture which = kind.kind;
        auto apply = [this, id, which](WebKitMediaCaptureState next) {
            return [this, id, which, next] {
                if (auto* found = m_model->find(id))
                    browser().setCapture(*found, which, next);
            };
        };
        menu->addAction((paused ? QStringLiteral("Resume ") : QStringLiteral("Pause ")) + label, this,
            apply(paused ? WEBKIT_MEDIA_CAPTURE_STATE_ACTIVE : WEBKIT_MEDIA_CAPTURE_STATE_MUTED));
        menu->addAction(QStringLiteral("Stop ") + label, this, apply(WEBKIT_MEDIA_CAPTURE_STATE_NONE));
    }
    if (icon && browser().hasCaptureAnswers(*tab)) {
        menu->addSeparator();
        const uint64_t id = tab->id();
        menu->addAction(QStringLiteral("Always Ask on This Site"), this, [this, id] {
            if (auto* found = m_model->find(id))
                browser().forgetCaptureAnswers(*found);
            updateCapture();
        });
    }
    m_captureAction->setVisible(icon != nullptr);
    if (icon) {
        // Red while something is captured.
        const QIcon themed = QIcon::fromTheme(QString::fromLatin1(icon));
        m_captureButton->setIcon(themed);
        m_captureButton->setText(QString::fromLatin1(firstLabel));
        // The word where the theme has no such icon.
        m_captureButton->setToolButtonStyle(themed.isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
        m_captureButton->setStyleSheet(active ? QStringLiteral("QToolButton { color: #da4453; }") : QString());
        m_captureButton->setToolTip(tip);
    }
}

void BrowserWindow::updateToolbar()
{
    Tab* tab = selectedTab();
    // The container's name before the address (#528).
    if (m_containerChip) {
        const auto* container = tab ? browser().findContainer(tab->container()) : nullptr;
        m_containerChipAction->setVisible(container != nullptr);
        m_containerChip->setVisible(container != nullptr);
        if (container) {
            const QString code = qt(Browser::containerColorCode(container->color));
            m_containerChip->setText(qt(container->name));
            // A temporary container's (#634): dashed.
            const bool temporary = browser().isTemporaryContainer(container->id);
            m_containerChip->setStyleSheet(QStringLiteral("QLabel { color: %1; font-weight: bold; padding: 2px 8px; border-bottom: 2px %2 %1; }")
                .arg(code, temporary ? QStringLiteral("dashed") : QStringLiteral("solid")));
            m_containerChip->setToolTip(qt(temporary
                ? "This tab is in the temporary container " + container->name + ": its cookies and site data are deleted once its last tab closes"
                : "This tab is in the " + container->name + " container: its cookies and site data are its own"));
        }
    }
    m_back->setEnabled(tab && tab->canGoBack());
    m_forward->setEnabled(tab && tab->canGoForward());
    if (m_addReadingList)
        m_addReadingList->setEnabled(tab && !tab->isPrivate() && summit::IsReadingListURL(tab->url()));
    if (m_reopenTab)
        m_reopenTab->setEnabled(browser().canReopenClosed());
    // Reader view's button: pages with an article, and the article shown.
    bool reader = tab && (tab->readerAvailable() || tab->readerActive());
    m_reader->setVisible(reader);
    m_reader->setChecked(tab && tab->readerActive());
    m_reader->setText(tab && tab->readerActive() ? QStringLiteral("Leave Reader View") : QStringLiteral("Show Reader View"));
    updateCapture();
    updateFeed();
    updateOnion();
    updateTranslation();
    remoteControlChanged();
    if (m_hardened) {
        // Web pages of normal windows (a private window's choice would be
        // written to the profile).
        bool web = tab && (tab->url().rfind("https:", 0) == 0 || tab->url().rfind("http:", 0) == 0);
        m_hardened->setEnabled(web && !tab->unrecorded());
        m_hardened->setChecked(web && browser().hardeningFor(*tab).enabled);
    }
    bool loading = tab && tab->loading();
    m_reload->setIcon(navigationIcon(loading ? NavigationIcon::Stop : NavigationIcon::Reload));
    m_reload->setText(loading ? QStringLiteral("Stop") : QStringLiteral("Reload"));
    bool bookmarked = tab && browser().isBookmarked(tab->url());
    m_bookmark->setChecked(bookmarked);
    m_bookmark->setIcon(bookmarked ? navigationIcon(NavigationIcon::Saved, palette().color(QPalette::Highlight)) : navigationIcon(NavigationIcon::Star));
    m_bookmark->setText(bookmarked ? QStringLiteral("Remove Bookmark") : QStringLiteral("Bookmark This Page"));
    m_progress->setVisible(loading && (!m_model || m_model->chromeShown().top));
    if (loading)
        m_progress->setValue(std::max(10, static_cast<int>(tab->progress() * 100)));
    QString title = tab ? qt(tab->displayTitle()) : QStringLiteral("Summit");
    if (m_model && m_model->isTor())
        title += QStringLiteral(" — Private with Tor");
    else if (m_model && m_model->isPrivate())
        title += QStringLiteral(" — Private");
    if (Browser::shared().automation())
        title += QStringLiteral(" (Automated)");
    if (m_model)
        title = qt(m_model->windowTitlePrefix()) + title;
    if (m_model && !m_model->webApp().empty() && tab) {
        // A web app's page outside the app: its site in the title.
        const QUrl url(qt(tab->url()));
        if ((url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http"))
            && !summit::InWebAppScope(m_model->webAppScope(), tab->url()))
            title += QStringLiteral(" — ") + url.host();
    }
    setWindowTitle(title);
    updateShield();
    updateInsecure();
    tintIcons();
}

bool BrowserWindow::windowIsActive() const
{
    return isActiveWindow();
}

void BrowserWindow::updateAddress(bool force)
{
    Tab* tab = selectedTab();
    QString url = tab ? qt(tab->addressShown()) : QString();
    if (url == QLatin1String("about:blank"))
        url.clear();
    const auto step = force ? summit::AddressFieldStep::Show
        : summit::NextAddressFieldStep(url.toStdString(), m_address->text().toStdString(), m_address->hasFocus(), m_editingAddress);
    if (step == summit::AddressFieldStep::Keep)
        return;
    leaveSiteSearch();
    m_settingAddress = true;
    m_address->setText(url);
    if (step == summit::AddressFieldStep::ShowSelected)
        m_address->selectAll();
    else
        m_address->setCursorPosition(0);
    m_settingAddress = false;
    m_typed = url;
}

// The toolbar has room for the address with its http://, the sidebar only for
// the host's end: there an open padlock says it (#1036).
void BrowserWindow::updateInsecure()
{
    Tab* tab = selectedTab();
    const std::string url = tab ? tab->url() : std::string();
    const bool show = m_addressAside && tab && !tab->entering() && !(tab->isTor() && summit::tor::IsOnionURL(url))
        && (url.starts_with("http:") || (url.starts_with("https:") && !tab->secure()));
    if (show == m_insecure->isVisible())
        return;
    m_insecure->setVisible(show);
    static_cast<AddressField*>(m_address)->placeRobot();
}

void BrowserWindow::updatePasswords()
{
    Tab* tab = selectedTab();
    const bool saved = tab && !browser().passwords().accounts(*tab).empty();
    const bool show = saved || (tab && !browser().passwords().suggestion(*tab).empty());
    m_passwords->setToolTip(saved ? QStringLiteral("Fill a Saved Password") : QStringLiteral("Use a Strong Password"));
    if (show == m_passwords->isVisible())
        return;
    m_passwords->setVisible(show);
}

// The accounts saved for the page's focused login form: the one picked fills
// it (only that form's frame gets it: Passwords::fill).
void BrowserWindow::showPasswordMenu()
{
    Tab* tab = selectedTab();
    if (!tab)
        return;
    const auto& accounts = browser().passwords().accounts(*tab);
    const QString suggestion = qt(browser().passwords().suggestion(*tab));
    if (accounts.empty() && suggestion.isEmpty())
        return;
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const uint64_t id = tab->id();
    if (!suggestion.isEmpty()) {
        // It goes to the field and its repetition, and is saved when the form
        // is sent (#953).
        connect(menu->addAction(QStringLiteral("Use a Strong Password")), &QAction::triggered, this, [this, id] {
            if (Tab* tab = m_model->find(id))
                browser().passwords().fillSuggestion(*tab);
        });
        menu->addAction(suggestion)->setEnabled(false);
        if (!accounts.empty())
            menu->addSeparator();
    }
    if (!accounts.empty()) {
        menu->addAction(QStringLiteral("Saved passwords for %1").arg(qt(browser().passwords().site(*tab))))->setEnabled(false);
        menu->addSeparator();
    }
    for (const auto& user : accounts) {
        auto* item = menu->addAction(user.empty() ? QStringLiteral("(no user name)") : qt(user));
        connect(item, &QAction::triggered, this, [this, id, user] {
            if (Tab* tab = m_model->find(id))
                browser().passwords().fill(*tab, user);
        });
    }
    menu->popup(m_address->mapToGlobal(QPoint(m_address->width() - menu->sizeHint().width(), m_address->height())));
}

void BrowserWindow::updateTab(Tab& tab)
{
    int index = indexOf(tab);
    if (index < 0)
        return;
    QString title = qt(tab.displayTitle());
    // A tab group's first tab carries its title.
    const auto* group = m_model->group(tab.group());
    if (group && !group->title.empty() && !m_tabBar->vertical()) // the sidebar has headers
        for (auto& other : m_model->tabs())
            if (other->group() == group->id) {
                if (other.get() == &tab)
                    title = qt(m_model->groupTitle(group->id)) + QStringLiteral(" · ") + title;
                break;
            }
    // Unloaded tabs are drawn faded (#632).
    const bool faded = tab.unloaded() && &tab != selectedTab();
    const auto unread = tab.unread();
    // An MCP client in control of it (#648): orange tab text.
    const auto control = browser().mcp().control(*m_model, tab);
    const QColor ink = control ? QColor(0xe6, 0x61, 0x00) : tab.highlighted() ? palette().color(QPalette::Highlight)
        : !faded ? QColor() : m_tabBar->vertical() ? m_tabSidebar->fadedText() : FadedText(palette(), StripBackground(palette()));
    // (Qt lays out every tab for it. Those of a saved window have it from
    // updateTabLayout, once.)
    if (!m_model->restoring() && m_tabBar->tabTextColor(index) != ink)
        m_tabBar->setTabTextColor(index, ink);
    m_tabBar->setAccessibleTabName(index, title);
    // An indicator that stays operable when the title is hidden.
    auto* mute = qobject_cast<QToolButton*>(m_tabBar->tabButton(index, QTabBar::LeftSide));
    if (m_tabBar->vertical() && (tab.muted() || tab.playingAudio())) {
        if (!mute) {
            mute = new QToolButton(m_tabBar);
            mute->setAutoRaise(true);
            mute->setFixedSize(22, 22);
            connect(mute, &QToolButton::clicked, this, [this, id = tab.id()] {
                if (auto* tab = m_model->find(id))
                    browser().setMuted(*tab, !tab->muted());
            });
            m_tabBar->setTabButton(index, QTabBar::LeftSide, mute);
        }
        mute->setIcon(style()->standardIcon(tab.muted() ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume));
        mute->setToolTip(tab.muted() ? QStringLiteral("Unmute Tab") : QStringLiteral("Mute Tab"));
        mute->setAccessibleName(mute->toolTip());
        mute->setVisible(m_tabBar->isTabVisible(index) && tabRowShown(tab.id()));
    } else {
        if (mute) {
            m_tabBar->setTabButton(index, QTabBar::LeftSide, nullptr);
            mute->deleteLater();
        }
        if (tab.playingAudio() && !tab.muted())
            title = QStringLiteral("🔊 ") + title;
        else if (tab.muted())
            title = QStringLiteral("🔇 ") + title;
    }
    // "&" is a letter of the title, not a mnemonic. A pinned tab in the top
    // row shows just its icon.
    const QString text = tab.pinned() && !m_tabBar->vertical() ? QString() : title.replace(QLatin1Char('&'), QStringLiteral("&&"));
    // Only a change: Qt lays out every tab for it (#1233).
    if (m_tabBar->tabText(index) != text)
        m_tabBar->setTabText(index, text);
    const auto* container = browser().findContainer(tab.container());
    QString tooltip = container ? qt(tab.displayTitle() + " — " + container->name) : qt(tab.displayTitle());
    if (unread.count > 0)
        tooltip += QStringLiteral(" (%1 unread)").arg(unread.count);
    if (group)
        tooltip += QStringLiteral("\nGroup: ") + qt(m_model->groupTitle(group->id));
    if (control)
        tooltip += qt("\n" + control->client + " is in control" + (control->agentTab ? " (its own tab)" : "")
            + (control->lean ? ", without images" : ""));
    m_tabBar->setTabToolTip(index, tooltip);
    QIcon icon = tab.loading() ? QIcon::fromTheme(QStringLiteral("view-refresh")) : TabIcon(tab.icon(), faded, unread.count != 0);
    // A pinned tab in the row is its icon alone.
    if ((m_tabBar->vertical() || tab.pinned()) && icon.isNull())
        icon = standInIcon(m_tabBar->iconSize(), faded);
    // Only a change, as its text.
    if (m_tabBar->tabIcon(index).cacheKey() != icon.cacheKey())
        m_tabBar->setTabIcon(index, icon);
    // A pinned tab has no close button: it is made once the tab needs one.
    // Collapsed rows are icons (middle click and the menu close them).
    if (!tab.pinned() && !m_tabBar->tabButton(index, QTabBar::RightSide))
        addCloseButton(index, tab.id());
    if (auto* close = m_tabBar->tabButton(index, QTabBar::RightSide))
        close->setVisible(!tab.pinned() && !m_tabBar->compact() && m_tabBar->isTabVisible(index) && tabRowShown(tab.id()));
    updatePinnedTile(tab);
    updateFolderTileOf(tab);
    updatePin(tab);
}

// ---------------------------------------------------------------- address field

Tab* BrowserWindow::draggedTab(const QMimeData* data) const
{
    if (!data || !data->hasFormat(QString::fromLatin1(kTabMime)))
        return nullptr;
    const auto parts = data->data(QString::fromLatin1(kTabMime)).split(':');
    if (parts.size() != 2 || parts[0].toULongLong() != m_model->id())
        return nullptr;
    return m_model->find(parts[1].toULongLong());
}

Tab* BrowserWindow::anyDraggedTab(const QMimeData* data) const
{
    if (!data || !data->hasFormat(QString::fromLatin1(kTabMime)) || !m_model->webApp().empty())
        return nullptr;
    const auto parts = data->data(QString::fromLatin1(kTabMime)).split(':');
    if (parts.size() != 2)
        return nullptr;
    for (auto& window : browser().windows()) {
        if (window->id() != parts[0].toULongLong())
            continue;
        // Private and normal windows keep their tabs apart.
        if (window->isPrivate() != m_model->isPrivate() || window->isTor() != m_model->isTor())
            return nullptr;
        return window->find(parts[1].toULongLong());
    }
    return nullptr;
}

void BrowserWindow::dragEnterEvent(QDragEnterEvent* event)
{
    // This window's own tabs are taken only to tile (tileDropEvent).
    Tab* tab = anyDraggedTab(event->mimeData());
    if (!tab && !event->mimeData()->hasFormat(QString::fromLatin1(kTabMime))
        && (dragOverPage(event, event->position().toPoint()) || openableDrag(event, event->position().toPoint())))
        return;
    if (!tab || &tab->window() == m_model)
        return QMainWindow::dragEnterEvent(event);
    event->setDropAction(Qt::MoveAction);
    event->accept();
}

void BrowserWindow::dragMoveEvent(QDragMoveEvent* event)
{
    Tab* tab = anyDraggedTab(event->mimeData());
    if (!tab && !event->mimeData()->hasFormat(QString::fromLatin1(kTabMime))
        && (dragOverPage(event, event->position().toPoint()) || openableDrag(event, event->position().toPoint())))
        return;
    if (!tab || &tab->window() == m_model)
        return QMainWindow::dragMoveEvent(event);
    event->setDropAction(Qt::MoveAction);
    event->accept();
}

void BrowserWindow::dropEvent(QDropEvent* event)
{
    Tab* tab = anyDraggedTab(event->mimeData());
    if (!tab && !event->mimeData()->hasFormat(QString::fromLatin1(kTabMime))
        && (dragOverPage(event, event->position().toPoint()) || openDrop(event, event->position().toPoint())))
        return;
    if (!tab || &tab->window() == m_model)
        return QMainWindow::dropEvent(event);
    event->setDropAction(Qt::MoveAction);
    event->accept();
    size_t index = m_model->tabs().size();
    const QPoint inBar = m_tabBar->mapFrom(this, event->position().toPoint());
    if (m_tabBar->rect().contains(inBar)) {
        if (int at = m_tabBar->tabAt(inBar); at >= 0)
            index = static_cast<size_t>(at);
    }
    // After the drag (the source window's strip is still in its handler).
    const uint64_t id = tab->id();
    QTimer::singleShot(0, this, [this, id, index] {
        for (auto& window : browser().windows()) {
            Tab* found = window->find(id);
            if (found && browser().transferTab(*found, *m_model, index)) {
                m_model->select(*found);
                activateWindow();
                raise();
                return;
            }
        }
    });
}

bool BrowserWindow::barDragEvent(QObject* object, QEvent* event)
{
    const QVariant id = object->property("summitBookmarkId");
    if (!id.isValid() || (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove))
        return false;
    auto* mouse = static_cast<QMouseEvent*>(event);
    auto* widget = static_cast<QWidget*>(object);
    if (event->type() == QEvent::MouseButtonPress) {
        if (mouse->button() == Qt::LeftButton)
            m_barPress = widget->mapTo(m_bookmarksBar, mouse->position().toPoint());
        return false;
    }
    if (!(mouse->buttons() & Qt::LeftButton) || m_barPress.isNull()
        || (widget->mapTo(m_bookmarksBar, mouse->position().toPoint()) - m_barPress).manhattanLength() < QApplication::startDragDistance())
        return false;
    m_barPress = {};
    const auto* node = browser().profile().bookmarks.Find(id.toLongLong());
    if (!node)
        return false;
    auto* drag = new QDrag(widget);
    auto* data = new QMimeData;
    data->setData(QString::fromLatin1(kBookmarkMime), QByteArray::number(static_cast<qlonglong>(node->id)));
    if (!node->folder && !node->separator) {
        data->setUrls({ QUrl(qt(node->url)) });
        data->setText(qt(node->url));
    }
    drag->setMimeData(data);
    drag->setPixmap(widget->grab());
    if (auto* button = qobject_cast<QToolButton*>(widget))
        button->setDown(false);
    drag->exec(Qt::CopyAction | Qt::MoveAction);
    return true;
}

BrowserWindow::BarDrop BrowserWindow::barDropAt(QPoint point) const
{
    // As air/OS's BookmarksBar::DropIndex: before the first button whose
    // middle is right of the point, into a folder in its middle half, else the end.
    const auto& bar = browser().profile().bookmarks.Bar();
    BarDrop where { summit::kBookmarksBarFolder, summit::kBookmarkEnd, {} };
    size_t index = 0;
    QRect last;
    for (QAction* action : m_bookmarksBar->actions()) {
        if (!action->data().isValid() || !action->isVisible())
            continue;
        QWidget* widget = m_bookmarksBar->widgetForAction(action);
        if (!widget || !widget->isVisible())
            continue;
        const QRect rect = widget->geometry();
        last = rect;
        const auto* node = index < bar.children.size() ? &bar.children[index] : nullptr;
        if (point.x() <= rect.right()) {
            if (node && node->folder && !summit::IsBookmarkQueryURL(node->url) && point.x() > rect.left() + rect.width() / 4
                && point.x() < rect.right() - rect.width() / 4)
                return { node->id, summit::kBookmarkEnd, rect };
            const bool before = point.x() < rect.center().x();
            const int x = before ? rect.left() - 1 : rect.right();
            return { summit::kBookmarksBarFolder, before ? index : index + 1, QRect(x, rect.top(), 2, rect.height()) };
        }
        ++index;
    }
    if (!last.isNull())
        where.mark = QRect(last.right(), last.top(), 2, last.height());
    return where;
}

bool BrowserWindow::barDropEvent(QEvent* event)
{
    switch (event->type()) {
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::Drop: {
        auto* drop = static_cast<QDropEvent*>(event);
        const QMimeData* data = drop->mimeData();
        const bool bookmark = data && data->hasFormat(QString::fromLatin1(kBookmarkMime));
        Tab* tab = nullptr;
        if (data && data->hasFormat(QString::fromLatin1(kTabMime))) {
            // A tab of any window.
            const auto parts = data->data(QString::fromLatin1(kTabMime)).split(':');
            for (auto& window : browser().windows()) {
                if (parts.size() == 2 && window->id() == parts[0].toULongLong())
                    tab = window->find(parts[1].toULongLong());
            }
        }
        const bool page = data && (data->hasUrls() || data->hasText());
        if (!bookmark && !tab && !page) {
            m_barMark->hide();
            return false;
        }
        const auto where = barDropAt(drop->position().toPoint());
        if (event->type() != QEvent::Drop) {
            if (!where.mark.isNull()) {
                m_barMark->setGeometry(where.mark);
                // A line between buttons; over a folder's middle, a light mark.
                QPalette mark = m_barMark->palette();
                QColor accent = palette().color(QPalette::Highlight);
                accent.setAlpha(where.mark.width() > 2 ? 70 : 255);
                mark.setColor(QPalette::Window, accent);
                m_barMark->setPalette(mark);
                m_barMark->show();
                m_barMark->raise();
            }
            drop->setDropAction(tab ? Qt::MoveAction : Qt::CopyAction);
            drop->accept();
            return true;
        }
        m_barMark->hide();
        int64_t id = 0;
        std::string url, title;
        if (bookmark)
            id = data->data(QString::fromLatin1(kBookmarkMime)).toLongLong();
        else if (tab) {
            if (tab->isPrivate()) {
                drop->ignore();
                return true;
            }
            url = tab->url();
            title = tab->title();
            // The strip showed another tab while this one was dragged.
            const uint64_t window = tab->window().id(), shown = tab->id();
            QTimer::singleShot(0, this, [window, shown] {
                for (auto& each : browser().windows()) {
                    if (each->id() == window)
                        if (Tab* again = each->find(shown))
                            each->select(*again);
                }
            });
        } else {
            url = (data->hasUrls() && !data->urls().isEmpty() ? data->urls().first().toString() : data->text().section(QLatin1Char('\n'), 0, 0)).trimmed().toStdString();
        }
        if (const auto message = browser().dropOnBookmarksBar(id, url, title, where.folder, where.index); !message.empty())
            showStatus(qt(message), 4000);
        drop->setDropAction(tab ? Qt::MoveAction : Qt::CopyAction);
        drop->accept();
        return true;
    }
    case QEvent::DragLeave:
        m_barMark->hide();
        return true;
    default:
        return false;
    }
}

bool BrowserWindow::tileDropEvent(QEvent* event)
{
    switch (event->type()) {
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::Drop: {
        auto* drag = static_cast<QDropEvent*>(event);
        Tab* tab = draggedTab(drag->mimeData());
        if (!tab)
            tab = draggedPinTab(drag->mimeData());
        if (!tab) {
            m_tileDrop->setVisible(false);
            return false;
        }
        const QPointF point = drag->position();
        auto drop = m_model->tileDropAt(*tab, static_cast<float>(point.x()), static_cast<float>(point.y()));
        if (event->type() == QEvent::Drop) {
            m_tileDrop->setVisible(false);
            if (!drop) {
                drag->ignore();
                return true;
            }
            drag->setDropAction(Qt::MoveAction);
            drag->accept();
            {
                // After the drag (the strip is still in its mouse handler).
                const uint64_t id = tab->id();
                QTimer::singleShot(0, this, [this, id, target = *drop] {
                    Tab* tab = m_model->find(id);
                    Tab* anchor = m_model->find(target.anchor);
                    if (tab && anchor && m_model->tile(*tab, *anchor, target.side).empty())
                        m_model->select(*tab);
                });
            }
            return true;
        }
        if (drop) {
            m_tileDrop->setGeometry(static_cast<int>(drop->panel.left), static_cast<int>(drop->panel.top),
                std::max(1, static_cast<int>(drop->panel.Width())), std::max(1, static_cast<int>(drop->panel.Height())));
            m_tileDrop->setVisible(true);
            m_tileDrop->raise();
        } else {
            m_tileDrop->setVisible(false);
        }
        // Entering is accepted so that moves follow; a move only where the tab can go.
        drag->setDropAction(Qt::MoveAction);
        if (drop || event->type() == QEvent::DragEnter)
            drag->accept();
        else
            drag->ignore();
        return true;
    }
    case QEvent::DragLeave:
        m_tileDrop->setVisible(false);
        return true;
    default:
        return false;
    }
}

bool BrowserWindow::eventFilter(QObject* object, QEvent* event)
{
    // Closed: its widgets still get their last events (palette, hiding).
    if (!m_model)
        return QMainWindow::eventFilter(object, event);
    // Another of its buttons shows or goes: the sidebar has room for them all.
    if (m_addressAside && object == m_toolbar && event->type() == QEvent::LayoutRequest)
        QTimer::singleShot(0, this, [this] {
            if (m_addressAside && m_model)
                setTabSidebarWidth(tabSidebarWidth());
        });
    // The hidden chrome's edges (#686): seen, not taken.
    if (m_chromeWindow && object == m_chromeWindow) {
        // Once the window has seen to it.
        if (event->type() == QEvent::Expose)
            QTimer::singleShot(0, this, [this] { reportCoverage(); });
        chromePointerEvent(event);
        return false;
    }
    // A bookmarks bar button's middle click: the bookmark in a new tab.
    if (event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(event)->button() == Qt::MiddleButton)
        if (const auto url = object->property("summitBookmarkURL").toString(); !url.isEmpty()) {
            m_model->newTab(url.toStdString(), false, selectedTab());
            return true;
        }
    if (object == m_stack && m_tileDrop)
        if (tileDropEvent(event))
            return true;
    // The link preview (#645): follows the page area; Escape closes it.
    if (object == m_stack && event->type() == QEvent::Resize)
        layoutPreview();
    if (m_previewPage && object == m_previewPage && event->type() == QEvent::KeyPress
        && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        m_model->closePreview();
        return true;
    }
    if (pinnedTileEvent(object, event) || pinTileEvent(object, event) || pinDropEvent(object, event))
        return true;
    if (spaceSwipeEvent(object, event))
        return true;
    // A sidebar bookmark's middle click: in a new tab (a folder: all of it).
    if (m_sidebarBookmarks && object == m_sidebarBookmarks->viewport() && event->type() == QEvent::MouseButtonRelease
        && static_cast<QMouseEvent*>(event)->button() == Qt::MiddleButton) {
        sidebarBookmarkActivated(m_sidebarBookmarks->itemAt(static_cast<QMouseEvent*>(event)->position().toPoint()), true);
        return true;
    }
    if (object == m_bookmarksBar && barDropEvent(event))
        return true;
    if (barDragEvent(object, event))
        return true;
    if (object == m_autoFillHost && m_autoFill && m_autoFill->isVisible() && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        const int count = m_autoFill->count(), row = m_autoFill->currentRow();
        switch (key->key()) {
        case Qt::Key_Down:
        case Qt::Key_Up:
            if (count) {
                m_autoFill->setCurrentRow(key->key() == Qt::Key_Down ? (row + 1) % count : (row <= 0 ? count - 1 : row - 1));
                announce(m_autoFill, m_autoFill->currentItem()->text(), true);
                return true;
            }
            break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            // Enter without a row chosen is the page's (it sends the form).
            if (row >= 0) {
                browser().autoFill().choose(m_autoFillSerial, row);
                return true;
            }
            break;
        case Qt::Key_Escape:
            browser().autoFill().dismiss();
            return true;
        default:
            break;
        }
    }
    if (object == m_address) {
        // Ctrl+U is View Page Source there too (as in Chrome and Firefox),
        // not the field's Delete Line (QKeySequence::DeleteCompleteLine on
        // X11): the field does not claim it, so the window's action runs.
        if (event->type() == QEvent::ShortcutOverride) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_U && (key->modifiers() & ~Qt::KeypadModifier) == Qt::ControlModifier)
                return true;
            // Escape is the field's (below) before it is Stop.
            if (key->key() == Qt::Key_Escape && !key->modifiers()) {
                event->accept();
                return true;
            }
        }
        if (event->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (siteSearchKey(key))
                return true;
            // Ctrl+Enter: www. and .com around one word; Alt+Enter: in a new
            // tab (#824). The two go together.
            if (const auto held = key->modifiers() & (Qt::ControlModifier | Qt::AltModifier);
                held && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
                m_model->setGoInNewTab(held & Qt::AltModifier);
                const bool chosen = m_suggestions->isVisible() && m_suggestions->currentRow() >= 0;
                // Not what was filled in after the typed letters (selected).
                QString typed = m_address->text();
                if (const int start = m_address->selectionStart(); start > 0 && m_address->selectionEnd() == typed.size())
                    typed.truncate(start);
                const auto word = held & Qt::ControlModifier && !chosen && !m_model->siteSearch().Active()
                    ? summit::WordAddress(typed.toStdString()) : std::string();
                if (word.empty())
                    activateAddress();
                else {
                    hideSuggestions();
                    m_editingAddress = false;
                    m_model->goTyped(word);
                    if (auto* tab = selectedTab(); tab && pageWidget(*tab))
                        pageWidget(*tab)->setFocus();
                }
                m_model->setGoInNewTab(false);
                return true;
            }
            bool shown = m_suggestions->isVisible();
            if (key->key() == Qt::Key_Escape) {
                if (shown) {
                    hideSuggestions();
                    return true;
                }
                m_editingAddress = false;
                updateAddress(true);
                if (auto* tab = selectedTab(); tab && pageWidget(*tab))
                    pageWidget(*tab)->setFocus();
                return true;
            }
            if (auto* item = shown ? m_suggestions->currentItem() : nullptr) {
                if (key->key() == Qt::Key_Delete && key->modifiers() == Qt::ShiftModifier) {
                    removeSuggestionRow(*item);
                    return true;
                }
                if (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier) {
                    showSuggestionMenu(*item, m_suggestions->viewport()->mapToGlobal(m_suggestions->visualItemRect(item).bottomLeft()));
                    return true;
                }
            }
            if (shown && (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up)) {
                int row = m_suggestions->currentRow() + (key->key() == Qt::Key_Down ? 1 : -1);
                if (row >= m_suggestions->count())
                    row = -1;
                if (row < -1)
                    row = m_suggestions->count() - 1;
                m_suggestions->setCurrentRow(row);
                m_settingAddress = true;
                m_address->setText(row >= 0 ? m_suggestions->item(row)->data(Qt::UserRole).toString() : m_typed);
                m_settingAddress = false;
                // The focus stays in the field, so nothing else tells a screen reader the row.
                announce(m_address, row >= 0 ? m_suggestions->item(row)->text() : m_typed, true);
                return true;
            }
        } else if (event->type() == QEvent::ContextMenu && static_cast<QContextMenuEvent*>(event)->reason() == QContextMenuEvent::Keyboard
            && m_suggestions->isVisible() && m_suggestions->currentItem()) {
            auto* item = m_suggestions->currentItem();
            showSuggestionMenu(*item, m_suggestions->viewport()->mapToGlobal(m_suggestions->visualItemRect(item).bottomLeft()));
            return true;
        } else if (event->type() == QEvent::FocusOut) {
            // A click in the list takes no focus from the field.
            QTimer::singleShot(150, this, [this] {
                if (!m_address->hasFocus()) {
                    hideSuggestions();
                    m_editingAddress = false;
                    updateAddress(true);
                }
            });
        } else if (event->type() == QEvent::FocusIn) {
            // Not what was typed since: on a busy computer letters can come first.
            if (!m_movingAddress)
                QTimer::singleShot(0, this, [this] {
                    if (!m_editingAddress)
                        m_address->selectAll();
                });
        }
    } else if (object == m_findEntry && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && !key->modifiers()) {
            // Escape is the field's before it is Stop.
            if (event->type() == QEvent::ShortcutOverride)
                event->accept();
            else
                showFindBar(false);
            return true;
        }
    }
    return QMainWindow::eventFilter(object, event);
}

void BrowserWindow::fillReaderMenu(QMenu* menu)
{
    menu->clear();
    for (const auto& part : desktop::ReaderParts()) {
        auto* choices = menu->addMenu(QLatin1String(part.label));
        auto* group = new QActionGroup(choices);
        const auto now = browser().readerChoice(part.id);
        for (const auto& [id, label] : part.choices) {
            auto* choice = choices->addAction(qt(label), this, [part = part.id, id] { browser().setReaderChoice(part, id); });
            choice->setCheckable(true);
            choice->setChecked(id == now);
            group->addAction(choice);
        }
    }
}

// Shift+Delete on a row (#1365): its page goes from the history, and the next
// row is chosen.
void BrowserWindow::removeSuggestionRow(const QListWidgetItem& item)
{
    const auto url = item.data(Qt::UserRole + 8).toString().toStdString();
    const std::string said = url.empty() ? std::string() : m_model->removeSuggestion(url);
    if (said.empty()) {
        notice("Only pages of the history can be removed here");
        return;
    }
    const int row = m_suggestions->row(&item);
    m_settingAddress = true;
    m_address->setText(m_typed);
    m_settingAddress = false;
    updateSuggestions(m_typed, false);
    m_suggestions->setCurrentRow(row < m_suggestions->count() ? row : -1);
    notice(said);
}

void BrowserWindow::showSuggestionMenu(const QListWidgetItem& item, const QPoint& place)
{
    const QString host = item.data(Qt::UserRole + 9).toString();
    const auto url = item.data(Qt::UserRole + 8).toString().toStdString();
    if (host.isEmpty())
        return;
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto say = [this](const std::string& said) {
        if (said.empty())
            return;
        if (m_suggestions->isVisible())
            updateSuggestions(m_typed, false);
        notice(said);
    };
    if (!url.empty())
        menu->addAction(QStringLiteral("Remove from History"), this, [this, say, url] { say(m_model->removeSuggestion(url)); });
    menu->addAction(QStringLiteral("Never Suggest %1").arg(host), this, [this, say, host] { say(m_model->neverSuggest(host.toStdString())); });
    menu->popup(place);
}

std::string BrowserWindow::updateSuggestions(const QString& text, bool complete)
{
    m_suggestions->clear();
    QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        hideSuggestions();
        return {};
    }
    const auto query = trimmed.toStdString();
    auto matches = m_model->addressMatches(query, complete && trimmed == text);
    m_model->askSearchSuggestions(query, matches);
    auto has = [this](std::string_view id) {
        if (id.starts_with("settings:")) return true;
        if (id.starts_with("setting:")) {
            const auto* setting = summit::settings::Find(id.substr(8));
            return setting && (setting->platforms & summit::settings::kKDE);
        }
        auto* action = commandAction(id);
        return action && action->isEnabled() && action->isVisible();
    };
    auto keys = [this](std::string_view id) {
        auto* action = commandAction(id);
        return action ? action->shortcut().toString(QKeySequence::NativeText).toStdString() : std::string();
    };
    auto options = desktop::MakeAddressList(*m_model, browser().profile(), query, std::move(matches), has, keys);
    m_lateSearchPlace = static_cast<int>(options.lateSearchPlace);
    for (const auto& choice : options.choices) {
        QString label = qt(choice.title);
        if (!choice.detail.empty())
            label += QStringLiteral("  —  ") + qt(choice.detail);
        auto* item = new QListWidgetItem(QIcon::fromTheme(QString::fromLatin1(choice.kdeIcon)), label, m_suggestions);
        item->setData(Qt::UserRole, qt(choice.target));
        if (choice.tabID)
            item->setData(Qt::UserRole + 1, QVariant::fromValue<qulonglong>(choice.tabID));
        if (!choice.engine.empty())
            item->setData(Qt::UserRole + 2, qt(choice.engine));
        if (!choice.command.empty())
            item->setData(Qt::UserRole + 3, qt(choice.command));
        if (!choice.calculation.empty())
            item->setData(Qt::UserRole + 4, qt(choice.calculation));
        if (choice.enter)
            item->setData(Qt::UserRole + 5, options.completion.empty() ? text : qt(options.completion));
        else if (&choice == &options.choices.front() && !options.completion.empty())
            item->setData(Qt::UserRole + 7, qt(options.completion));
        if (!choice.site.empty())
            item->setData(Qt::UserRole + 6, qt(choice.site));
        if (choice.recorded)
            item->setData(Qt::UserRole + 8, qt(choice.target));
        if (!choice.host.empty())
            item->setData(Qt::UserRole + 9, qt(choice.host));
    }
    m_suggestions->setCurrentRow(-1);
    placeSuggestions();
    if (!m_suggestions->isVisible())
        m_suggestions->show();
    return std::move(options.completion);
}

void BrowserWindow::searchSuggestionsArrived(const std::vector<summit::Suggestion>& rows)
{
    if (!m_suggestions->isVisible())
        return;
    auto* underPointer = m_suggestions->itemAt(m_suggestions->viewport()->mapFromGlobal(QCursor::pos()));
    if (m_suggestions->currentRow() >= m_lateSearchPlace || (underPointer && m_suggestions->row(underPointer) >= m_lateSearchPlace))
        m_lateSearchPlace = m_suggestions->count();
    for (const auto& row : rows) {
        auto* item = new QListWidgetItem(QIcon::fromTheme(QStringLiteral("edit-find")), qt(row.title + "  —  " + row.label));
        item->setData(Qt::UserRole, qt(row.url));
        m_suggestions->insertItem(m_lateSearchPlace++, item);
    }
    placeSuggestions();
}

void BrowserWindow::placeSuggestions()
{
    int rowHeight = m_suggestions->sizeHintForRow(0) > 0 ? m_suggestions->sizeHintForRow(0) : 24;
    QPoint origin = m_address->mapToGlobal(QPoint(0, m_address->height()));
    // Under a field in the sidebar they go on over the page.
    const int width = std::max(m_address->width(), m_addressAside ? 440 : 0);
    // (To the left of its end, with the sidebar on the right.)
    const int left = m_addressAside && browser().sidebarOnRight() ? origin.x() + m_address->width() - width : origin.x();
    m_suggestions->setGeometry(left, origin.y(), width, rowHeight * m_suggestions->count() + 4);
}

void BrowserWindow::hideSuggestions()
{
    if (m_model)
        m_model->stopSearchSuggestions();
    if (m_suggestions->isVisible())
        m_suggestions->hide();
}

void BrowserWindow::acceptSuggestion()
{
    auto* item = m_suggestions->currentItem();
    if (item && enterSiteSearch(item->data(Qt::UserRole + 6).toString().toStdString()))
        return;
    // The command palette (#631): the calculator's result to the clipboard,
    // or a command.
    if (item && !item->data(Qt::UserRole + 4).toString().isEmpty()) {
        const QString result = item->data(Qt::UserRole + 4).toString();
        QGuiApplication::clipboard()->setText(result);
        hideSuggestions();
        showStatus(QStringLiteral("Copied ") + result, 4000);
        return;
    }
    if (item && !item->data(Qt::UserRole + 3).toString().isEmpty()) {
        if (m_model->showPlace(item->data(Qt::UserRole + 3).toString().toStdString())) {
            hideSuggestions();
            m_editingAddress = false;
            updateAddress(true);
            if (auto* tab = selectedTab(); tab && pageWidget(*tab) && !focusInChrome())
                pageWidget(*tab)->setFocus();
            return;
        }
        runCommand(item->data(Qt::UserRole + 3).toString().toStdString(), m_typed.trimmed().toStdString());
        return;
    }
    QString url = item ? item->data(Qt::UserRole).toString() : m_address->text();
    hideSuggestions();
    m_editingAddress = false;
    m_model->acceptSuggestion(url.toStdString(), item ? item->data(Qt::UserRole + 1).toULongLong() : 0,
        item ? item->data(Qt::UserRole + 2).toString().toStdString() : "");
    if (auto* tab = selectedTab(); tab && pageWidget(*tab))
        pageWidget(*tab)->setFocus();
}

void BrowserWindow::activateAddress()
{
    if (m_suggestions->isVisible() && m_suggestions->currentRow() >= 0) {
        acceptSuggestion();
        return;
    }
    QString text = m_address->text();
    if (auto* first = m_suggestions->isVisible() ? m_suggestions->item(0) : nullptr) {
        if (first->data(Qt::UserRole + 5).isValid() && first->data(Qt::UserRole + 5).toString() == text) {
            m_suggestions->setCurrentRow(0);
            acceptSuggestion();
            return;
        }
        // A completion can hide the scheme and www. Keep its actual URL.
        if (first->data(Qt::UserRole + 7).isValid() && first->data(Qt::UserRole + 7).toString() == text)
            text = first->data(Qt::UserRole).toString();
    }
    hideSuggestions();
    m_editingAddress = false;
    if (m_model->siteSearch().Active()) {
        m_model->goSiteSearch(m_address->text().toStdString());
        showSiteSearch();
    } else
        m_model->goTyped(text.toStdString());
    if (auto* tab = selectedTab(); tab && pageWidget(*tab))
        pageWidget(*tab)->setFocus();
}

void BrowserWindow::copyLinkWithHighlight()
{
    auto* tab = selectedTab();
    if (!tab)
        return;
    browser().copyLinkWithHighlight(*tab, [window = QPointer<BrowserWindow>(this)](const std::string& link, const std::string& message) {
        // The window may have closed meanwhile.
        if (!window)
            return;
        if (!link.empty())
            QGuiApplication::clipboard()->setText(qt(link));
        window->showStatus(qt(message), 5000);
    });
}

QAction* BrowserWindow::commandAction(std::string_view id) const
{
    // The registry's ids (core/Commands.h) and the texts of the menu items
    // that run them, without "&" and "…".
    static const std::pair<std::string_view, const char*> texts[] = {
        {"new-tab", "New Tab"}, {"focus-address", "Open Location"}, {"new-window", "New Window"}, {"new-private-window", "New Private Window"},
        {"new-small-window", "New Small Window"},
        {"new-tor-window", "New Private Window with Tor"}, {"new-tor-circuit", "New Tor Connection for This Site"},
        {"reopen-closed-tab", "Reopen Closed Tab"}, {"close-tab", "Close Tab"}, {"picture-in-picture", "Picture in Picture"},
        {"translate-page", "Translate Page"}, {"find", "Find"}, {"find-replace", "Find and Replace"}, {"print", "Print"}, {"save-page", "Save Page As"},
        {"save-pdf", "Save as PDF"},
        {"capture-visible", "Capture Visible Page"}, {"capture-page", "Capture Full Page"}, {"capture-area", "Capture Area"}, {"view-source", "View Page Source"}, {"developer-tools", "Web Inspector"},
        {"responsive-design", "Responsive Design Mode"}, {"zoom-in", "Zoom In"}, {"zoom-out", "Zoom Out"},
        {"actual-size", "Actual Size"}, {"show-bookmarks", "Show All Bookmarks"}, {"show-history", "Show History"},
        {"clear-history", "Clear History and Website Data"}, {"downloads", "Downloads"}, {"extensions", "Extensions"},
        {"add-reading-list", "Add to Reading List"}, {"show-reading-list", "Show Reading List"}, {"feeds", "Show Feeds"},
        {"privacy-report", "Privacy Report"}, {"copy-clean-link", "Copy Clean Link"},
        {"copy-address", "Copy Address"}, {"copy-markdown", "Copy as Markdown"}, {"copy-highlight-link", "Copy Link with Highlight"}, {"start-speaking", "Start Speaking"},
        {"share", "Share"}, {"email-page", "E-mail Page Address"}, {"find-selection", "Use Selection for Find"}, {"jump-to-selection", "Jump to Selection"}, {"install-app", "Install as App"}, {"vertical-tabs", "Vertical Tabs"},
        {"bookmarks-bar", "Bookmarks Bar"}, {"compact-mode", "Compact Mode"}, {"focus-mode", "Focus Mode"},
        {"task-manager", "Task Manager"}, {"lock-private-windows", "Lock Private Windows"}, {"preferences", "Configure Summit"},
        {"next-tab", "Next Tab"}, {"previous-tab", "Previous Tab"}, {"rename-tab", "Rename Tab"}, {"tab-icon", "Change Tab Icon"},
        {"tidy-tabs", "Tidy Tabs"}, {"add-search-engine", "Add Search Engine"},
        {"device-tabs", "Tabs from Other Devices"}, {"import-browser", "Import from Another Browser"},
        {"new-live-folder", "New Live Folder"}, {"next-pane", "Next Tile"}, {"previous-pane", "Previous Tile"},
    };
    // Whose texts say what they undo.
    if (id == "undo-tabs") return m_undoTabs;
    if (const auto found = m_commands.find(id); found != m_commands.end()) return found->second;
    if (id == "redo-tabs") return m_redoTabs;
    if (id == "merge-windows") return m_mergeWindows;
    // In their menu only while it is open.
    if (id == "next-space") return m_nextSpace;
    if (id == "previous-space") return m_previousSpace;
    if (id == "mute-site") return m_muteSite;
    if (id == "back") return m_back;
    if (id == "forward") return m_forward;
    // The toolbar's, whose texts change with the page.
    if (id == "reader") return m_reader;
    if (id == "reload") return m_reloadKeys;
    if (id == "bookmark") return m_bookmark && m_bookmark->text() == QStringLiteral("Bookmark This Page") ? m_bookmark : nullptr;
    const char* wanted = nullptr;
    for (const auto& [command, text] : texts)
        if (command == id) wanted = text;
    if (!wanted) return nullptr;
    const auto actions = m_menuActions ? *m_menuActions : menuActions();
    const auto found = actions.constFind(QString::fromUtf8(wanted));
    return found == actions.cend() ? nullptr : *found;
}

// The menus' actions by their texts, without "&" and "…"; the first of each.
QHash<QString, QAction*> BrowserWindow::menuActions() const
{
    QHash<QString, QAction*> actions;
    for (auto* action : menuBar()->findChildren<QAction*>()) {
        if (action->menu())
            continue;
        QString label = action->text();
        label.remove(QLatin1Char('&'));
        if (label.endsWith(QChar(0x2026)))
            label.chop(1);
        if (!actions.contains(label))
            actions.insert(label, action);
    }
    return actions;
}

void BrowserWindow::runCommand(const std::string& id, const std::string& typed)
{
    const auto* command = summit::commands::Find(id);
    if (!command) return;
    m_model->commandChosen(typed, id);
    hideSuggestions();
    m_editingAddress = false;
    updateAddress(true);
    if (auto* tab = selectedTab(); tab && pageWidget(*tab))
        pageWidget(*tab)->setFocus();
    if (summit::commands::IsSettings(*command) || summit::commands::IsSetting(*command)) {
        if (browser().preferencesOpener)
            browser().preferencesOpener(summit::commands::IsSetting(*command) ? id : std::string(summit::commands::Section(*command)));
        return;
    }
    if (auto* action = commandAction(id))
        action->trigger();
}

void BrowserWindow::focusAddressField()
{
    // Compact Mode's hidden toolbar comes back first (#686).
    if (m_model)
        m_model->revealChrome(true);
    m_address->setFocus(Qt::ShortcutFocusReason);
    m_address->selectAll();
}

// ---------------------------------------------------------------- find

void BrowserWindow::showFindBar(bool show)
{
    selectionSearch(nullptr);
    if (show)
        showReplaceBar(false);
    m_findBar->setVisible(show);
    if (show) {
        m_findQuietly = false;
        m_findEntry->setFocus();
        m_findEntry->selectAll();
    } else if (auto* tab = selectedTab(); tab && tab->view()) {
        webkit_find_controller_search_finish(webkit_web_view_get_find_controller(tab->view()));
        if (auto* page = pageWidget(*tab))
            page->setFocus();
    }
}

void BrowserWindow::forcePaste()
{
    if (auto* tab = selectedTab())
        browser().forcePaste(*tab, QGuiApplication::clipboard()->text().toStdString());
}

// Use Selection for Find (#740): Find Next looks for it, and an open bar
// shows it.
void BrowserWindow::useForFind(const std::string& text)
{
    m_findQuietly = !m_findBar->isVisible();
    const QSignalBlocker quiet(m_findQuietly ? m_findEntry : nullptr);
    m_findEntry->setText(QString::fromStdString(text));
}

// Find Next and Previous open the bar, with the last text, as in Chrome; not
// after Use Selection for Find.
void BrowserWindow::findAgain(bool forward)
{
    if (!m_findBar->isVisible() && !m_findQuietly)
        showFindBar(true);
    if (!m_findEntry->text().isEmpty())
        find(forward, true);
}

void BrowserWindow::find(bool forward, bool again)
{
    Tab* tab = selectedTab();
    if (!tab || !tab->view())
        return;
    auto* controller = webkit_web_view_get_find_controller(tab->view());
    QByteArray text = m_findEntry->text().toUtf8();
    if (text.isEmpty()) {
        webkit_find_controller_search_finish(controller);
        m_findCount->clear();
        return;
    }
    const char* current = webkit_find_controller_get_search_text(controller);
    if (again && current && text == current) {
        if (forward)
            webkit_find_controller_search_next(controller);
        else
            webkit_find_controller_search_previous(controller);
        return;
    }
    if (!g_object_get_data(G_OBJECT(controller), "summit-find")) {
        g_object_set_data(G_OBJECT(controller), "summit-find", GINT_TO_POINTER(1));
        g_signal_connect(controller, "counted-matches", G_CALLBACK(+[](WebKitFindController*, guint count, QLabel* label) {
            label->setText(count == 1 ? QStringLiteral("1 match") : QStringLiteral("%1 matches").arg(count));
        }), m_findCount);
        g_signal_connect(controller, "failed-to-find-text", G_CALLBACK(+[](WebKitFindController*, QLabel* label) {
            label->setText(QStringLiteral("Not found"));
        }), m_findCount);
    }
    unsigned options = WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND;
    if (!forward)
        options |= WEBKIT_FIND_OPTIONS_BACKWARDS;
    webkit_find_controller_count_matches(controller, text.constData(), options, 1000);
    webkit_find_controller_search(controller, text.constData(), options, 1000);
}

// ---------------------------------------------------------------- the model's changes

void BrowserWindow::addCloseButton(int index, uint64_t id)
{
    auto* close = new QToolButton(m_tabBar);
    close->setAutoRaise(true);
    close->setFixedSize(24, 22);
    close->setIconSize(QSize(13, 13));
    close->setIcon(navigationIcon(NavigationIcon::Close));
    close->setAccessibleName(QStringLiteral("Close Tab"));
    close->setToolTip(close->accessibleName());
    close->setFocusPolicy(Qt::NoFocus);
    connect(close, &QToolButton::clicked, this, [this, id] {
        if (auto* current = m_model->find(id)) {
            m_tabBar->closedByPointer = m_tabBar->underMouse() ? id : 0;
            m_model->closeByUser(*current);
        }
    });
    m_tabBar->setTabButton(index, QTabBar::RightSide, close);
}

void BrowserWindow::restoreTabs(const summit::WindowSession& saved)
{
    // Qt positions every close button again for each tab inserted (#1289).
    // Skip matching the strip's and the bar's style rules for each of those
    // positions. Put them back before scrolling to the selected tab.
    auto* strip = m_tabRow->parentWidget();
    const auto stripStyle = strip->styleSheet();
    const auto barStyle = m_tabBar->styleSheet();
    strip->setStyleSheet({ });
    m_tabBar->setStyleSheet({ });

    auto& model = window();
    model.beginRestoring();
    for (size_t i = 0; i < saved.tabs.size(); ++i) {
        // In its container again (#528), unless that is gone.
        auto& tab = model.newTab(saved.tabs[i].url, false, nullptr, 0,
            i < saved.containers.size() ? saved.containers[i] : 0, saved.tabs[i].title, saved.tabs[i].sessionState);
        // Pinned, with its page and name; its last use (#632, #633).
        Browser::shared().restoreTab(tab, saved, i);
    }

    m_tabBar->clearMeasurements();
    strip->setStyleSheet(stripStyle);
    m_tabBar->setStyleSheet(barStyle);
}

void BrowserWindow::tabInserted(Tab& tab, size_t index)
{
    auto* box = new QWidget(m_stack);
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    box->setProperty(kTabId, QVariant::fromValue<qulonglong>(tab.id()));
    tab.interfaceData = box;
    m_stack->addWidget(box);
    m_updatingTabs = true;
    if (m_model->restoring())
        m_tabBar->many = true;
    m_tabBar->releaseWidths();
    int at = m_tabBar->insertTab(static_cast<int>(index), QString());
    m_tabBar->setTabData(at, QVariant::fromValue<qulonglong>(tab.id()));
    // A pinned tab is a tile in the sidebar, not a row.
    if (!m_model->inStrip(tab) || (m_tabBar->vertical() && tab.pinned()))
        m_tabBar->setTabVisible(at, false);
    m_updatingTabs = false;
    updateTab(tab);
    if (m_model->restoring())
        updateTabLayoutSoon();
    else if (tab.pinned())
        updatePinnedTiles();
    updateSidebarRowsSoon();
}

void BrowserWindow::tabRemoving(Tab& tab)
{
    tabCardRemoved(tab);
    // A tile's page goes with its tab.
    if (auto* page = pageWidget(tab); page && page->parentWidget() == m_tiles)
        delete page;
    int index = indexOf(tab);
    m_updatingTabs = true;
    if (index >= 0) {
        if (std::exchange(m_tabBar->closedByPointer, 0) == tab.id() && m_tabBar->underMouse())
            m_tabBar->holdWidths(index);
        m_tabBar->removeTab(index);
    }
    m_updatingTabs = false;
    updateSidebarRowsSoon();
    updatePinsSoon();
    if (m_pinnedTiles.count(tab.id())) {
        m_pinnedTiles[tab.id()]->hide();
        m_pinnedTiles[tab.id()]->deleteLater();
        m_pinnedTiles.erase(tab.id());
        layoutPinnedTiles();
    }
    if (auto* box = container(tab)) {
        m_stack->removeWidget(box);
        box->deleteLater();
    }
    tab.interfaceData = nullptr;
}

void BrowserWindow::tabSelected(Tab& tab)
{
    if (m_autoFill)
        browser().autoFill().dismiss();
    int index = indexOf(tab);
    m_updatingTabs = true;
    if (index >= 0)
        m_tabBar->setCurrentIndex(index);
    m_updatingTabs = false;
    for (auto& [id, tile] : m_pinnedTiles)
        tile->setChecked(id == tab.id());
    // (Now: the row of a pin in a closed folder shows while its tab does.)
    if (m_pins)
        pinsChanged();
    updateSidebarRowsSoon();
    revealSelectedTab();
    if (auto* box = container(tab))
        m_stack->setCurrentWidget(box);
    m_editingAddress = false;
    updateAddress(true);
    updatePasswords();
    updateToolbar();
    updateStatus();
    if (m_findBar->isVisible())
        showFindBar(false);
    showReplaceBar(false);
    selectionSearch(nullptr);
    // The new tab's website colour (#643) and the cards of the others (#646).
    if (browser().profile().useWebsiteColors)
        websiteColorChanged();
    mediaCardsChanged();
    if (!m_keepFocus && !tab.url().empty() && tab.url() != "about:blank") {
        if (auto* page = pageWidget(tab))
            page->setFocus();
    }
}

void BrowserWindow::tabChanged(Tab& tab, unsigned changes)
{
    using namespace summit::desktop;
    if (&tab == m_model->preview()) {
        if (changes & (AddressChanged | TitleChanged))
            updatePreviewBar();
        return;
    }
    if (changes & (TitleChanged | LoadingChanged | IconChanged | AudioChanged | AddressChanged | HighlightChanged | UnloadedChanged))
        updateTab(tab);
    if (changes & TitleChanged)
        if (auto* page = pageWidget(tab))
            page->setAccessibleName(qt(tab.title()));
    if (&tab != selectedTab())
        return;
    if (changes & AddressChanged)
        updateAddress();
    // Another page: its fields.
    if ((changes & LoadingChanged) && !tab.loading() && m_replace.active())
        m_replace.start(tab);
    if ((changes & LoadingChanged) && !tab.loading() && !m_pageFocused) {
        // The window's first page, once it has loaded: the keyboard's, as
        // in other browsers (Qt gives a new window's focus to the address
        // field, its first widget), unless the person is typing an address
        // or searching the page.
        m_pageFocused = true;
        QWidget* focused = focusWidget();
        if (!(focused == m_address && m_editingAddress) && focused != m_findEntry && focused != m_replaceFind && !tab.url().empty() && tab.url() != "about:blank")
            if (auto* page = pageWidget(tab))
                page->setFocus(Qt::OtherFocusReason);
    }
    if (changes & (TitleChanged | LoadingChanged | ProgressChanged | HistoryChanged | AddressChanged | SecurityChanged | ReaderChanged))
        updateToolbar();
    else if (changes & CaptureChanged)
        updateCapture();
    if (changes & FeedsChanged)
        updateFeed();
    if (changes & (OnionChanged | OffTheRecordChanged))
        updateOnion();
    if (changes & (TranslationChanged | LoadingChanged | CrashedChanged | ReaderChanged))
        updateTranslation();
    if (changes & ProtectionsChanged)
        updateShield();
    if (changes & PasswordsChanged)
        updatePasswords();
    if (changes & HoverChanged) {
        updateStatus();
    }
    if ((changes & ZoomChanged) && !summit::IsDefaultZoom(tab.zoom()))
        showStatus(QStringLiteral("Zoom %1").arg(qt(summit::ZoomLabel(tab.zoom()))), 1500);
    if ((changes & CrashedChanged) && tab.crashed())
        showStatus(QStringLiteral("This page stopped working. Reload it to try again."), 10000);
}

void BrowserWindow::pagePicture(Tab& tab, const summit::desktop::Icon* icon)
{
    auto* box = container(tab);
    if (!box || !tab.mirror()) return;
    delete box->findChild<QLabel*>(QStringLiteral("summit-shared-picture"));
    if (!icon || icon->empty()) return;
    auto* picture = new QLabel(box);
    picture->setObjectName(QStringLiteral("summit-shared-picture"));
    picture->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    picture->setScaledContents(true);
    QImage image(icon->pixels.data(), icon->width, icon->height, icon->stride, QImage::Format_ARGB32_Premultiplied);
    picture->setPixmap(QPixmap::fromImage(image.copy()));
    box->layout()->addWidget(picture);
}

void BrowserWindow::pageCreated(Tab& tab)
{
    auto* box = container(tab);
    if (!box)
        return;
    auto* page = new WebViewWidget(tab.view(), box);
    page->setProperty(kTabId, QVariant::fromValue<qulonglong>(tab.id()));
    page->setAccessibleName(qt(tab.title()));
    box->layout()->addWidget(page);
    if (tab.responsive().active)
        responsiveChanged(tab);
    if (m_model->tilingOf(tab))
        applyTiling();
    connect(page, &WebViewWidget::commandChosen, this, [this](const QString& id) { runCommandById(id.toStdString()); });
    connect(page, &WebViewWidget::escapePressed, this, [this, id = tab.id()] {
        if (auto* pressed = m_model->find(id); pressed && pressed->loading()) // #821
            browser().stop(*pressed);
    });
    if (!m_keepFocus && &tab == selectedTab() && !tab.url().empty() && tab.url() != "about:blank" && !m_address->hasFocus())
        page->setFocus();
}

void BrowserWindow::pageDestroying(Tab& tab)
{
    if (auto* page = pageWidget(tab))
        delete page;
}

void BrowserWindow::tabMoved(Tab& tab, size_t index)
{
    int from = indexOf(tab);
    if (from < 0 || from == static_cast<int>(index))
        return;
    m_updatingTabs = true;
    // A new pin's tab is no row: with it, the bar is too short for a moment,
    // and Qt scrolls to the selected tab for good.
    if (m_tabBar->vertical() && tab.pinned() && from != m_tabBar->currentIndex())
        m_tabBar->setTabVisible(from, false);
    m_tabBar->moveTab(from, static_cast<int>(index));
    m_updatingTabs = false;
    if (tab.pinned())
        layoutPinnedTiles();
    updateSidebarRowsSoon();
}

void BrowserWindow::showBookmarkMenu(int64_t id, const QPoint& global)
{
    // As air/OS's bar buttons' menus (the bar's own for id 0).
    const auto* node = id ? browser().profile().bookmarks.Find(id) : nullptr;
    QMenu menu(this);
    auto newFolder = [this](int64_t parent) {
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("New Folder"), QStringLiteral("Folder name:"), QLineEdit::Normal,
            QStringLiteral("New Folder"), &ok);
        if (!ok)
            return;
        const auto error = browser().newBookmarkFolder(parent, name.toStdString());
        if (!error.empty())
            showStatus(QString::fromStdString(error), 4000);
    };
    if (node && node->separator) {
        menu.addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), QStringLiteral("Delete Separator"), this, [id] { browser().deleteBookmark(id); });
        menu.addSeparator();
    } else if (node && node->folder) {
        menu.addAction(QStringLiteral("Open All in Tabs"), this, [this, id] { browser().openFolderInTabs(*m_model, id); });
        menu.addAction(QIcon::fromTheme(QStringLiteral("document-edit")), QStringLiteral("Edit Folder…"), this, [this, id] { editBookmark(id); });
        menu.addAction(QIcon::fromTheme(QStringLiteral("folder-new")), QStringLiteral("New Folder…"), this, [newFolder, id] { newFolder(id); });
        menu.addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), QStringLiteral("Delete Folder"), this, [this, id] { browser().askDeleteBookmark(id, this); });
        menu.addSeparator();
    } else if (!node) {
        menu.addAction(QIcon::fromTheme(QStringLiteral("folder-new")), QStringLiteral("New Folder…"), this,
            [newFolder] { newFolder(summit::kBookmarksBarFolder); });
        menu.addSeparator();
    } else if (node) {
        const std::string url = node->url;
        menu.addAction(QStringLiteral("Open"), this, [this, url] { m_model->go(url); });
        menu.addAction(QStringLiteral("Open in New Tab"), this, [this, url] { m_model->newTab(url, false, selectedTab()); });
        menu.addAction(QStringLiteral("Copy Address"), this, [this, url] {
            QGuiApplication::clipboard()->setText(qt(browser().copiedAddress(url, m_model->isPrivate())));
        });
        menu.addAction(QIcon::fromTheme(QStringLiteral("document-edit")), QStringLiteral("Edit Bookmark…"), this, [this, id] { editBookmark(id); });
        menu.addAction(QStringLiteral("Remove from Bookmarks Bar"), this, [this, id] {
            const auto message = browser().removeFromBookmarksBar(id);
            if (!message.empty())
                showStatus(QString::fromStdString(message), 4000);
        });
        menu.addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), QStringLiteral("Delete Bookmark"), this, [id] { browser().deleteBookmark(id); });
        menu.addSeparator();
    }
    menu.addAction(QStringLiteral("Show All Bookmarks"), this, [this] { browser().pages().show(*m_model, summit::kBookmarksPage); });
    menu.addAction(QStringLiteral("Hide Bookmarks Bar"), this, [] { browser().setBookmarksBarShown(false); });
    menu.exec(global);
}

void BrowserWindow::addTabContainerMenus(QMenu& menu, Tab& tab)
{
    if (m_model->isPrivate() || !m_model->webApp().empty() || tab.unrecorded() || tab.isTor())
        return;
    const uint64_t id = tab.id();
    auto swatch = [](const std::string& color, bool temporary) {
        QPixmap pixmap(12, 12);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor code(qt(Browser::containerColorCode(color)));
        if (temporary) {
            painter.setPen(QPen(code, 2));
            painter.drawEllipse(QRectF(2, 2, 8, 8));
        } else {
            painter.setPen(Qt::NoPen);
            painter.setBrush(code);
            painter.drawEllipse(QRectF(1, 1, 10, 10));
        }
        return QIcon(pixmap);
    };
    // Reopen in ▸ (#634): none, a new temporary container, the others.
    auto* reopen = menu.addMenu(QStringLiteral("Reopen in Container"));
    if (tab.container())
        reopen->addAction(QStringLiteral("No Container"), this, [this, id] {
            if (auto* tab = m_model->find(id))
                browser().reopenInContainer(*tab, summit::kNewTabsNoContainer);
        });
    reopen->addAction(QStringLiteral("New Temporary Container"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            browser().reopenInContainer(*tab, summit::kNewTabsTemporary);
    });
    bool separated = false;
    for (const auto& container : browser().containers()) {
        if (container.id == tab.container())
            continue;
        if (!std::exchange(separated, true))
            reopen->addSeparator();
        const uint32_t to = container.id;
        reopen->addAction(swatch(container.color, browser().isTemporaryContainer(to)), qt(container.name), this, [this, id, to] {
            if (auto* tab = m_model->find(id))
                browser().reopenInContainer(*tab, to);
        });
    }
    // Always Open This Site in ▸ (#635): the lasting containers, the rule's
    // marked, and Any Container (no rule).
    if (Browser::containerRuleSite(tab).empty())
        return;
    const uint32_t current = browser().siteRuleContainer(tab);
    reopen->addSeparator();
    auto* always = reopen->addMenu(QStringLiteral("Always Open This Site in"));
    auto* choices = new QActionGroup(always);
    auto choose = [this, id](uint32_t container) {
        if (auto* tab = m_model->find(id))
            browser().alwaysOpenSiteIn(*tab, container);
    };
    for (const auto& container : browser().containers()) {
        if (browser().isTemporaryContainer(container.id))
            continue;
        const uint32_t to = container.id;
        auto* item = always->addAction(swatch(container.color, false), qt(container.name), this, [choose, to] { choose(to); });
        item->setCheckable(true);
        item->setChecked(current == to);
        choices->addAction(item);
    }
    always->addSeparator();
    auto* any = always->addAction(QStringLiteral("Any Container"), this, [choose] { choose(0); });
    any->setCheckable(true);
    any->setChecked(current == 0);
    choices->addAction(any);
}

void BrowserWindow::showNewTabMenu(const QPoint& global)
{
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(m_model->isPrivate() ? QStringLiteral("New Tab") : QStringLiteral("New Tab Without Container"), this, [this] {
        m_model->newTab();
    });
    if (!m_model->isPrivate() && m_model->webApp().empty()) {
        menu->addAction(QStringLiteral("New Temporary Container Tab"), this, [this] {
            browser().openInContainer(*m_model, summit::kNewTabsTemporary);
        });
        if (!browser().containers().empty())
            menu->addSeparator();
        for (const auto& container : browser().containers()) {
            const uint32_t id = container.id;
            QPixmap swatch(12, 12);
            swatch.fill(QColor(qt(Browser::containerColorCode(container.color))));
            menu->addAction(QIcon(swatch), qt(container.name), this, [this, id] { browser().openInContainer(*m_model, id); });
        }
        menu->addSeparator();
        menu->addAction(QStringLiteral("Manage Containers…"), this, [] {
            if (browser().preferencesOpener)
                browser().preferencesOpener("containers");
        });
    }
    menu->popup(global);
}

void BrowserWindow::confirmChoice(const std::string& title, const std::string& text, const std::string& button, std::function<void()> yes)
{
    auto* box = new QMessageBox(QMessageBox::Question, qt(title), qt(title), QMessageBox::Cancel, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setInformativeText(qt(text));
    box->setTextFormat(Qt::PlainText);
    auto* accept = box->addButton(qt(button), QMessageBox::AcceptRole);
    box->setDefaultButton(accept);
    connect(box, &QMessageBox::finished, this, [box, accept, yes = std::move(yes)] {
        if (box->clickedButton() == accept)
            yes();
    });
    box->open();
}

void BrowserWindow::actionNotice(const std::string& text, std::vector<summit::desktop::WindowDelegate::NoticeAction> actions)
{
    while (auto* item = m_actionNoticeButtons->takeAt(0)) {
        if (auto* widget = item->widget())
            widget->deleteLater();
        delete item;
    }
    m_actionNoticeText->setText(qt(text));
    m_actionNoticeClosed = {};
    bool first = true;
    for (auto& action : actions) {
        if (action.label.empty()) {
            m_actionNoticeClosed = std::move(action.run);
            continue;
        }
        auto* button = new QPushButton(qt(action.label), m_actionNotice);
        if (std::exchange(first, false))
            button->setDefault(true);
        connect(button, &QPushButton::clicked, this, [this, run = std::move(action.run)] {
            // The bar goes first: the action may show another message.
            m_actionNotice->hide();
            auto copy = run;
            if (copy)
                copy();
        });
        m_actionNoticeButtons->addWidget(button);
    }
    m_actionNotice->show();
    announce(this, m_actionNoticeText->text());
}

void BrowserWindow::showStatus(const QString& text, int milliseconds)
{
    m_message = text;
    m_messageTimer->start(milliseconds);
    updateStatus();
    announce(this, text);
}

// Over the page's lower corner, so that the page keeps its size: the link under
// the pointer, or the last message for as long as it lasts.
void BrowserWindow::updateStatus()
{
    auto* tab = selectedTab();
    const auto link = tab && m_model->chromeShown().status ? qt(tab->hoveredLink()) : QString();
    const auto text = tab && !tab->swipeLabel().empty() ? qt(tab->swipeLabel())
        : !link.isEmpty() ? link : m_messageTimer->isActive() ? m_message : QString();
    m_status->setText(text);
    m_status->resize(m_status->sizeHint().boundedTo(m_stack->size()));
    m_status->move(0, m_stack->height() - m_status->height());
    m_status->setVisible(!text.isEmpty());
    m_status->raise();
}

void BrowserWindow::dismissNotice(const std::string& text)
{
    if (m_actionNotice->isVisible() && m_actionNoticeText->text() == qt(text))
        m_actionNotice->hide();
}

void BrowserWindow::showTabMenu(Tab* tab, const QPoint& global)
{
    if (!tab)
        return;
    uint64_t id = tab->id();
    QMenu menu(this);
    // As GNOME's (gnome/BrowserWindowMenus.cpp): the tab, where it can go, its
    // address, more about it and all tabs, and closing.
    menu.addAction(QStringLiteral("Reload"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            browser().reload(*tab);
    });
    menu.addAction(QStringLiteral("Duplicate Tab"), this, [this, id] {
        if (auto* tab = m_model->find(id); tab && !tab->url().empty())
            m_model->newTab(tab->url(), true, tab, 0, tab->container());
    });
    menu.addAction(QStringLiteral("Rename Tab…"), this, [this, id] { askTabName(id); });
    menu.addAction(tab->pinned() ? QStringLiteral("Unpin Tab") : QStringLiteral("Pin Tab"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            browser().setPinned(*tab, !tab->pinned());
    });
    if (tab->pinned() && !tab->offTheRecord() && tab->pinTarget() != tab->url()) {
        if (!tab->pinTarget().empty())
            menu.addAction(QStringLiteral("Back to Pinned Page · ") + qt(summit::AddressHost(tab->pinTarget())), this, [this, id] {
                if (auto* tab = m_model->find(id)) m_model->backToPin(*tab);
            });
        if (!summit::WebActionURL(tab->url()).empty())
            menu.addAction(QStringLiteral("Use Current Page as Pin"), this, [this, id] {
                if (auto* tab = m_model->find(id)) m_model->updatePin(*tab);
            });
        // #632: the page to a tab of its own, the pin back to its page.
        if (!tab->url().empty())
            menu.addAction(QStringLiteral("Separate from Pin"), this, [this, id] {
                if (auto* tab = m_model->find(id)) m_model->separateFromPin(*tab);
            });
    }
    if (tab->pinned() && !tab->offTheRecord()) {
        menu.addAction(QStringLiteral("Edit Pin…"), this, [this, id] { editPin(id); });
        if (browser().profile().tabPreferences.unreadBadges) {
            const std::string site = tab->unreadSite();
            auto* unread = menu.addAction(QStringLiteral("Show Unread Count"), this, [site] {
                // On or off for the pinned site.
                auto& off = browser().profile().tabPreferences.unreadBadgesOff;
                if (!off.erase(site))
                    off.insert(site);
                browser().tabPreferencesChanged();
            });
            unread->setCheckable(true);
            unread->setChecked(!browser().profile().tabPreferences.unreadBadgesOff.count(site));
        }
    }
    menu.addAction(tab->muted() ? QStringLiteral("Unmute Tab") : QStringLiteral("Mute Tab"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            browser().setMuted(*tab, !tab->muted());
    });
    addMuteSite(menu, id);
    menu.addSeparator();
    // Tab groups, or a pinned tab's folder (#736).
    addTabGroupMenus(menu, *tab);
    auto* moveTo = menu.addMenu(QStringLiteral("Move Tab to"));
    auto* move = moveTo->addAction(QStringLiteral("New Window"), this, [this, id] {
        auto* tab = m_model->find(id);
        if (!tab || m_model->tabs().size() < 2)
            return;
        auto* window = new BrowserWindow(m_model->isPrivate(), m_model->isTor());
        if (browser().transferTab(*tab, window->window(), 0))
            window->show();
        else
            window->close();
    });
    move->setEnabled(m_model->tabs().size() > 1);
    addTabMoveMenu(*moveTo, id);
    addTabSpaceMenu(*moveTo, *tab);
    addTabContainerMenus(menu, *tab);
    // Tab tiling (#336).
    auto* tileWith = menu.addMenu(QStringLiteral("Tile with"));
    for (const Tab* other : m_model->stripTabs()) {
        if (other == tab)
            continue;
        QString label = qt(other->displayTitle());
        if (label.size() > 60)
            label = label.left(57) + QStringLiteral("…");
        const uint64_t otherId = other->id();
        tileWith->addAction(label, this, [this, id, otherId] {
            auto* anchor = m_model->find(id);
            auto* tile = m_model->find(otherId);
            if (anchor && tile)
                tileWithMessage(m_model->tile(*tile, *anchor));
        });
    }
    tileWith->setEnabled(!tileWith->isEmpty());
    if (m_model->tilingOf(*tab))
        menu.addAction(QStringLiteral("Untile Tab"), this, [this, id] {
            if (auto* tab = m_model->find(id))
                m_model->untile(*tab);
        });
    menu.addSeparator();
    // Copy Address, or the highlighted tabs' addresses (#633).
    const bool several = tab->highlighted() || (tab == selectedTab()
        && std::any_of(m_model->tabs().begin(), m_model->tabs().end(), [](auto& other) { return other->highlighted(); }));
    auto* copy = menu.addAction(several ? QStringLiteral("Copy Addresses") : QStringLiteral("Copy Address"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            if (const auto text = m_model->addresses(*tab); !text.empty())
                QGuiApplication::clipboard()->setText(qt(text));
    });
    copy->setEnabled(!tab->url().empty());
    if (!tab->unrecorded())
        addSendToDevice(*menu.addMenu(QStringLiteral("Send to Device")), tab->url(), tab->title());
    menu.addSeparator();
    auto* more = menu.addMenu(QStringLiteral("More for This Tab"));
    addTabNameMenu(*more, id);
    // As air/OS's tab menu: frees what the page holds (it loads again
    // when selected).
    auto* unload = more->addAction(QStringLiteral("Unload Tab"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            browser().unloadByUser({ tab->id() });
    });
    unload->setEnabled(tab->view() && !m_model->onScreen(*tab));
    more->addSeparator();
    // Off the record (#345), as air/OS's tab menu.
    if (tab->offTheRecord())
        more->addAction(QStringLiteral("End Off-the-Record Visit"), this, [this, id] {
            if (auto* tab = m_model->find(id))
                browser().endOffTheRecord(*tab);
        });
    else if (browser().canGoOffTheRecord(*tab))
        more->addAction(QStringLiteral("Reload Off the Record"), this, [this, id] {
            if (auto* tab = m_model->find(id))
                browser().reloadOffTheRecord(*tab);
        });
    // Forget This Site… for the tab's site (#328).
    if (!m_model->isPrivate()) {
        const std::string site = Browser::siteToForget(*tab);
        auto* forget = more->addAction(QStringLiteral("Forget This Site…"), this, [this, site] {
            confirm("Forget " + site + "?",
                browser().forgetSiteText(site), "Forget", [site](bool forget) {
                    if (forget)
                        browser().forgetSite(site);
                });
        });
        forget->setEnabled(!site.empty());
    }
    auto* all = menu.addMenu(QStringLiteral("All Tabs"));
    all->addAction(QStringLiteral("Tidy Tabs"), this, [this] { tidyTabs(); });
    // Tab hygiene (#633).
    all->addAction(QStringLiteral("Sort by Site"), this, [this] { m_model->sortTabs(summit::TabSort::Site); });
    all->addAction(QStringLiteral("Sort by Title"), this, [this] { m_model->sortTabs(summit::TabSort::Title); });
    all->addSeparator();
    all->addAction(QStringLiteral("Bookmark All Tabs"), this, [this] {
        const auto [added, folder] = browser().bookmarkTabs(*m_model);
        showStatus(added ? QStringLiteral("%1 tabs bookmarked in Other Bookmarks › %2").arg(added).arg(qt(folder))
                                       : QStringLiteral("None of these tabs can be bookmarked."), 5000);
    });
    all->addAction(QStringLiteral("Unload Other Tabs"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            m_model->unloadOtherTabs(*tab);
    });
    all->addAction(QStringLiteral("Close Duplicate Tabs"), this, [this] {
        if (!m_model->closeDuplicateTabs())
            showNotice(QStringLiteral("No tab shows the same page as another."));
    });
    if (browser().canMergeWindows(*m_model)) {
        all->addSeparator();
        all->addAction(QStringLiteral("Merge All Windows"), this, [this] { mergeWindows(); });
    }
    addTabUndoMenu(menu);
    menu.addSeparator();
    menu.addAction(QStringLiteral("Close Tab"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            m_model->closeByUser(*tab);
    });
    auto* others = menu.addAction(QStringLiteral("Close Other Tabs"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            m_model->closeOtherTabs(*tab);
    });
    using Beside = summit::desktop::Window::Beside;
    others->setEnabled(!m_model->tabsBeside(*tab, Beside::Both).empty());
    auto* left = menu.addAction(QStringLiteral("Close Tabs to the Left"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            m_model->closeTabsToLeft(*tab);
    });
    left->setEnabled(!m_model->tabsBeside(*tab, Beside::Left).empty());
    auto* right = menu.addAction(QStringLiteral("Close Tabs to the Right"), this, [this, id] {
        if (auto* tab = m_model->find(id))
            m_model->closeTabsToRight(*tab);
    });
    right->setEnabled(!m_model->tabsBeside(*tab, Beside::Right).empty());
    menu.addAction(m_reopenTab);
    menu.exec(global);
}

// The bar has every tab: those of other spaces are hidden (#685), and in the
// sidebar the pinned ones.
void BrowserWindow::showStripTabs()
{
    m_updatingTabs = true;
    m_tabBar->many = true;
    for (int i = 0; i < m_tabBar->count(); ++i)
        if (Tab* tab = tabAt(i)) {
            // Only a change: Qt's setTabVisible forgets a pending layout
            // when it is told what already holds.
            const bool shown = m_model->inStrip(*tab) && !(m_tabBar->vertical() && tab->pinned()) && sidebarHas(*tab);
            if (m_tabBar->isTabVisible(i) != shown) {
                m_tabBar->setTabVisible(i, shown);
                // Qt shows a tab's buttons with it, those it had hidden too.
                if (shown)
                    updateTab(*tab);
            }
        }
    if (const Tab* selected = m_model->selected(); selected && indexOf(*selected) >= 0)
        m_tabBar->setCurrentIndex(indexOf(*selected));
    m_updatingTabs = false;
    m_tabBar->updateGeometry();
}

// reveal: the sidebar scrolls to the selected tab.
void BrowserWindow::updateTabLayout(bool reveal)
{
    const bool vertical = browser().profile().verticalTabs;
    const bool compact = vertical && browser().profile().verticalTabsCollapsed;
    // On that side as seen: a right-to-left layout turns the row around.
    const auto direction = browser().sidebarOnRight() != isRightToLeft() ? QBoxLayout::RightToLeft : QBoxLayout::LeftToRight;
    if (m_pageRow->direction() != direction) {
        closeTabCard(false);
        closeGroupPanel();
        m_pageRow->setDirection(direction);
        m_tabEdge->update();
    }
    for (auto* action : m_sidebarSides->actions()) {
        action->setEnabled(vertical);
        action->setChecked(action->data().toBool() == browser().sidebarOnRight());
    }
    placeAddress();
    m_verticalTabs->setChecked(vertical);
    m_collapseTabs->setEnabled(vertical);
    m_collapseTabs->setText(compact ? QStringLiteral("&Expand Sidebar") : QStringLiteral("Collaps&e Sidebar"));
    m_collapseTabs->setIcon(SidebarIcon(palette().color(QPalette::WindowText), browser().sidebarOnRight()));
    m_collapseButton->setToolTip(m_collapseTabs->text());
    m_collapseButton->setAccessibleName(m_collapseTabs->text());
    static_cast<QBoxLayout*>(m_tabActions->layout())->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    // Collapsed, the header's icons stack.
    static_cast<QBoxLayout*>(m_tabHeader->layout())->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    if (vertical != m_tabBar->vertical()) {
        // The tabs, New Tab and the tab actions: in the sidebar, or the strip.
        auto* row = static_cast<QBoxLayout*>(m_tabRow->layout());
        auto* header = static_cast<QBoxLayout*>(m_tabHeader->layout());
        for (QWidget* widget : { static_cast<QWidget*>(m_tabBar), static_cast<QWidget*>(m_newTabButton), m_tabActions }) {
            row->removeWidget(widget);
            header->removeWidget(widget);
            m_tabSections->removeWidget(widget);
        }
        if (vertical) {
            // After the divider, before the live folders.
            m_tabSections->insertWidget(m_tabSections->indexOf(m_liveFolders), m_tabBar);
            const int at = header->indexOf(m_allTabsButton);
            header->insertWidget(at, m_newTabButton);
            header->insertWidget(at + 1, m_tabActions);
        } else {
            // List All Tabs stays at the end of the horizontal strip.
            row->insertWidget(0, m_tabBar, 1);
            row->insertWidget(2, m_newTabButton); // after m_tabRowEnd
            row->insertWidget(3, m_tabActions);
        }
        m_tabBar->setShape(vertical ? QTabBar::RoundedWest : QTabBar::RoundedNorth);
        m_tabBar->setSizePolicy(vertical ? QSizePolicy::Ignored : QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_tabBar->setUsesScrollButtons(!vertical);
    }
    m_tabBar->setCompact(compact);
    // Pinned tabs are the grid's tiles in the sidebar, not its rows. The
    // selected one stays the bar's current tab (hidden: no row selected).
    showStripTabs();
    updateSidebarRows();
    for (const auto& tab : m_model->tabs())
        updateTab(*tab);
    // Lays the tabs out again, once for all of them.
    m_tabBar->setIconSize(m_tabBar->iconSize());
    m_tabBar->updateGeometry();
    showChromeParts();
    if (!m_tabWidthDragged && !compact) {
        // Expanding restores the width last dragged (in any window).
        if (const int width = browser().profile().verticalTabsWidth)
            m_expandedTabWidth = std::clamp(width, kMinimumTabWidth, kMaximumTabWidth);
    }
    setTabSidebarWidth(tabSidebarWidth());
    updatePinnedTiles();
    fillSpaceFoot();
    fillSidebarBookmarks();
    if (reveal)
        revealSelectedTab();
    // Cards in the expanded sidebar, else the toolbar's button (#646).
    mediaCardsChanged();
    // Live folders, and what is due now that they show (#737).
    liveFoldersChanged();
    browser().liveFoldersShown();
}

int BrowserWindow::tabSidebarWidth() const
{
    if (browser().profile().verticalTabsCollapsed)
        return kCollapsedTabWidth + tabScrollBarWidth();
    // All of the toolbar's buttons that show, with the address field there.
    return m_addressAside ? std::max(m_expandedTabWidth, m_toolbar->sizeHint().width() + m_menuButton->sizeHint().width() + 8) : m_expandedTabWidth;
}

int BrowserWindow::tabScrollBarWidth() const
{
    const auto* bar = m_tabScroll->verticalScrollBar();
    return m_tabBar->vertical() && bar->maximum() > 0 && !bar->style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, bar) ? bar->sizeHint().width() : 0;
}

void BrowserWindow::tabScrollBarChanged()
{
    if (!m_model || !m_tabBar->vertical())
        return;
    // Collapsed, the sidebar is wider by it, as the icons need all of theirs.
    setTabSidebarWidth(tabSidebarWidth());
    layoutPinnedTiles();
}

void BrowserWindow::setTabSidebarWidth(int width)
{
    if (m_tabSidebar->minimumWidth() == width && m_tabSidebar->maximumWidth() == width)
        return;
    m_tabSidebar->setFixedWidth(width);
    layoutPinnedTiles();
    fillSpaceFoot();
    // Icon-only bookmarks keep their grid cells as wide as the column.
    if (m_sidebarBookmarks->viewMode() == QListView::IconMode)
        m_sidebarBookmarks->setGridSize(QSize(width - tabScrollBarWidth() - 12, 30));
}

void BrowserWindow::tabEdgeDragged(int width)
{
    if (!browser().profile().verticalTabs)
        return;
    m_tabWidthDragged = true;
    if (browser().profile().verticalTabsCollapsed) {
        // Wider than the threshold: expanded, following the pointer.
        if (width > kCollapseTabWidth) {
            m_expandedTabWidth = std::clamp(width, kMinimumTabWidth, kMaximumTabWidth);
            browser().setVerticalTabsCollapsed(false);
        }
        return;
    }
    if (width < kCollapseTabWidth) {
        browser().setVerticalTabsCollapsed(true);
        return;
    }
    m_expandedTabWidth = std::clamp(width, kMinimumTabWidth, kMaximumTabWidth);
    setTabSidebarWidth(tabSidebarWidth());
}

void BrowserWindow::tabEdgeReleased()
{
    if (!m_tabWidthDragged)
        return;
    m_tabWidthDragged = false;
    // The expanded width is remembered when the drag ends.
    if (!browser().profile().verticalTabsCollapsed)
        browser().setVerticalTabsWidth(m_expandedTabWidth);
}

void BrowserWindow::revealSelectedTab()
{
    // The selected tab's row, scrolled into the sidebar's view.
    const Tab* tab = m_model ? m_model->selected() : nullptr;
    m_revealing.setRemainingTime(1000);
    if (tab && tab->pinned())
        revealPin(tab->pinID());
    if (!tab || tab->pinned() || !m_tabBar->vertical())
        return;
    const uint64_t id = tab->id();
    QTimer::singleShot(0, this, [this, id] {
        const Tab* tab = m_model ? m_model->find(id) : nullptr;
        const int index = tab ? indexOf(*tab) : -1;
        if (index < 0 || !m_tabBar->vertical())
            return;
        const QRect row = tabRow(index).translated(m_tabBar->pos());
        m_tabScroll->ensureVisible(row.center().x(), row.center().y(), 0, row.height() / 2 + 2);
    });
}

// A saved window's tabs together (#1233): each would lay out every tab
// and make every tile again.
void BrowserWindow::updateTabLayoutSoon()
{
    if (!std::exchange(m_tabLayoutDue, true))
        QTimer::singleShot(0, this, [this] {
            m_tabLayoutDue = false;
            updateTabLayout();
        });
}

void BrowserWindow::tabPinnedChanged(Tab& tab)
{
    if (m_model->restoring()) {
        updateTabLayoutSoon();
        return;
    }
    updateTabLayout(!m_pins || &tab == m_model->selected()); // (a pin that is moved stays in view)
    updateTab(tab);
}

QTabBar* BrowserWindow::tabStrip() const { return m_tabBar; }

void BrowserWindow::updatePinnedTiles()
{
    if (m_pins) // the profile's (BrowserWindowPins.cpp)
        return pinsChanged();
    for (auto& entry : m_pinnedTiles) {
        entry.second->hide();
        entry.second->deleteLater();
    }
    m_pinnedTiles.clear();
    if (m_tabBar->vertical()) {
        for (Tab* tab : m_model->stripTabs()) {
            if (!tab->pinned() || inFolderTile(*tab))
                continue;
            auto* tile = new PinnedTile(m_pinnedGrid);
            const uint64_t id = tab->id();
            tile->setProperty(kTabId, QVariant::fromValue<qulonglong>(id));
            tile->installEventFilter(this);
            connect(tile, &QToolButton::clicked, this, [this, id] {
                if (auto* tab = m_model->find(id))
                    m_model->select(*tab);
                // Checked while selected only (a click on the selected one).
                if (auto it = m_pinnedTiles.find(id); it != m_pinnedTiles.end())
                    it->second->setChecked(m_model->selected() && m_model->selected()->id() == id);
            });
            tile->badgeClicked = [this, id] {
                if (auto* tab = m_model->find(id))
                    browser().setMuted(*tab, !tab->muted());
            };
            m_pinnedTiles.emplace(id, tile);
            watchTabTile(tile, id);
            updatePinnedTile(*tab);
        }
    }
    updateFolderTiles();
    layoutPinnedTiles();
}

void BrowserWindow::layoutPinnedTiles()
{
    auto* grid = static_cast<QGridLayout*>(m_pinnedGrid->layout());
    while (auto* item = grid->takeAt(0))
        delete item;
    for (int column = 0; column < grid->columnCount(); ++column)
        grid->setColumnStretch(column, 0);
    const auto favorites = favoriteTiles();
    const bool any = !m_pinnedTiles.empty() || hasFolderTiles() || !favorites.empty();
    m_pinnedGrid->setVisible(any && m_tabBar->vertical());
    if (!any)
        return;
    // As many tiles in a row as fit (one when collapsed), in the tabs' order.
    const QMargins margins = grid->contentsMargins();
    const int room = m_tabSidebar->minimumWidth() - tabScrollBarWidth() - margins.left() - margins.right();
    const int columns = browser().profile().verticalTabsCollapsed ? 1 : std::max(1, (room + grid->spacing()) / (40 + grid->spacing()));
    int at = 0;
    const auto add = [&](QToolButton* tile) {
        if (!tile)
            return;
        grid->addWidget(tile, at / columns, at % columns, columns == 1 ? Qt::AlignHCenter : Qt::Alignment());
        tile->show();
        ++at;
    };
    for (auto* tile : favorites)
        add(tile);
    for (const auto& tab : m_model->tabs()) {
        auto it = m_pinnedTiles.find(tab->id());
        add(it == m_pinnedTiles.end() ? folderTileAt(*tab) : it->second);
    }
    if (columns > 1)
        grid->setColumnStretch(columns, 1);
}

// The icon of a page without one; faded for a tab that is not loaded, as
// TabIcon.
QIcon BrowserWindow::standInIcon(const QSize& size, bool faded) const
{
    const bool themed = m_tabBar->vertical() && m_tabSidebar->themed();
    const QColor ink = themed ? palette().color(QPalette::WindowText) : QColor();
    // One for all tabs, as TabIcon.
    static QHash<QString, QIcon> made;
    const QString key = QStringLiteral("%1 %2 %3 %4 %5 %6").arg(size.width()).arg(devicePixelRatioF()).arg(ink.isValid() ? ink.rgba() : 0)
        .arg(faded).arg(style()->name(), QIcon::themeName());
    if (const auto found = made.constFind(key); found != made.constEnd())
        return *found;
    const QIcon icon = style()->standardIcon(QStyle::SP_FileIcon);
    return *made.insert(key, themed || faded ? InkedIcon(icon, size, devicePixelRatioF(), ink, faded ? 0.6 : 1) : icon);
}

void BrowserWindow::updatePinnedTile(Tab& tab)
{
    auto it = m_pinnedTiles.find(tab.id());
    if (it == m_pinnedTiles.end())
        return;
    auto* tile = static_cast<PinnedTile*>(it->second);
    // Faded while unloaded; its unread count as a badge (#632).
    const bool faded = tab.unloaded() && &tab != selectedTab();
    const auto unread = tab.unread();
    QIcon icon = tab.loading() ? QIcon::fromTheme(QStringLiteral("view-refresh")) : TabIcon(tab.icon(), faded, false);
    if (icon.isNull())
        icon = standInIcon(tile->iconSize(), faded);
    tile->setIcon(icon);
    tile->badge = tab.muted() ? style()->standardIcon(QStyle::SP_MediaVolumeMuted)
        : tab.playingAudio() ? style()->standardIcon(QStyle::SP_MediaVolume) : QIcon();
    tile->unread = unread.count ? std::optional<QString>(qt(summit::UnreadBadgeText(unread.count))) : std::nullopt;
    QString title = qt(tab.displayTitle());
    if (unread.count > 0)
        title += QStringLiteral(" (%1 unread)").arg(unread.count);
    tile->setToolTip(tab.muted() ? title + QStringLiteral(" (muted)") : title);
    tile->setAccessibleName(title);
    tile->setChecked(m_model->selected() == &tab);
    tile->update();
}

bool BrowserWindow::pinnedTileEvent(QObject* object, QEvent* event)
{
    auto* tile = qobject_cast<QToolButton*>(object);
    const QVariant id = object->property(kTabId);
    if (!tile || !id.isValid() || tile->parentWidget() != m_pinnedGrid)
        return false;
    Tab* tab = m_model->find(id.toULongLong());
    if (!tab)
        return false;
    switch (event->type()) {
    case QEvent::ContextMenu:
        showTabMenu(tab, static_cast<QContextMenuEvent*>(event)->globalPos());
        return true;
    case QEvent::MouseButtonPress: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        m_tilePress = mouse->button() == Qt::LeftButton ? mouse->position().toPoint() : QPoint();
        return false;
    }
    case QEvent::MouseButtonRelease:
        // A middle click: as Preferences say for a pinned tab (#632).
        if (static_cast<QMouseEvent*>(event)->button() != Qt::MiddleButton)
            return false;
        m_model->closeByUser(*tab);
        return true;
    case QEvent::MouseMove: {
        // Dragged as a row is: onto another tile (its place), or onto the
        // page (tiled) or another window.
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!(mouse->buttons() & Qt::LeftButton) || m_tilePress.isNull()
            || (mouse->position().toPoint() - m_tilePress).manhattanLength() < QApplication::startDragDistance())
            return false;
        m_tilePress = {};
        tile->setDown(false);
        if (m_tabBar->dragOut)
            m_tabBar->dragOut(indexOf(*tab), m_tabBar->currentIndex());
        return true;
    }
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        auto* drag = static_cast<QDropEvent*>(event);
        const Tab* dragged = draggedTab(drag->mimeData());
        if (!dragged || !dragged->pinned())
            return false;
        drag->setDropAction(Qt::MoveAction);
        drag->accept();
        return true;
    }
    case QEvent::Drop: {
        auto* drop = static_cast<QDropEvent*>(event);
        const Tab* dragged = draggedTab(drop->mimeData());
        if (!dragged || !dragged->pinned())
            return false;
        drop->setDropAction(Qt::MoveAction);
        drop->accept();
        // After the drag: moving remakes the tiles, this one too.
        const uint64_t from = dragged->id(), to = tab->id();
        QTimer::singleShot(0, this, [this, from, to] {
            Tab* moved = m_model->find(from);
            Tab* target = m_model->find(to);
            if (!moved || !target)
                return;
            if (const int index = indexOf(*target); index >= 0 && moved != target)
                m_model->moveByUser(*moved, static_cast<size_t>(index));
            m_model->select(*moved);
        });
        return true;
    }
    default:
        return false;
    }
}

void BrowserWindow::fillAllTabsMenu(QMenu* menu)
{
    // List All Tabs: every tab of the window (pinned ones first), the
    // selected one checked.
    auto* group = new QActionGroup(menu);
    bool pinned = true;
    for (const auto& listed : m_model->listedTabs(false)) {
        const Tab* tab = listed.tab; // null: a pin that is not used here yet
        if (pinned && !listed.pinned && !menu->isEmpty())
            menu->addSeparator();
        pinned = listed.pinned;
        QString title = qt(listed.title);
        if (title.size() > 60)
            title = title.left(57) + QStringLiteral("…");
        const uint64_t id = listed.id;
        auto* item = menu->addAction(title.replace(QLatin1Char('&'), QStringLiteral("&&")), this, [this, id] {
            if (auto* tab = m_model->listedTab(id))
                m_model->select(*tab);
        });
        // Unloaded tabs faded (#632).
        const auto site = browser().siteIcon(listed.url);
        if (QIcon icon = tab ? TabIcon(tab->icon(), tab->unloaded() && tab != m_model->selected(), tab->unread().count != 0)
                : site ? TabIcon(*site, true, false) : QIcon(); !icon.isNull())
            item->setIcon(icon);
        item->setCheckable(true);
        item->setChecked(tab && tab == m_model->selected());
        group->addAction(item);
    }
}

void BrowserWindow::fillSidebarBookmarks()
{
    // The bookmarks bar's items in the vertical tabs' sidebar, while the bar
    // is on: rows of icon and title (icons alone when collapsed).
    m_sidebarBookmarks->clear();
    m_sidebarBookmarkIcons.clear();
    const auto& bar = browser().profile().bookmarks.Bar();
    const bool shown = browser().bookmarksBarShown() && browser().profile().verticalTabs && m_model->type() != "popup"
        && m_model->webApp().empty() && !bar.children.empty();
    m_sidebarBookmarks->parentWidget()->setVisible(shown);
    if (!shown)
        return;
    const bool compact = browser().profile().verticalTabsCollapsed;
    const int width = m_tabSidebar->minimumWidth() - tabScrollBarWidth() - 12;
    m_sidebarBookmarks->setViewMode(compact ? QListView::IconMode : QListView::ListMode);
    m_sidebarBookmarks->setMovement(QListView::Static);
    m_sidebarBookmarks->setFlow(QListView::TopToBottom);
    m_sidebarBookmarks->setWrapping(false);
    m_sidebarBookmarks->setGridSize(compact ? QSize(width, 30) : QSize());
    const int rowHeight = compact ? 30 : std::max(28, fontMetrics().height() + 12);
    int height = 0;
    for (const auto& node : bar.children) {
        auto* item = new QListWidgetItem(m_sidebarBookmarks);
        item->setData(Qt::UserRole, QVariant::fromValue<qlonglong>(node.id));
        if (node.separator) {
            item->setFlags(Qt::NoItemFlags);
            item->setSizeHint(QSize(compact ? width : 10, 9));
            auto* line = new QFrame;
            line->setFrameShape(QFrame::HLine);
            line->setFrameShadow(QFrame::Sunken);
            line->setContentsMargins(10, 0, 10, 0);
            m_sidebarBookmarks->setItemWidget(item, line);
            height += compact ? rowHeight : 9; // a grid cell when collapsed
            continue;
        }
        const bool folder = node.folder || summit::IsBookmarkQueryURL(node.url);
        const QString title = qt(node.title.empty() ? (node.folder ? "Untitled Folder" : summit::ShortAddress(node.url)) : node.title);
        if (!compact)
            item->setText(title);
        item->setToolTip(folder ? title : title + QStringLiteral("\n") + qt(node.url));
        item->setData(Qt::AccessibleTextRole, title);
        if (folder)
            item->setIcon(QIcon::fromTheme(node.folder ? QStringLiteral("folder") : QStringLiteral("folder-saved-search"),
                style()->standardIcon(QStyle::SP_DirIcon)));
        else {
            item->setData(Qt::UserRole + 1, qt(node.url));
            auto icon = browser().siteIcon(node.url);
            item->setIcon(icon ? iconFor(*icon) : QIcon::fromTheme(QStringLiteral("text-html"), style()->standardIcon(QStyle::SP_FileIcon)));
            m_sidebarBookmarkIcons.emplace(node.url, item);
        }
        item->setSizeHint(QSize(compact ? width : 10, rowHeight));
        height += rowHeight;
    }
    m_sidebarBookmarks->setFixedHeight(height + 4);
    if (!m_model->isPrivate())
        browser().loadSiteIcons();
}

void BrowserWindow::sidebarBookmarkActivated(QListWidgetItem* item, bool newTab)
{
    const auto* node = item ? browser().profile().bookmarks.Find(item->data(Qt::UserRole).toLongLong()) : nullptr;
    if (!node || node->separator)
        return;
    if (node->folder || summit::IsBookmarkQueryURL(node->url)) {
        if (newTab) {
            browser().openFolderInTabs(*m_model, node->id);
            return;
        }
        // Its menu beside it, as the bar's folder buttons open theirs.
        QMenu menu(this);
        FillBookmarkMenuLive(&menu, node->id, this, [this](const std::string& url) { m_model->go(url); },
            [this](int64_t id) { browser().openFolderInTabs(*m_model, id); });
        const QRect rect = m_sidebarBookmarks->visualItemRect(item);
        menu.exec(m_sidebarBookmarks->viewport()->mapToGlobal(QPoint(rect.right() + 4, rect.top())));
        return;
    }
    if (newTab)
        m_model->newTab(node->url, false, selectedTab());
    else
        m_model->go(node->url);
}

void BrowserWindow::windowChromeChanged()
{
    updateSmallWindow();
    if (m_model)
        updateTabLayout();
    extensionActionsChanged();
    updateToolbar();
    // Vertical tabs take the bookmarks bar's items into their sidebar.
    updateBookmarksBar();
}

void BrowserWindow::requestClose()
{
    // Not the person's doing, or already asked (#729).
    if (m_model)
        m_model->closeWithoutAsking();
    QTimer::singleShot(0, this, &QWidget::close);
}

void BrowserWindow::fullscreenChanged(Tab&, bool fullscreen)
{
    m_fullscreenPage = fullscreen;
    m_sidebar->setVisible(!fullscreen && m_sidebarView);
    if (m_model)
        updateTabLayout(); // the bars, the tab strip or the sidebar hide too
    if (fullscreen)
        setWindowState(windowState() | Qt::WindowFullScreen);
    else
        setWindowState(windowState() & ~Qt::WindowFullScreen);
    extensionActionsChanged();
}

// ---------------------------------------------------------------- the page's questions

namespace {

// Esc and the close button press QMessageBox's button with the RejectRole,
// Don't Allow here; for a page's question they are no answer (#1278).
class PermissionBox final : public QMessageBox {
public:
    using QMessageBox::QMessageBox;
    // A key or click meant for the page closes nothing.
    bool settled = false;
    // Hidden with its tab or page.
    bool cancelled = false;
    bool closedByPerson = false;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->matches(QKeySequence::Cancel)) {
            event->accept();
            if (settled)
                close();
            return;
        }
        QMessageBox::keyPressEvent(event);
    }
    void closeEvent(QCloseEvent* event) override
    {
        if (!settled && !cancelled) {
            event->ignore();
            return;
        }
        if (!clickedButton())
            closedByPerson = true;
        QMessageBox::closeEvent(event);
    }
};

} // namespace

void BrowserWindow::showPermissionPrompt(PermissionPrompt& prompt)
{
    auto* box = new PermissionBox(QMessageBox::Question, QStringLiteral("Summit"), permissionQuestion(prompt), QMessageBox::NoButton, this);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    box->setOption(QMessageBox::Option::DontUseNativeDialog); // it would not say how it was closed
#endif
    if (!prompt.detail.empty())
        box->setInformativeText(qt(prompt.detail));
    auto* allow = box->addButton(QStringLiteral("Allow"), QMessageBox::AcceptRole);
    auto* deny = box->addButton(QStringLiteral("Don't Allow"), QMessageBox::RejectRole);
    box->setDefaultButton(allow);
    QCheckBox* remember = nullptr;
    if (prompt.rememberable) {
        // Unticked (#485): one click must not grant a site a device for ever.
        remember = new QCheckBox(prompt.question.empty() ? QStringLiteral("Remember for this site") : QStringLiteral("Remember for these sites"), box);
        remember->setChecked(false);
        box->setCheckBox(remember);
    }
    // A click or key meant for the page answers nothing.
    auto settle = [box, allow, deny, remember](bool settled) {
        box->settled = settled;
        allow->setEnabled(settled);
        deny->setEnabled(settled);
        if (remember)
            remember->setEnabled(settled);
    };
    settle(false);
    QTimer::singleShot(summit::desktop::kPromptSettles, box, [settle, allow] {
        settle(true);
        allow->setFocus();
    });
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto answer = prompt.answer;
    m_prompt = &prompt;
    m_promptBox = box;
    connect(box, &QMessageBox::finished, this, [this, box, allow, remember, answer, promptPtr = &prompt](int) {
        if (m_prompt == promptPtr)
            m_prompt = nullptr;
        if (!box->cancelled && answer)
            answer(box->closedByPerson ? PermissionAnswer::NotNow
                    : box->clickedButton() == allow ? PermissionAnswer::Allow
                                                    : PermissionAnswer::DontAllow,
                remember && remember->isChecked());
    });
    box->open();
}

// Asked after a sign-in (#487); never in private windows (Passwords).
void BrowserWindow::offerToSavePassword(const summit::desktop::PasswordSaveOffer& offer)
{
    const QString heading = (offer.update ? QStringLiteral("Update the password for %1?") : QStringLiteral("Save the password for %1?")).arg(qt(offer.site));
    auto* box = new QMessageBox(QMessageBox::Question, QStringLiteral("Summit"), heading, QMessageBox::NoButton, this);
    box->setInformativeText((offer.user.empty() ? QString() : QStringLiteral("Account: %1\n").arg(qt(offer.user)))
        + QStringLiteral("Summit keeps it in your keyring, encrypted, and fills it when you choose the key in the address field."));
    auto* save = box->addButton(offer.update ? QStringLiteral("Update") : QStringLiteral("Save"), QMessageBox::AcceptRole);
    auto* never = box->addButton(QStringLiteral("Never for This Site"), QMessageBox::DestructiveRole);
    box->addButton(QStringLiteral("Not Now"), QMessageBox::RejectRole);
    box->setDefaultButton(save);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto shared = std::make_shared<std::function<void(summit::desktop::PasswordAnswer)>>(offer.answer);
    connect(box, &QMessageBox::finished, this, [box, save, never, shared](int) {
        if (*shared) {
            auto once = std::move(*shared);
            *shared = nullptr;
            once(box->clickedButton() == save ? summit::desktop::PasswordAnswer::Save
                    : box->clickedButton() == never ? summit::desktop::PasswordAnswer::Never
                                                    : summit::desktop::PasswordAnswer::NotNow);
        }
    });
    box->open();
}

// The VPN button (#333), as air/OS's: its icon says whether pages' traffic
// goes through a VPN; its menu connects, disconnects, opens Proton's app or
// offers it.
void BrowserWindow::vpnChanged(const summit::desktop::VpnState& state)
{
    if (!m_vpnButton)
        return;
    m_vpnAction->setVisible(browser().profile().showVpnButton && state.hasProton());
    m_vpnButton->setIcon(navigationIcon(NavigationIcon::Vpn, state.up() ? QColor(46, 155, 82) : palette().color(QPalette::WindowText)));
    m_vpnButton->setText(state.busy() ? QStringLiteral("…") : QStringLiteral("VPN"));
    m_vpnButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_vpnButton->setToolTip(qt(summit::desktop::VpnSummary(state)));
    m_vpnButton->setStyleSheet(state.up() ? QStringLiteral("QToolButton { font-weight: bold; }") : QString());
    if (m_tabBar)
        tintIcons();
}

void BrowserWindow::fillVpnMenu()
{
    using summit::desktop::Vpn;
    QMenu* menu = m_vpnButton->menu();
    menu->clear();
    const auto state = browser().vpn().state();
    auto note = [&](const std::string& text) { menu->addAction(qt(text))->setEnabled(false); };
    note(summit::desktop::VpnSummary(state));
    if (state.up() && !state.address.empty())
        note("Address: " + state.address);
    menu->addSeparator();
    if (state.up() || state.busy())
        menu->addAction(QStringLiteral("Disconnect"), this, [] { browser().vpn().disconnect(); });
    else if (state.installed || !state.saved.empty())
        menu->addAction(QStringLiteral("Connect"), this, [] { browser().vpn().connect(); });
    if (state.installed) {
        menu->addAction(QStringLiteral("Open Proton VPN"), this, [] { browser().vpn().showApp(); });
        if (state.up())
            note("All of this computer's traffic goes through the VPN.");
    } else {
        menu->addAction(QStringLiteral("Get the Proton VPN App…"), this, [this] { m_model->newTab(Vpn::kDownloadPage); });
        menu->addAction(QStringLiteral("Get the Proton VPN Extension…"), this, [this] { m_model->newTab(Vpn::kExtensionPage); });
    }
    menu->addSeparator();
    menu->addAction(QStringLiteral("Hide VPN Button"), this, [] {
        // Hidden in every window; Preferences › General shows it again.
        browser().profile().showVpnButton = false;
        browser().saveSoon();
        browser().vpnSettingsChanged();
    });
}

// The passkey prompt (#111), as air/OS's PasskeyPrompt: one at a time, over
// the page. A security key's next question replaces it.
void BrowserWindow::showPasskeyPrompt(const summit::desktop::PasskeyPromptFields& fields)
{
    using Kind = summit::desktop::PasskeyPromptFields::Kind;
    if (m_passkeyDialog) {
        m_passkeyDialog->setProperty("summitReplaced", true);
        m_passkeyDialog->close();
    }
    m_passkeyFields = fields;
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle(QStringLiteral("Passkey"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(dialog);
    auto* heading = new QLabel(qt(fields.heading), dialog);
    QFont bold = heading->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * 1.15);
    heading->setFont(bold);
    heading->setWordWrap(true);
    if (fields.fingerprint) {
        // A finger confirms: the glyph beside the heading.
        auto* row = new QHBoxLayout;
        auto* glyph = new QLabel(dialog);
        glyph->setPixmap(QIcon::fromTheme(QStringLiteral("fingerprint"), QIcon::fromTheme(QStringLiteral("auth-fingerprint-symbolic"))).pixmap(48, 48));
        glyph->setAccessibleName(QStringLiteral("Fingerprint reader"));
        row->addWidget(glyph);
        row->addWidget(heading, 1);
        layout->addLayout(row);
    } else
        layout->addWidget(heading);
    for (const auto& line : fields.lines) {
        auto* label = new QLabel(qt(line), dialog);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        layout->addWidget(label);
    }
    QComboBox* accounts = nullptr;
    if (fields.accounts.size() > 1) {
        auto* row = new QHBoxLayout;
        row->addWidget(new QLabel(QStringLiteral("Account:"), dialog));
        accounts = new QComboBox(dialog);
        for (const auto& account : fields.accounts)
            accounts->addItem(qt(account));
        row->addWidget(accounts, 1);
        layout->addLayout(row);
    }
    m_passkeyAccounts = accounts;
    QLineEdit* pin = nullptr;
    QLineEdit* again = nullptr;
    if (fields.pinFields > 0) {
        auto* form = new QFormLayout;
        pin = new QLineEdit(dialog);
        pin->setEchoMode(QLineEdit::Password);
        form->addRow(QStringLiteral("PIN:"), pin);
        if (fields.pinFields > 1) {
            again = new QLineEdit(dialog);
            again->setEchoMode(QLineEdit::Password);
            form->addRow(QStringLiteral("Again:"), again);
        }
        layout->addLayout(form);
    }
    if (!fields.problem.empty()) {
        auto* problem = new QLabel(qt(fields.problem), dialog);
        problem->setWordWrap(true);
        QPalette palette = problem->palette();
        palette.setColor(QPalette::WindowText, QColor(0xc0, 0x1c, 0x28));
        problem->setPalette(palette);
        layout->addWidget(problem);
    }
    m_passkeyNote = new QLabel(qt(fields.note), dialog);
    m_passkeyNote->setWordWrap(true);
    m_passkeyNote->setVisible(!fields.note.empty());
    layout->addWidget(m_passkeyNote);
    auto* buttons = new QDialogButtonBox(dialog);
    QPushButton* confirm = fields.confirm.empty() ? nullptr : buttons->addButton(qt(fields.confirm), QDialogButtonBox::AcceptRole);
    QPushButton* cancel = fields.cancel.empty() ? nullptr : buttons->addButton(qt(fields.cancel), QDialogButtonBox::RejectRole);
    if (confirm)
        confirm->setDefault(true);
    else if (cancel && fields.fingerprint)
        cancel->setAutoDefault(false); // While the reader waits, Return must not reach Cancel.
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, dialog, accounts, pin, again](int result) {
        if (dialog->property("summitReplaced").toBool())
            return;
        dialog->setProperty("summitReplaced", true);
        auto fields = m_passkeyFields;
        auto& passkeys = browser().passkeys();
        // Escape on a prompt that only tells is its OK.
        const bool confirmed = result == QDialog::Accepted || m_passkeyFields.cancel.empty();
        if (!confirmed || fields.kind == Kind::AlreadySaved || fields.kind == Kind::NoPasskey) {
            passkeys.decline(fields.identifier);
            return;
        }
        const int account = accounts ? accounts->currentIndex() : 0;
        if (fields.kind == Kind::SecurityKeyPin || fields.kind == Kind::SecurityKeyNewPin) {
            const std::string problem = passkeys.answerPin(fields.identifier, pin ? pin->text().toStdString() : std::string(),
                again ? again->text().toStdString() : std::string());
            if (!problem.empty()) {
                fields.problem = problem;
                // After this dialog is gone.
                QMetaObject::invokeMethod(this, [this, fields] { showPasskeyPrompt(fields); }, Qt::QueuedConnection);
            }
            return;
        }
        if (fields.kind == Kind::SecurityKeyAccount) {
            passkeys.chooseKeyAccount(fields.identifier, account);
            return;
        }
        passkeys.confirm(fields.identifier, account);
    });
    m_passkeyDialog = dialog;
    dialog->open();
    if (pin)
        pin->setFocus();
}

void BrowserWindow::passkeyNoteChanged(uint64_t identifier, const std::string& note)
{
    if (!m_passkeyDialog || m_passkeyFields.identifier != identifier || !m_passkeyNote)
        return;
    m_passkeyFields.note = note;
    m_passkeyNote->setText(qt(note));
    m_passkeyNote->setVisible(!note.empty());
}

int BrowserWindow::passkeyPromptAccount(uint64_t identifier)
{
    if (!m_passkeyDialog || m_passkeyFields.identifier != identifier || !m_passkeyAccounts)
        return 0;
    return std::max(0, m_passkeyAccounts->currentIndex());
}

void BrowserWindow::closePasskeyPrompt(uint64_t identifier)
{
    if (!m_passkeyDialog || m_passkeyFields.identifier != identifier)
        return;
    m_passkeyDialog->setProperty("summitReplaced", true);
    m_passkeyDialog->close();
}

void BrowserWindow::updateAvailable(const std::string& version, const std::string& page)
{
    // Once a day at most (#481): the release page has the packages.
    auto* box = new QMessageBox(QMessageBox::Information, QStringLiteral("Summit"),
        QStringLiteral("Summit %1 is out.").arg(qt(version)), QMessageBox::NoButton, this);
    auto* download = box->addButton(QStringLiteral("Open Download Page"), QMessageBox::AcceptRole);
    box->addButton(QStringLiteral("Not Now"), QMessageBox::RejectRole);
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [this, box, download, page](int) {
        if (box->clickedButton() == download)
            m_model->newTab(page);
    });
    box->open();
}

void BrowserWindow::showCrashReport(const char* title, const std::string& report, const std::string& form)
{
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QString::fromUtf8(title));
    auto* layout = new QVBoxLayout(dialog);
    auto* question = new QLabel(QString::fromUtf8(summit::crash::kQuestion), dialog);
    question->setWordWrap(true);
    layout->addWidget(question);
    auto* text = new QPlainTextEdit(qt(report), dialog);
    text->setReadOnly(true);
    text->setAccessibleName(QStringLiteral("Report"));
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text->setMinimumSize(480, 200);
    question->setBuddy(text);
    layout->addWidget(text, 1);
    auto* never = new QCheckBox(QString::fromUtf8(summit::crash::kNeverAsk), dialog);
    layout->addWidget(never);
    auto* buttons = new QDialogButtonBox(dialog);
    buttons->addButton(QString::fromUtf8(summit::crash::kSend), QDialogButtonBox::AcceptRole);
    auto* dont = buttons->addButton(QString::fromUtf8(summit::crash::kDontSend), QDialogButtonBox::RejectRole);
    dont->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, never, form](int result) {
        if (never->isChecked())
            browser().neverAskAfterCrash();
        if (result == QDialog::Accepted)
            m_model->newTab(form);
    });
    dialog->open();
}

void BrowserWindow::permissionPromptCancelled(PermissionPrompt& prompt)
{
    if (m_prompt != &prompt || !m_promptBox)
        return;
    m_prompt = nullptr;
    static_cast<PermissionBox*>(m_promptBox.data())->cancelled = true;
    m_promptBox->close();
}

bool BrowserWindow::showScriptDialog(Tab& tab, WebKitScriptDialog* scriptDialog)
{
    auto type = webkit_script_dialog_get_dialog_type(scriptDialog);
    webkit_script_dialog_ref(scriptDialog);
    QString site = qt(summit::ShortAddress(tab.url()));
    QString message = QString::fromUtf8(webkit_script_dialog_get_message(scriptDialog));
    auto finish = [scriptDialog] {
        webkit_script_dialog_close(scriptDialog);
        webkit_script_dialog_unref(scriptDialog);
    };
    if (type == WEBKIT_SCRIPT_DIALOG_PROMPT) {
        auto* dialog = new QInputDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(site);
        dialog->setLabelText(message);
        dialog->setTextValue(QString::fromUtf8(webkit_script_dialog_prompt_get_default_text(scriptDialog)));
        connect(dialog, &QInputDialog::finished, this, [dialog, scriptDialog, finish](int result) {
            if (result == QDialog::Accepted)
                webkit_script_dialog_prompt_set_text(scriptDialog, dialog->textValue().toUtf8().constData());
            finish();
        });
        dialog->open();
        return true;
    }
    auto* box = new QMessageBox(this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowTitle(site);
    if (type == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM) {
        box->setText(QStringLiteral("Leave this page?"));
        box->setInformativeText(QStringLiteral("Changes you made may not be saved."));
        box->addButton(QStringLiteral("Leave"), QMessageBox::AcceptRole);
        box->setDefaultButton(box->addButton(QStringLiteral("Stay"), QMessageBox::RejectRole));
    } else {
        box->setText(message);
        box->setStandardButtons(type == WEBKIT_SCRIPT_DIALOG_ALERT ? QMessageBox::Ok : QMessageBox::Ok | QMessageBox::Cancel);
    }
    connect(box, &QMessageBox::finished, this, [box, scriptDialog, type, finish](int) {
        auto role = box->buttonRole(box->clickedButton());
        bool ok = role == QMessageBox::AcceptRole;
        if (type == WEBKIT_SCRIPT_DIALOG_CONFIRM || type == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM)
            webkit_script_dialog_confirm_set_confirmed(scriptDialog, ok);
        finish();
    });
    box->open();
    return true;
}

void BrowserWindow::askQuestion(const summit::UploadFolderQuestion& words, std::function<void(bool)> answer)
{
    // Not markup: a folder's name can look like it.
    auto* box = new QMessageBox(QMessageBox::Question, qt(words.title), qt(words.text), QMessageBox::NoButton, this);
    box->setTextFormat(Qt::PlainText);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* confirm = box->addButton(qt(words.confirm), QMessageBox::AcceptRole);
    auto* cancel = box->addButton(qt(words.cancel), QMessageBox::RejectRole);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    connect(box, &QDialog::finished, this, [box, confirm, answer = std::move(answer)] { answer(box->clickedButton() == confirm); });
    box->open();
}

std::function<void()> BrowserWindow::askToSendFormAgain(const summit::FormResendQuestion& words, std::function<void(bool)> answer)
{
    auto* box = new QMessageBox(QMessageBox::Question, qt(words.title), qt(words.text), QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* send = box->addButton(qt(words.confirm), QMessageBox::AcceptRole);
    auto* cancel = box->addButton(qt(words.cancel), QMessageBox::RejectRole);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    connect(box, &QDialog::finished, this, [box, send, answer = std::move(answer)] { answer(box->clickedButton() == send); });
    box->open();
    return [box = QPointer<QMessageBox>(box)] {
        if (box)
            box->reject();
    };
}

bool BrowserWindow::showFileChooser(Tab& tab, WebKitFileChooserRequest* request)
{
    QStringList filters;
    if (const char* const* types = webkit_file_chooser_request_get_mime_types(request); types && *types) {
        QStringList patterns;
        for (size_t i = 0; types[i]; ++i) {
            if (types[i][0] == '.')
                patterns << QStringLiteral("*") + QString::fromUtf8(types[i]);
        }
        if (!patterns.isEmpty())
            filters << QStringLiteral("Accepted Files (%1)").arg(patterns.join(QLatin1Char(' ')));
    }
    filters << QStringLiteral("All Files (*)");
    const auto quiet = PrivateDialogs::For(tab.unrecorded());
    auto* dialog = new QFileDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (quiet) {
        dialog->setOption(QFileDialog::DontUseNativeDialog);
        quiet->prepare(*dialog);
    }
    const bool folder = desktop::WantsFolder(request);
    dialog->setFileMode(folder ? QFileDialog::Directory : webkit_file_chooser_request_get_select_multiple(request) ? QFileDialog::ExistingFiles : QFileDialog::ExistingFile);
    if (folder)
        dialog->setOption(QFileDialog::ShowDirsOnly);
    else
        dialog->setNameFilters(filters);
    if (const char* const* types = folder ? nullptr : webkit_file_chooser_request_get_mime_types(request); types && *types) {
        QStringList mimeTypes;
        for (size_t i = 0; types[i]; ++i) {
            if (types[i][0] != '.')
                mimeTypes << QString::fromUtf8(types[i]);
        }
        if (!mimeTypes.isEmpty()) {
            mimeTypes << QStringLiteral("application/octet-stream");
            dialog->setMimeTypeFilters(mimeTypes);
        }
    }
    g_object_ref(request);
    connect(dialog, &QFileDialog::finished, this, [dialog, request, quiet, folder, id = tab.id()](int result) {
        std::vector<std::string> files;
        if (result == QDialog::Accepted) {
            for (const QUrl& url : dialog->selectedUrls())
                if (url.isLocalFile())
                    files.push_back(LocalPath(url));
        }
        if (quiet)
            quiet->forget(*dialog);
        if (!files.empty() && folder)
            desktop::GiveFolder(id, request, files.front());
        else if (!files.empty()) {
            std::vector<const char*> paths;
            for (auto& file : files)
                paths.push_back(file.c_str());
            paths.push_back(nullptr);
            webkit_file_chooser_request_select_files(request, paths.data());
        } else
            webkit_file_chooser_request_cancel(request);
        g_object_unref(request);
    });
    dialog->open();
    return true;
}

bool BrowserWindow::showOptionMenu(Tab& tab, WebKitOptionMenu* menu, const WebKitRectangle& rectangle)
{
    auto* page = pageWidget(tab);
    if (!page)
        return false;
    auto* popup = new QMenu(page);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setMinimumWidth(rectangle.width);
    g_object_ref(menu);
    QAction* selected = nullptr;
    for (guint i = 0; i < webkit_option_menu_get_n_items(menu); ++i) {
        auto* item = webkit_option_menu_get_item(menu, i);
        QString label = QString::fromUtf8(webkit_option_menu_item_get_label(item));
        if (webkit_option_menu_item_is_group_label(item)) {
            popup->addSection(label);
            continue;
        }
        auto* action = popup->addAction(webkit_option_menu_item_is_group_child(item) ? QStringLiteral("    ") + label : label);
        action->setEnabled(webkit_option_menu_item_is_enabled(item));
        action->setCheckable(true);
        action->setChecked(webkit_option_menu_item_is_selected(item));
        if (action->isChecked())
            selected = action;
        connect(action, &QAction::triggered, popup, [menu, i] { webkit_option_menu_activate_item(menu, i); });
    }
    connect(popup, &QMenu::aboutToHide, popup, [menu] {
        // After the triggered action ran.
        QTimer::singleShot(0, [menu] {
            webkit_option_menu_close(menu);
            g_object_unref(menu);
        });
    });
    gulong closeId = g_signal_connect_swapped(menu, "close", G_CALLBACK(+[](QMenu* popup) { popup->close(); }), popup);
    connect(popup, &QObject::destroyed, [menu, closeId] {
        if (g_signal_handler_is_connected(menu, closeId))
            g_signal_handler_disconnect(menu, closeId);
    });
    if (selected)
        popup->setActiveAction(selected);
    popup->popup(page->mapToGlobal(QPoint(rectangle.x, rectangle.y + rectangle.height)));
    return true;
}

void BrowserWindow::notice(const std::string& text)
{
    if (!text.empty())
        showNotice(qt(browser().nameSettings(text)));
}

void BrowserWindow::offerUndoClose(const std::string& text)
{
    showUndoNotice(qt(text));
}

void BrowserWindow::offerUndo(const std::string& text, std::function<void()> undo)
{
    showUndoNotice(qt(text), std::move(undo));
}

void BrowserWindow::showLinkPreview(Tab& preview)
{
    // A card over the pages (m_stack): the site, Open as Tab, Split and
    // Close above the preview's page. Escape closes it.
    closeLinkPreview(preview);
    if (!preview.view())
        return;
    const uint64_t id = preview.id();
    m_preview = new QFrame(m_stack);
    static_cast<QFrame*>(m_preview)->setFrameShape(QFrame::StyledPanel);
    m_preview->setAutoFillBackground(true);
    auto* layout = new QVBoxLayout(m_preview);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(8, 4, 4, 4);
    m_previewSite = new QLabel(m_preview);
    m_previewSite->setTextFormat(Qt::PlainText);
    bar->addWidget(m_previewSite, 1);
    auto button = [&](const QString& label, std::function<void()> run) {
        auto* push = new QPushButton(label, m_preview);
        connect(push, &QPushButton::clicked, this, std::move(run));
        bar->addWidget(push);
        return push;
    };
    button(QStringLiteral("Open as Tab"), [this, id] { m_model->keepPreview(id, false); })->setDefault(true);
    button(QStringLiteral("Split"), [this, id] { m_model->keepPreview(id, true); });
    button(QStringLiteral("Close"), [this, id] { m_model->closePreview(id); });
    layout->addLayout(bar);
    auto* page = new WebViewWidget(preview.view(), m_preview);
    page->installEventFilter(this);
    m_previewPage = page;
    layout->addWidget(page, 1);
    layoutPreview();
    m_preview->show();
    m_preview->raise();
    updatePreviewBar();
    page->setFocus();
}

void BrowserWindow::closeLinkPreview(Tab&)
{
    // Its page widget goes with it (the page may live on in a tab).
    if (!m_preview)
        return;
    // Later: this can run inside its own button's click. A page that moves
    // into a tab is attached to that tab's widget first (WebViewWidget).
    m_preview->hide();
    std::exchange(m_preview, nullptr)->deleteLater();
    m_previewSite = nullptr;
    m_previewPage = nullptr;
    if (auto* tab = selectedTab())
        if (auto* page = pageWidget(*tab))
            page->setFocus();
}

void BrowserWindow::layoutPreview()
{
    if (m_preview)
        m_preview->setGeometry(m_stack->rect().adjusted(48, 24, -48, -24));
}

void BrowserWindow::updatePreviewBar()
{
    auto* preview = m_model ? m_model->preview() : nullptr;
    if (!m_previewSite || !preview)
        return;
    const std::string site = summit::AddressHost(preview->url());
    m_previewSite->setText(qt(site.empty() ? preview->displayTitle() : site));
    m_previewSite->setToolTip(qt(preview->url()));
}

void BrowserWindow::editPin(uint64_t id)
{
    // Edit Pin… (#632): the pin's name (empty: its page's title) and its
    // address, which must be a web address.
    Tab* tab = m_model->find(id);
    if (!tab || !tab->pinned())
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Edit Pin"));
    auto* form = new QFormLayout(&dialog);
    auto* title = new QLineEdit(qt(tab->pinTitle()), &dialog);
    // The page's title as the strip shows it, without an unread count.
    title->setPlaceholderText(qt(summit::ParseUnreadTitle(tab->title()).title));
    auto* address = new QLineEdit(qt(tab->pinTarget()), &dialog);
    // Room for an address (a dialog takes its size hint, as small as its
    // line edits').
    address->setMinimumWidth(address->fontMetrics().averageCharWidth() * 48);
    form->addRow(QStringLiteral("Title:"), title);
    form->addRow(QStringLiteral("Address:"), address);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto check = [buttons, address] {
        buttons->button(QDialogButtonBox::Save)->setEnabled(!summit::WebActionURL(address->text().toStdString()).empty());
    };
    check();
    connect(address, &QLineEdit::textChanged, &dialog, check);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto url = summit::WebActionURL(address->text().toStdString());
    if (Tab* edited = m_model->find(id); edited && !url.empty())
        m_model->editPin(*edited, title->text().toStdString(), url);
}

void BrowserWindow::chooseFile(const std::string& title, bool save, const std::string& suggestedName,
    std::function<void(const std::string&)> answer, bool unrecorded)
{
    const QString path = AskForFile(this, m_model->isPrivate() || unrecorded, save, qt(title), save ? QDir::home().filePath(qt(suggestedName)) : QDir::homePath());
    answer(path.toStdString());
}

void BrowserWindow::openInNewWindow(const QString& url)
{
    if (!m_model->isPrivate())
        Browser::shared().openWaitingSession();
    auto* window = new BrowserWindow(m_model->isPrivate(), m_model->isTor());
    window->window().newTab(url.toStdString());
    window->show();
}

bool BrowserWindow::showContextMenu(ContextMenuInfo& info)
{
    auto* page = pageWidget(*info.tab);
    if (!page)
        return false;
    auto* menu = new QMenu(page);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    WebKitWebView* view = info.tab->view();
    std::function<void()> beforeCopy; // items that go above the one that copies the address
    auto addUrlActions = [&](const std::string& url, const QString& open, const QString& save, const QString& copy, const QString& saveAs) {
        QString address = qt(url);
        menu->addAction(open, this, [this, address] {
            // In the page's container (#528).
            Tab* source = selectedTab();
            m_model->newTab(address.toStdString(), false, source, 0, source ? source->container() : 0);
        });
        if (open.contains(QLatin1String("Link")))
        {
            // A private window's links open in private windows.
            menu->addAction(m_model->isTor() ? QStringLiteral("Open Link in New Tor Window")
                    : m_model->isPrivate() ? QStringLiteral("Open Link in New Private Window") : QStringLiteral("Open Link in New Window"),
                this, [this, address] { openInNewWindow(address); });
            if (!m_model->isPrivate())
                menu->addAction(QStringLiteral("Open Link in New Private Window"), this, [address] { browser().openInPrivateWindow(address.toStdString()); });
            // The other places, one level down: windows, tiles, containers.
            auto* places = menu->addMenu(QStringLiteral("Open Link in"));
            if (!m_model->isTor() && m_model->webApp().empty())
                places->addAction(QStringLiteral("Small Window"), this, [this, address] {
                    auto* source = selectedTab();
                    browser().openSmallWindow(address.toStdString(), m_model->isPrivate(), source ? source->container() : 0);
                });
            if (!m_model->isTor() && (address.startsWith(QLatin1String("http://")) || address.startsWith(QLatin1String("https://"))))
                places->addAction(QStringLiteral("New Tor Window"), this, [address] { browser().openInTorWindow(address.toStdString()); });
            places->addSeparator();
            // Tab tiling (#336).
            for (bool follower : { false, true }) {
                places->addAction(follower ? QStringLiteral("Tiled Follower Tab") : QStringLiteral("Tiled Tab"), this, [this, address, follower] {
                    if (auto* tab = selectedTab())
                        tileWithMessage(m_model->openTiled(*tab, address.toStdString(), follower));
                });
            }
            // Containers (#528): not offered in private and Tor windows, which have none.
            if (!m_model->isPrivate()) {
                places->addSeparator();
                if (m_model->webApp().empty())
                    places->addAction(QStringLiteral("New Temporary Container"), this, [this, address] {
                        browser().openInContainer(*m_model, summit::kNewTabsTemporary, address.toStdString(), selectedTab(), false);
                    });
                for (const auto& container : browser().containers()) {
                    const uint32_t id = container.id;
                    places->addAction(qt(container.name), this, [this, address, id] {
                        m_model->newTab(address.toStdString(), false, selectedTab(), 0, id);
                    });
                }
            }
            // Link preview (#645), for the selected tab's links.
            if (info.tab == selectedTab() && !m_model->preview() && !summit::WebActionURL(address.toStdString()).empty())
                menu->addAction(QStringLiteral("Preview Link"), this, [this, address] {
                    if (auto* tab = selectedTab(); tab && !m_model->previewLink(*tab, address.toStdString()))
                        showNotice(QStringLiteral("This link cannot be previewed here."));
                });
        }
        const bool link = open.contains(QLatin1String("Link"));
        if (link)
            menu->addSeparator();
        // As air/OS's: Save … As… asks where; the download goes to Downloads.
        // Streamed media has a blob: address without data.
        if (!save.isEmpty() || !address.startsWith(QLatin1String("blob:")))
            menu->addAction(saveAs, this, [this, url] {
                if (auto* tab = selectedTab())
                    browser().saveLinkAs(*tab, url);
            });
        if (!save.isEmpty())
            menu->addAction(save, this, [this, url] {
                if (auto* tab = selectedTab())
                    browser().downloadAddress(*tab, url);
            });
        if (link)
            menu->addSeparator();
        // A link as every copied address (#822), and the other one of the two
        // where they differ: with its tracking parameters, or without (#324).
        const QString copied = link ? qt(browser().copiedAddress(url, m_model->isPrivate())) : address;
        if (beforeCopy)
            beforeCopy();
        menu->addAction(copy, this, [copied] { QGuiApplication::clipboard()->setText(copied); });
        if (link) {
            if (copied != address)
                menu->addAction(QStringLiteral("Copy Original Link"), this, [address] { QGuiApplication::clipboard()->setText(address); });
            else if (QString clean = qt(browser().protections().cleanForSharing(url)); clean != address)
                menu->addAction(QStringLiteral("Copy Clean Link"), this, [clean] { QGuiApplication::clipboard()->setText(clean); });
            // As air/OS's: the link, titled with its text.
            const std::string link = url, text = info.linkText;
            if (summit::IsBookmarkableURL(link))
                menu->addAction(QStringLiteral("Bookmark Link"), this, [this, link, text] {
                    showNotice(qt(browser().bookmarkLink(link, text)));
                    updateToolbar();
                });
            if (!m_model->isPrivate() && summit::IsReadingListURL(link))
                menu->addAction(QStringLiteral("Add Link to Reading List"), this, [this, link, text] {
                    if (auto* tab = selectedTab())
                        if (auto message = browser().pages().addLinkToReadingList(*tab, link, text); !message.empty())
                            showNotice(qt(message));
                });
            if (!info.tab->unrecorded())
                addSendToDevice(*menu->addMenu(QStringLiteral("Send to Device")), link, text);
        }
        menu->addSeparator();
    };
    // The engine's items this menu has no match for: a misspelt word's, which
    // come first as in other browsers, and Inspect Element at the end. The
    // items themselves are kept: the engine empties its menu (and lets go of
    // its items) once the signal has been handled (WebKitWebView.cpp).
    auto engineItems = [&](WebKitContextMenuAction wanted, const QString& label, int most) {
        for (guint i = 0; info.menu && most && i < webkit_context_menu_get_n_items(info.menu); ++i) {
            auto* item = webkit_context_menu_get_item_at_position(info.menu, i);
            if (webkit_context_menu_item_get_stock_action(item) != wanted)
                continue;
            // A guess is its word (the item's title).
            const char* title = webkit_context_menu_item_get_title(item);
            g_object_ref(item);
            connect(menu, &QObject::destroyed, [item] { g_object_unref(item); });
            menu->addAction(!label.isEmpty() ? label
                    : title && *title ? QString::fromUtf8(title).replace(QLatin1Char('&'), QStringLiteral("&&")) : QStringLiteral("Spelling Suggestion"),
                this, [item] {
                    if (GAction* gaction = webkit_context_menu_item_get_gaction(item))
                        g_action_activate(gaction, webkit_context_menu_item_get_gaction_target(item));
                });
            --most;
        }
    };
    engineItems(WEBKIT_CONTEXT_MENU_ACTION_SPELLING_GUESS, QString(), 5);
    menu->addSeparator();
    engineItems(WEBKIT_CONTEXT_MENU_ACTION_IGNORE_SPELLING, QStringLiteral("Ignore Spelling"), 1);
    engineItems(WEBKIT_CONTEXT_MENU_ACTION_LEARN_SPELLING, QStringLiteral("Add to Dictionary"), 1);
    menu->addSeparator();
    if (!info.linkUrl.empty())
        addUrlActions(info.linkUrl, QStringLiteral("Open Link in New Tab"), QStringLiteral("Download Linked File"), QStringLiteral("Copy Link"),
            QStringLiteral("Save Linked File As…"));
    if (!info.imageUrl.empty()) {
        // The picture itself, as the page has it: nothing is loaded again (#954).
        beforeCopy = [&] { engineItems(WEBKIT_CONTEXT_MENU_ACTION_COPY_IMAGE_TO_CLIPBOARD, QStringLiteral("Copy Image"), 1); };
        addUrlActions(info.imageUrl, QStringLiteral("Open Image in New Tab"), QStringLiteral("Download Image"), QStringLiteral("Copy Image Address"),
            QStringLiteral("Save Image As…"));
        beforeCopy = nullptr;
    }
    if (!info.mediaUrl.empty())
        addUrlActions(info.mediaUrl, QStringLiteral("Open Media in New Tab"), QString(), QStringLiteral("Copy Media Address"),
            QStringLiteral("Save Media As…"));
    // The video under the pointer (players cover theirs), as air/OS's.
    if (info.tab && browser().pictureInPicture().showing(*info.tab)) {
        menu->addSeparator();
        menu->addAction(QStringLiteral("Exit Picture in Picture"), this, [] { browser().pictureInPicture().stop(); });
    } else if (!info.pictureInPictureToken.empty()) {
        menu->addSeparator();
        const std::string token = info.pictureInPictureToken;
        menu->addAction(QStringLiteral("Picture in Picture"), this, [this, token] {
            if (auto* tab = selectedTab())
                browser().pictureInPicture().start(*tab, token);
        });
    }
    auto editing = [view](const char* command) { return [view, command] { webkit_web_view_execute_editing_command(view, command); }; };
    bool hasCopy = false;
    if (info.menu) {
        for (guint i = 0; i < webkit_context_menu_get_n_items(info.menu); ++i) {
            if (webkit_context_menu_item_get_stock_action(webkit_context_menu_get_item_at_position(info.menu, i)) == WEBKIT_CONTEXT_MENU_ACTION_COPY)
                hasCopy = true;
        }
    }
    if (info.editable) {
        menu->addAction(QIcon::fromTheme(QStringLiteral("edit-undo")), QStringLiteral("Undo"), this, editing(WEBKIT_EDITING_COMMAND_UNDO));
        menu->addAction(QIcon::fromTheme(QStringLiteral("edit-redo")), QStringLiteral("Redo"), this, editing(WEBKIT_EDITING_COMMAND_REDO));
        menu->addSeparator();
        menu->addAction(QIcon::fromTheme(QStringLiteral("edit-cut")), QStringLiteral("Cut"), this, editing(WEBKIT_EDITING_COMMAND_CUT));
        menu->addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), QStringLiteral("Copy"), this, editing(WEBKIT_EDITING_COMMAND_COPY));
        menu->addAction(QIcon::fromTheme(QStringLiteral("edit-paste")), QStringLiteral("Paste"), this, editing(WEBKIT_EDITING_COMMAND_PASTE));
        // As air/OS's (#638): typed into the field, where a page cancels pasting.
        menu->addAction(QStringLiteral("Force Paste"), this, [this] { forcePaste(); });
        menu->addAction(QStringLiteral("Select All"), this, editing(WEBKIT_EDITING_COMMAND_SELECT_ALL));
        menu->addSeparator();
    } else if (hasCopy) {
        menu->addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), QStringLiteral("Copy"), this, editing(WEBKIT_EDITING_COMMAND_COPY));
        menu->addSeparator();
    }
    if (!info.selectedText.empty()) {
        // After Copy, as GNOME's and air/OS's: the selection in the search engine, in a new tab.
        const std::string text = info.selectedText;
        menu->addAction(QIcon::fromTheme(QStringLiteral("edit-find")), QStringLiteral("Search for “%1”").arg(QString::fromStdString(text).left(30)), this,
            [this, text] {
                if (auto* tab = selectedTab())
                    browser().searchFor(*tab, text);
            });
        // On this computer, in the Translate window (#334), as air/OS's.
        menu->addAction(QStringLiteral("Translate Selection"), this, [this, text] { showTranslateText(QString::fromStdString(text)); });
        menu->addAction(QStringLiteral("Speak"), this, [this] {
            if (auto* tab = selectedTab())
                browser().speak(*tab, true);
        });
        // A link that opens the page at this passage (#644).
        if (info.tab && (info.tab->url().starts_with("https://") || info.tab->url().starts_with("http://")))
            menu->addAction(QStringLiteral("Copy Link with Highlight"), this, [this] { copyLinkWithHighlight(); });
        menu->addSeparator();
    }
    if (info.linkUrl.empty() && info.imageUrl.empty() && info.mediaUrl.empty() && !info.editable) {
        menu->addAction(m_back);
        menu->addAction(m_forward);
        if (info.tab->loading())
            menu->addAction(QIcon::fromTheme(QStringLiteral("process-stop")), QStringLiteral("Stop"), this, [this] {
                if (auto* tab = selectedTab())
                    browser().stop(*tab);
            });
        else
            menu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), QStringLiteral("Reload"), this, [this] {
                if (auto* tab = selectedTab())
                    browser().reload(*tab);
            });
        // Off the record (#345), as air/OS's page menu.
        if (info.tab->offTheRecord())
            menu->addAction(QStringLiteral("End Off-the-Record Visit"), this, [this] {
                if (auto* tab = selectedTab())
                    browser().endOffTheRecord(*tab);
            });
        else if (browser().canGoOffTheRecord(*info.tab))
            menu->addAction(QStringLiteral("Reload Off the Record"), this, [this] {
                if (auto* tab = selectedTab())
                    browser().reloadOffTheRecord(*tab);
            });
        menu->addSeparator();
        // The page itself, as air/OS's menu.
        const std::string url = info.tab->url();
        if (summit::IsBookmarkableURL(url))
            menu->addAction(browser().isBookmarked(url) ? QStringLiteral("Remove Bookmark") : QStringLiteral("Bookmark This Page"), m_bookmark, &QAction::trigger);
        if (!m_model->isPrivate() && summit::IsReadingListURL(url))
            menu->addAction(QStringLiteral("Add to Reading List"), m_addReadingList, &QAction::trigger);
        // Since Last Visit: the next visit shows what changed since now.
        if (browser().sinceLastVisit().canTrack(*info.tab)) {
            const bool tracked = browser().sinceLastVisit().tracked(*info.tab);
            menu->addAction(tracked ? QStringLiteral("Stop Tracking Changes") : QStringLiteral("Track Changes"), this, [this, tracked] {
                if (auto* tab = selectedTab()) {
                    if (tracked)
                        browser().sinceLastVisit().untrack(*tab);
                    else
                        browser().sinceLastVisit().track(*tab);
                }
            });
        }
        if (browser().pageWatches().canWatch(*info.tab) || browser().pageWatches().watched(*info.tab))
            menu->addAction(QStringLiteral("Notify Me When This Page Changes…"), this, [this] { m_model->runWindowCommand("watch-page"); });
        const std::string copied = browser().copiedAddress(url, m_model->isPrivate());
        if (!url.empty())
            menu->addAction(QStringLiteral("Copy Page Address"), this, [address = qt(copied)] { QGuiApplication::clipboard()->setText(address); });
        if (copied != url)
            menu->addAction(QStringLiteral("Copy Original Address"), this, [address = qt(url)] { QGuiApplication::clipboard()->setText(address); });
        else if (const auto clean = browser().protections().cleanForSharing(url); clean != url)
            menu->addAction(QStringLiteral("Copy Clean Link"), this, [clean = qt(clean)] {
                QGuiApplication::clipboard()->setText(clean);
            });
        menu->addAction(QStringLiteral("Select All"), this, editing(WEBKIT_EDITING_COMMAND_SELECT_ALL));
        menu->addSeparator();
        menu->addAction(QIcon::fromTheme(QStringLiteral("document-save-as")), QStringLiteral("Save Page As…"), this, [this] { browser().savePageIn(*m_model); });
        menu->addAction(QIcon::fromTheme(QStringLiteral("document-print")), QStringLiteral("Print…"), this, [this] {
            if (auto* tab = selectedTab())
                browser().printTab(*tab, 0);
        });
        menu->addAction(m_viewSource);
        menu->addSeparator();
    }
    // Block Element… (#320): web pages.
    if (!info.editable && (info.tab->url().rfind("https://", 0) == 0 || info.tab->url().rfind("http://", 0) == 0)) {
        const uint64_t tabId = info.tab->id();
        const double x = info.x, y = info.y;
        menu->addAction(QStringLiteral("Block Element…"), this, [this, tabId, x, y] {
            if (auto* tab = selectedTab(); tab && tab->id() == tabId)
                browser().elementPicker().start(*tab, x, y);
        });
        menu->addSeparator();
    }
    engineItems(WEBKIT_CONTEXT_MENU_ACTION_INSPECT_ELEMENT, QStringLiteral("Inspect Element"), 1);
    if (!info.extensionMenus.empty()) {
        menu->addSeparator();
        addExtensionMenus(menu, info.extensionMenus);
    }
    // menus.onHidden, after the item chosen (if any) was performed.
    connect(menu, &QMenu::aboutToHide, this, [] {
        QTimer::singleShot(0, [] { browser().extensions().contextMenuClosed(); });
    });
    menu->popup(page->mapToGlobal(page->lastPointer().toPoint()));
    return true;
}

bool BrowserWindow::showColorChooser(Tab&, WebKitColorChooserRequest* request)
{
    WebKitColor initial;
    webkit_color_chooser_request_get_color(request, &initial);
    auto* dialog = new QColorDialog(QColor::fromRgbF(initial.red, initial.green, initial.blue), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    g_object_ref(request);
    connect(dialog, &QColorDialog::finished, this, [dialog, request](int result) {
        if (result == QDialog::Accepted) {
            QColor color = dialog->selectedColor();
            WebKitColor chosen { color.redF(), color.greenF(), color.blueF(), 1 };
            webkit_color_chooser_request_set_color(request, &chosen);
            webkit_color_chooser_request_finish(request);
        } else
            webkit_color_chooser_request_cancel(request);
        g_object_unref(request);
    });
    dialog->open();
    return true;
}

void BrowserWindow::authenticate(Tab& tab, WebKitAuthenticationRequest* request)
{
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const auto asked = Browser::signInRequest(request);
    dialog->setWindowTitle(QStringLiteral("Sign In"));
    auto* form = new QFormLayout(dialog);
    // Plain text: the realm is the server's.
    auto addText = [&](const std::string& text, bool bold) {
        auto* label = new QLabel(dialog);
        label->setTextFormat(Qt::PlainText);
        label->setText(qt(text));
        label->setWordWrap(true);
        label->setMinimumWidth(380);
        if (bold) {
            auto font = label->font();
            font.setBold(true);
            label->setFont(font);
        }
        form->addRow(label);
    };
    addText(summit::httpsignin::Heading(asked), true);
    for (const auto& line : summit::httpsignin::Lines(asked))
        addText(line, false);
    auto* user = new QLineEdit(dialog);
    auto* password = new QLineEdit(dialog);
    password->setEchoMode(QLineEdit::Password);
    if (auto* proposed = webkit_authentication_request_get_proposed_credential(request)) {
        if (const char* name = webkit_credential_get_username(proposed))
            user->setText(QString::fromUtf8(name));
        webkit_credential_free(proposed);
    }
    form->addRow(QStringLiteral("User name:"), user);
    form->addRow(QStringLiteral("Password:"), password);
    // Sign-ins kept in the desktop's keyring (#487), never from private windows,
    // but for the proxy that Preferences give them (#952).
    const char* realm = webkit_authentication_request_get_realm(request);
    summit::desktop::HttpSignIn signIn { webkit_authentication_request_get_host(request), webkit_authentication_request_get_port(request),
        realm ? realm : "" };
    QCheckBox* remember = nullptr;
    auto saved = std::make_shared<bool>(false);
    if ((!tab.isPrivate() || (asked.proxy && browser().profile().OwnPrivateProxy())) && summit::desktop::SecretsAvailable()) {
        remember = new QCheckBox(QStringLiteral("Remember in the keyring"), dialog);
        form->addRow(remember);
        summit::desktop::LookUpSignIn(signIn, [dialog = QPointer<QDialog>(dialog), user, password, remember, saved, failed = asked.failed](const std::string& name,
                                                  const std::string& secret) {
            if (!dialog || name.empty() || !password->text().isEmpty())
                return;
            user->setText(QString::fromStdString(name));
            user->selectAll(); // Another name is typed over it.
            // Not a password that was just refused.
            if (!failed)
                password->setText(QString::fromStdString(secret));
            remember->setChecked(true);
            *saved = true;
        });
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Sign In"));
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    g_object_ref(request);
    dialog->setProperty("summitRequest", QVariant::fromValue(static_cast<void*>(request)));
    connect(dialog, &QDialog::finished, this, [dialog, request, user, password, remember, saved, signIn](int result) {
        // Hidden: the answer goes nowhere now.
        if (dialog->property("summitHidden").toBool())
            ;
        else if (result == QDialog::Accepted) {
            if (remember && remember->isChecked())
                summit::desktop::SaveSignInWhenAccepted(request, signIn, user->text().toStdString(), password->text().toStdString());
            else if (remember && *saved)
                summit::desktop::SaveSignIn(signIn, { }, { });
            Browser::shared().signIn(request, user->text().toStdString(), password->text().toStdString());
        } else
            Browser::shared().cancelSignIn(request);
        g_object_unref(request);
    });
    // A click or key meant for the page answers nothing.
    buttons->setEnabled(false);
    QTimer::singleShot(summit::desktop::kPromptSettles, buttons, [buttons] { buttons->setEnabled(true); });
    dialog->open();
}

void BrowserWindow::signInHidden(WebKitAuthenticationRequest* request)
{
    for (auto* dialog : findChildren<QDialog*>(Qt::FindDirectChildrenOnly)) {
        if (dialog->property("summitRequest").value<void*>() != request)
            continue;
        dialog->setProperty("summitHidden", true);
        dialog->reject();
    }
}

namespace {
// A folder's contents into a menu: Open All in Tabs, then bookmarks and
// folders (submenus), at most 300 items, as air/OS's AddBookmarkItems.
void FillBookmarkFolder(QMenu* menu, const summit::BookmarkNode& folder, BrowserWindow* window,
    const std::function<void(const std::string&)>& open, const std::function<void(int64_t)>& openAll, size_t& budget)
{
    // Not for a smart folder's result folders (made for the menu, with no id).
    if (const int64_t id = folder.id) {
        menu->addAction(QStringLiteral("Open All in Tabs"), window, [openAll, id] { openAll(id); });
        menu->addSeparator();
    }
    for (const auto& child : folder.children) {
        if (!budget)
            break;
        --budget;
        if (child.separator)
            menu->addSeparator();
        else if (child.folder) {
            auto* sub = menu->addMenu(QIcon::fromTheme(QStringLiteral("folder")),
                QString::fromStdString(child.title.empty() ? "Untitled Folder" : child.title));
            FillBookmarkFolder(sub, child, window, open, openAll, budget);
        } else if (child.url.empty()) {
            // A smart folder's note (no results, an error): not a link.
            menu->addAction(QString::fromStdString(child.title).left(60))->setEnabled(false);
        } else {
            const std::string url = child.url;
            menu->addAction(QString::fromStdString(child.title.empty() ? summit::ShortAddress(url) : child.title).left(60), window,
                [open, url] { open(url); });
        }
    }
}
// A bookmark folder's menu as it is now, made again each time it opens:
// smart folders hold their live results (Pages::menuFolder).
void FillBookmarkMenuLive(QMenu* menu, int64_t id, BrowserWindow* window,
    const std::function<void(const std::string&)>& open, const std::function<void(int64_t)>& openAll)
{
    auto fill = [menu, id, window, open, openAll] {
        menu->clear();
        const auto& profile = browser().profile();
        const auto* node = profile.bookmarks.Find(id);
        if (!node)
            return;
        size_t budget = 300;
        FillBookmarkFolder(menu, summit::desktop::Pages::menuFolder(*node, profile.bookmarks, profile.history), window, open, openAll, budget);
    };
    fill();
    QObject::connect(menu, &QMenu::aboutToShow, window, fill);
}
} // namespace

void BrowserWindow::siteIconChanged(const std::string& url, const summit::desktop::Icon& icon)
{
    const auto pixmap = iconFor(icon);
    auto [first, last] = m_bookmarkIcons.equal_range(url);
    for (; first != last; ++first)
        first->second->setIcon(pixmap);
    auto [row, end] = m_sidebarBookmarkIcons.equal_range(url);
    for (; row != end; ++row)
        row->second->setIcon(pixmap);
    pinIconChanged(url);
}

void BrowserWindow::updateBookmarksBar()
{
    if (!m_bookmarksBar)
        return;
    if (m_bookmarksBarToggle)
        m_bookmarksBarToggle->setChecked(browser().bookmarksBarShown());
    fillSidebarBookmarks();
    const bool shown = bookmarksBarWanted();
    m_bookmarksBar->setVisible(shown && !browser().profile().bookmarks.Bar().children.empty()
        && m_model->chromeShown().top && !m_fullscreenPage);
    m_bookmarkIcons.clear();
    // clear() detaches actions. The toolbar still owns the old actions
    // (including their icons) and the folders' menus until we delete them.
    for (auto* action : m_bookmarksBar->actions()) {
        if (auto* menu = action->menu(); menu && menu->parent() == m_bookmarksBar)
            menu->deleteLater();
        else if (action->parent() == m_bookmarksBar)
            action->deleteLater();
    }
    m_bookmarksBar->clear();
    if (!shown)
        return;
    const auto& bar = browser().profile().bookmarks.Bar();
    auto open = [this](const std::string& url) { m_model->go(url); };
    auto openAll = [this](int64_t id) { browser().openFolderInTabs(*m_model, id); };
    for (const auto& item : bar.children) {
        if (item.separator) {
            // Its menu: Delete Separator.
            auto* separator = m_bookmarksBar->addSeparator();
            separator->setData(QVariant::fromValue<qlonglong>(item.id));
            if (auto* widget = m_bookmarksBar->widgetForAction(separator)) {
                widget->setProperty("summitBookmarkId", QVariant::fromValue<qlonglong>(item.id));
                widget->installEventFilter(this);
            }
            continue;
        }
        const QString title = QString::fromStdString(item.title.empty() ? (item.folder ? "Untitled Folder" : summit::ShortAddress(item.url)) : item.title);
        const QString shortTitle = title.length() > 24 ? title.left(23) + QChar(0x2026) : title;
        if (item.folder || summit::IsBookmarkQueryURL(item.url)) {
            // A folder, or a smart folder (its live results).
            auto* menu = new QMenu(m_bookmarksBar);
            FillBookmarkMenuLive(menu, item.id, this, open, openAll);
            auto* action = menu->menuAction();
            action->setText(shortTitle);
            action->setIcon(QIcon::fromTheme(item.folder ? QStringLiteral("folder") : QStringLiteral("folder-saved-search")));
            action->setData(QVariant::fromValue<qlonglong>(item.id));
            m_bookmarksBar->addAction(action);
            if (auto* button = qobject_cast<QToolButton*>(m_bookmarksBar->widgetForAction(action))) {
                button->setPopupMode(QToolButton::InstantPopup);
                button->setAcceptDrops(false);
            }
        } else {
            const std::string url = item.url;
            auto* action = m_bookmarksBar->addAction(shortTitle, this, [open, url] { open(url); });
            action->setToolTip(title + QStringLiteral("\n") + QString::fromStdString(url));
            action->setData(QVariant::fromValue<qlonglong>(item.id));
            // Its site's icon, as air/OS's bar shows.
            m_bookmarkIcons.emplace(url, action);
            auto icon = browser().siteIcon(url);
            action->setIcon(icon ? iconFor(*icon) : QIcon::fromTheme(QStringLiteral("text-html")));
            // A middle click: a new tab; dragged: elsewhere on the bar or into a folder.
            if (auto* button = m_bookmarksBar->widgetForAction(action)) {
                button->setProperty("summitBookmarkURL", QString::fromStdString(url));
                button->setProperty("summitBookmarkId", QVariant::fromValue<qlonglong>(item.id));
                button->installEventFilter(this);
            }
        }
    }
    if (!m_model->isPrivate())
        browser().loadSiteIcons();
}

void BrowserWindow::printTab(Tab& tab, uint64_t frame, double width, double height)
{
    // As air/OS's Print…: Qt's print dialog (printer, paper, copies, pages),
    // then the engine's PDF of the page on that paper, given to CUPS (lp) or
    // written where "Print to File" says.
    auto quiet = PrivateDialogs::For(tab.unrecorded()); // (Print to File)
    auto printer = std::make_shared<QPrinter>(QPrinter::HighResolution);
    if (width && height) {
        printer->setPageSize(QPageSize(QSizeF(std::min(width, height), std::max(width, height)), QPageSize::Point));
        printer->setPageOrientation(width > height ? QPageLayout::Landscape : QPageLayout::Portrait);
    }
    printer->setDocName(QString::fromStdString(tab.title()));
    QPrintDialog dialog(printer.get(), this);
    dialog.setWindowTitle(QStringLiteral("Print"));
    dialog.setOptions(QAbstractPrintDialog::PrintToFile | QAbstractPrintDialog::PrintPageRange | QAbstractPrintDialog::PrintCollateCopies
        | QAbstractPrintDialog::PrintShowPageSize);
    const bool accepted = dialog.exec() == QDialog::Accepted;
    quiet.reset();
    if (!accepted)
        return;
    const QPageLayout layout = printer->pageLayout();
    const QRectF full = layout.fullRectPoints();
    const QMarginsF margins = layout.margins(QPageLayout::Point);
    summit::desktop::Browser::Paper paper;
    paper.width = full.width();
    paper.height = full.height();
    paper.top = margins.top();
    paper.right = margins.right();
    paper.bottom = margins.bottom();
    paper.left = margins.left();
    QPointer<BrowserWindow> self(this);
    browser().printToPDF(tab, frame, paper, false, [self, printer](std::string pdf, unsigned) {
        if (!self)
            return;
        if (pdf.empty()) {
            self->showNotice(QStringLiteral("The page could not be printed."));
            return;
        }
        if (printer->outputFormat() == QPrinter::PdfFormat && !printer->outputFileName().isEmpty()) {
            QFile file(printer->outputFileName());
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(pdf.data(), static_cast<qint64>(pdf.size())) != static_cast<qint64>(pdf.size()))
                self->showNotice(QStringLiteral("Could not write %1.").arg(printer->outputFileName()));
            return;
        }
        auto* temporary = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/summit-print-XXXXXX.pdf"));
        if (!temporary->open() || temporary->write(pdf.data(), static_cast<qint64>(pdf.size())) != static_cast<qint64>(pdf.size())) {
            delete temporary;
            self->showNotice(QStringLiteral("The page could not be printed: no room for it."));
            return;
        }
        temporary->flush();
        QStringList arguments { QStringLiteral("-d"), printer->printerName(), QStringLiteral("-t"), printer->docName(),
            QStringLiteral("-n"), QString::number(std::max(1, printer->copyCount())) };
        if (printer->printRange() == QPrinter::PageRange && printer->fromPage() > 0)
            arguments << QStringLiteral("-o") << QStringLiteral("page-ranges=%1-%2").arg(printer->fromPage()).arg(std::max(printer->fromPage(), printer->toPage()));
        if (printer->collateCopies())
            arguments << QStringLiteral("-o") << QStringLiteral("collate=true");
        arguments << temporary->fileName();
        auto* lp = new QProcess(self);
        temporary->setParent(lp);
        QObject::connect(lp, &QProcess::finished, lp, [self, lp](int code, QProcess::ExitStatus status) {
            if ((status != QProcess::NormalExit || code) && self)
                self->showNotice(QStringLiteral("Printing failed: %1").arg(QString::fromLocal8Bit(lp->readAllStandardError()).trimmed()));
            lp->deleteLater();
        });
        QObject::connect(lp, &QProcess::errorOccurred, lp, [self, lp](QProcess::ProcessError) {
            if (self)
                self->showNotice(QStringLiteral("Printing needs CUPS' lp command."));
            lp->deleteLater();
        });
        lp->start(QStringLiteral("lp"), arguments);
    });
}

void BrowserWindow::addToFolder()
{
    // As air/OS's star menu's Add to Folder…: the editor of a new bookmark
    // of the page, its folder to choose.
    auto* tab = selectedTab();
    if (!tab)
        return;
    if (const int64_t id = browser().bookmarkOf(*tab)) {
        editBookmark(id);
        return;
    }
    browser().toggleBookmark(*tab);
    updateToolbar();
    editBookmark(browser().bookmarkOf(*tab), true);
}

void BrowserWindow::editBookmark(int64_t id, bool added)
{
    // As air/OS's BookmarkEditor: name, address, folder, tags, keywords, description.
    summit::desktop::Browser::BookmarkFields fields;
    if (!id || !browser().bookmarkFields(id, fields)) {
        showNotice(QStringLiteral("This page is not bookmarked."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(added ? QStringLiteral("Add Bookmark") : fields.isFolder ? QStringLiteral("Edit Folder") : QStringLiteral("Edit Bookmark"));
    auto* form = new QFormLayout(&dialog);
    auto* name = new QLineEdit(qt(fields.title), &dialog);
    name->setMinimumWidth(360);
    form->addRow(QStringLiteral("Name:"), name);
    QLineEdit* address = nullptr;
    if (!fields.isFolder) {
        address = new QLineEdit(qt(fields.url), &dialog);
        form->addRow(QStringLiteral("Address:"), address);
    }
    auto* folder = new QComboBox(&dialog);
    for (const auto& choice : fields.folders) {
        folder->addItem(QString(static_cast<int>(choice.depth) * 4, QLatin1Char(' ')) + qt(choice.title), QVariant::fromValue<qlonglong>(choice.id));
        if (choice.id == fields.folder)
            folder->setCurrentIndex(folder->count() - 1);
    }
    form->addRow(QStringLiteral("Folder:"), folder);
    auto* tags = new QLineEdit(qt(fields.tags), &dialog);
    tags->setToolTip(QStringLiteral("Separate tags with commas. Quote a tag that contains a comma."));
    form->addRow(QStringLiteral("Tags:"), tags);
    QLineEdit* keywords = nullptr;
    if (!fields.isFolder) {
        keywords = new QLineEdit(qt(fields.keywords), &dialog);
        keywords->setToolTip(QStringLiteral("Shortcuts to type in the address bar, separated by commas."));
        form->addRow(QStringLiteral("Keywords:"), keywords);
    }
    auto* description = new QPlainTextEdit(qt(fields.description), &dialog);
    description->setFixedHeight(80);
    form->addRow(QStringLiteral("Description:"), description);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        if (added) {
            browser().deleteBookmark(fields.id);
            updateToolbar();
        }
        return;
    }
    fields.title = name->text().toStdString();
    if (address)
        fields.url = address->text().toStdString();
    fields.folder = folder->currentData().toLongLong();
    fields.tags = tags->text().toStdString();
    if (keywords)
        fields.keywords = keywords->text().toStdString();
    fields.description = description->toPlainText().toStdString();
    if (auto message = browser().editBookmark(fields); !message.empty())
        showNotice(qt(message));
}

void BrowserWindow::tabGroupsChanged()
{
    for (auto& tab : m_model->tabs())
        updateTab(*tab);
    updateSidebarRows();
    updatePinFolders();
    m_tabBar->update();
}

void BrowserWindow::nameGroup(int64_t id)
{
    const auto* group = m_model->group(id);
    if (!group)
        return;
    bool ok = false;
    const QString title = QInputDialog::getText(this, QStringLiteral("Name Group"), QStringLiteral("Group name:"), QLineEdit::Normal,
        // A new group's, from what its tabs share (#723).
        qt(group->title.empty() ? m_model->suggestedGroupName(id) : group->title), &ok);
    if (ok)
        m_model->updateGroup(id, title.toStdString(), std::nullopt, std::nullopt);
}

bool BrowserWindow::showShareMenu(std::shared_ptr<summit::desktop::ShareRequest> share)
{
    // As air/OS's share menu, at the pointer.
    auto* tab = selectedTab();
    if (!tab || tab->id() != share->tab)
        return false;
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto copy = [share](const std::string& text) {
        QGuiApplication::clipboard()->setText(QString::fromStdString(text));
        browser().answerShare(*share, true);
    };
    if (!share->url.empty())
        menu->addAction(QStringLiteral("Copy Link"), this, [copy, share] { copy(share->url); });
    if (!share->text.empty())
        menu->addAction(QStringLiteral("Copy Text"), this, [copy, share] { copy(share->text); });
    if (!share->url.empty() || !share->text.empty())
        menu->addAction(QStringLiteral("E-mail…"), this, [share] { browser().shareChosen(share, "email"); });
    if (const size_t files = share->files.size()) {
        menu->addAction(files == 1 ? QStringLiteral("Save File to Downloads") : QStringLiteral("Save %1 Files to Downloads").arg(files), this,
            [share] { browser().shareChosen(share, "files"); });
    }
    if (menu->isEmpty()) {
        delete menu;
        return false;
    }
    // Gone without a choice: the page's promise fails (after a choice's
    // action, which Qt triggers once the menu has hidden).
    connect(menu, &QMenu::aboutToHide, this, [share] {
        QTimer::singleShot(0, [share] { browser().answerShare(*share, false); });
    });
    menu->popup(QCursor::pos());
    return true;
}

// ---------------------------------------------------------------- Responsive Design Mode

void BrowserWindow::responsiveChanged(Tab& tab)
{
    using namespace summit::desktop;
    auto* box = container(tab);
    if (!box)
        return;
    const auto& state = tab.responsive();
    auto* bar = box->findChild<QWidget*>(QStringLiteral("responsiveBar"), Qt::FindDirectChildrenOnly);
    if (!bar && state.active) {
        bar = new QWidget(box);
        bar->setObjectName(QStringLiteral("responsiveBar"));
        bar->setAutoFillBackground(true);
        bar->setBackgroundRole(QPalette::Window);
        auto* row = new QHBoxLayout(bar);
        row->setContentsMargins(6, 3, 6, 3);
        auto* title = new QLabel(QStringLiteral("<b>Responsive Design Mode</b>"), bar);
        auto* devices = new QComboBox(bar);
        devices->setObjectName(QStringLiteral("devices"));
        devices->setToolTip(QStringLiteral("Device"));
        for (const auto& device : ResponsiveDevices())
            devices->addItem(QStringLiteral("%1  %2×%3").arg(QString::fromUtf8(device.name)).arg(device.width).arg(device.height));
        devices->addItem(QStringLiteral("Custom"));
        auto* width = new QSpinBox(bar);
        auto* height = new QSpinBox(bar);
        width->setObjectName(QStringLiteral("width"));
        height->setObjectName(QStringLiteral("height"));
        for (auto* spin : { width, height })
            spin->setRange(kResponsiveMinimum, kResponsiveMaximum);
        width->setToolTip(QStringLiteral("Width (CSS pixels)"));
        height->setToolTip(QStringLiteral("Height (CSS pixels)"));
        auto* rotate = new QToolButton(bar);
        rotate->setIcon(QIcon::fromTheme(QStringLiteral("object-rotate-right")));
        rotate->setText(QStringLiteral("Rotate"));
        rotate->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        rotate->setToolTip(QStringLiteral("Rotate the device"));
        auto* agents = new QComboBox(bar);
        agents->setObjectName(QStringLiteral("agents"));
        agents->setToolTip(QStringLiteral("User agent"));
        for (const auto& agent : ResponsiveAgents())
            agents->addItem(QString::fromUtf8(agent.name), QString::fromUtf8(agent.id));
        auto* scale = new QLabel(bar);
        scale->setObjectName(QStringLiteral("scale"));
        auto* exit = new QPushButton(QStringLiteral("Exit"), bar);
        exit->setToolTip(QStringLiteral("Leave Responsive Design Mode"));
        row->addWidget(title);
        row->addWidget(devices);
        row->addWidget(width);
        row->addWidget(new QLabel(QStringLiteral("×"), bar));
        row->addWidget(height);
        row->addWidget(rotate);
        row->addWidget(agents);
        row->addWidget(scale);
        row->addStretch(1);
        row->addWidget(exit);
        static_cast<QVBoxLayout*>(box->layout())->insertWidget(0, bar);

        // Each control changes the tab's state (the tab may be gone).
        const uint64_t id = tab.id();
        auto edit = [this, bar, id](const std::function<void(ResponsiveState&)>& change) {
            if (bar->property("updating").toBool())
                return;
            auto* tab = m_model->find(id);
            if (!tab)
                return;
            auto state = tab->responsive();
            change(state);
            browser().setResponsive(*tab, state);
        };
        connect(devices, &QComboBox::currentIndexChanged, bar, [edit](int index) {
            edit([index](ResponsiveState& state) {
                const auto devices = ResponsiveDevices();
                if (index < 0 || index >= static_cast<int>(devices.size()))
                    return; // Custom: the size stays
                const bool landscape = state.width > state.height;
                state.device = index;
                state.width = landscape ? devices[index].height : devices[index].width;
                state.height = landscape ? devices[index].width : devices[index].height;
            });
        });
        auto sized = [edit, width, height] {
            edit([w = width->value(), h = height->value()](ResponsiveState& state) {
                state.width = w;
                state.height = h;
            });
        };
        connect(width, &QSpinBox::editingFinished, bar, sized);
        connect(height, &QSpinBox::editingFinished, bar, sized);
        connect(width, &QSpinBox::valueChanged, bar, [width, sized] { if (!width->hasFocus()) sized(); });
        connect(height, &QSpinBox::valueChanged, bar, [height, sized] { if (!height->hasFocus()) sized(); });
        connect(rotate, &QToolButton::clicked, bar, [edit] {
            edit([](ResponsiveState& state) { std::swap(state.width, state.height); });
        });
        connect(agents, &QComboBox::currentIndexChanged, bar, [edit, agents](int index) {
            const std::string id = agents->itemData(index).toString().toStdString();
            edit([id](ResponsiveState& state) { state.agent = id; });
        });
        connect(exit, &QPushButton::clicked, bar, [edit] {
            edit([](ResponsiveState& state) { state.active = false; });
        });
    }
    if (bar) {
        bar->setVisible(state.active);
        bar->setProperty("updating", true);
        const auto devices = ResponsiveDevices();
        bar->findChild<QComboBox*>(QStringLiteral("devices"))->setCurrentIndex(state.device >= 0 ? state.device : static_cast<int>(devices.size()));
        bar->findChild<QSpinBox*>(QStringLiteral("width"))->setValue(state.width);
        bar->findChild<QSpinBox*>(QStringLiteral("height"))->setValue(state.height);
        auto* agents = bar->findChild<QComboBox*>(QStringLiteral("agents"));
        agents->setCurrentIndex(std::max(0, agents->findData(QString::fromStdString(state.agent))));
        // The page's device pixel ratio stays the display's (as on air/OS).
        const qreal ratio = devicePixelRatioF();
        bar->findChild<QLabel*>(QStringLiteral("scale"))->setText(ratio > 1 ? QStringLiteral("@%1×").arg(ratio) : QString());
        bar->setProperty("updating", false);
    }
    // The page at the device's size, at most the area's, centred over grey.
    if (auto* page = pageWidget(tab))
        page->setPageSize(state.active ? QSize(state.width, state.height) : QSize());
}

} // namespace summit::kde
