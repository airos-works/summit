// Summit for KDE: spaces (#685), as air/OS's
// (src/ui/BrowserWindowSpaces.cpp); the shared part is
// linux/common/Spaces.cpp. The tab bar has every tab and hides those of the
// other spaces; the sidebar's foot has the spaces' marks. docs/spaces.md.
#include "BrowserWindow.h"

#include <QAbstractButton>
#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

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
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}
QColor Mix(const QColor& a, const QColor& b, double share)
{
    auto part = [share](int from, int to) { return static_cast<int>(from + (to - from) * share + 0.5); };
    return QColor(part(a.red(), b.red()), part(a.green(), b.green()), part(a.blue(), b.blue()));
}
QColor SpaceColor(const summit::Space& space)
{
    return space.color.empty() ? QColor() : QColor(QRgb(summit::desktop::TabGroupRGB(space.color)));
}
QIcon ColorIcon(const QColor& color)
{
    QPixmap pixmap(32, 32);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(QRectF(2, 2, 12, 12));
    return QIcon(pixmap);
}
constexpr int kMark = 30;
}

// The sidebar, tinted with the space's colour.
// A space's mark at the sidebar's foot: its icon or first letter in a ring
// of its colour, filled for the window's space; or the plus.
class SpaceButton final : public QAbstractButton {
public:
    SpaceButton(QWidget* parent, const TabSidebar* sidebar)
        : QAbstractButton(parent)
        , m_sidebar(sidebar)
    {
        setFixedSize(kMark, kMark);
        setFocusPolicy(Qt::TabFocus);
        setAttribute(Qt::WA_Hover);
        m_rest.setSingleShot(true);
        connect(&m_rest, &QTimer::timeout, this, [this] { rested(); });
    }
    QColor color;
    bool plus = false, locked = false;
    // A drag over it (#1360): whether it takes what is dragged, that dropped
    // on it, and resting there.
    std::function<bool(const QMimeData*)> takes;
    std::function<void(const QMimeData*)> dropped;
    std::function<void()> rested;
    std::function<void(const QPoint&)> menu;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor text = palette().color(QPalette::WindowText), base = palette().color(QPalette::Window);
        const QPointF centre(width() / 2.0, height() / 2.0);
        const bool hot = underMouse() || isDown();
        const bool focused = hasFocus() && window()->testAttribute(Qt::WA_KeyboardFocusChange);
        const QColor fill = color.isValid() ? color : Mix(text, base, 0.55);
        const bool active = isChecked();
        const QColor highlight = palette().color(QPalette::Highlight);
        // On a theme a colour mixed with the background is lost.
        const bool themed = m_sidebar->themed();
        QColor ring = text;
        ring.setAlphaF(0.8);
        painter.setPen(Qt::NoPen);
        if (m_lit) {
            painter.setBrush(Mix(base, highlight, 0.45));
            painter.drawEllipse(centre, 14, 14);
        } else if (active || hot || focused) {
            painter.setBrush(plus ? Mix(base, text, 0.12) : Mix(base, fill, active ? 0.35 : 0.18));
            painter.drawEllipse(centre, 13, 13);
        }
        if (plus) {
            painter.setPen(QPen(hot || themed ? text : Mix(text, base, 0.35), 1.5));
            painter.drawLine(centre - QPointF(5, 0), centre + QPointF(5, 0));
            painter.drawLine(centre - QPointF(0, 5), centre + QPointF(0, 5));
        } else {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(active ? fill : themed ? ring : Mix(fill, base, 0.45), active ? 2 : 1.3));
            painter.drawEllipse(centre, 11, 11);
            QFont font = this->font();
            font.setBold(active);
            font.setPixelSize(12);
            painter.setFont(font);
            painter.setPen(active || themed ? text : Mix(text, base, 0.3));
            painter.drawText(rect(), Qt::AlignCenter, painter.fontMetrics().elidedText(this->text(), Qt::ElideRight, 20));
            // A small padlock on its edge.
            if (locked) {
                const QPointF at = centre + QPointF(8.5, 8);
                painter.setPen(Qt::NoPen);
                painter.setBrush(base);
                painter.drawEllipse(at, 6, 6);
                painter.setBrush(text);
                painter.drawRoundedRect(QRectF(at.x() - 3.5, at.y() - 0.8, 7, 4.8), 1, 1);
                painter.setBrush(Qt::NoBrush);
                painter.setPen(QPen(text, 1.2));
                painter.drawArc(QRectF(at.x() - 2, at.y() - 4, 4, 5), 0, 180 * 16);
            }
        }
        if (focused || m_lit) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(highlight, 2));
            painter.drawEllipse(centre, 14, 14);
        }
    }
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        if (menu)
            menu(event->reason() == QContextMenuEvent::Mouse ? event->globalPos() : mapToGlobal(QPoint(width() / 2, 0)));
    }
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        m_rest.start(summit::desktop::Window::kShowSpace);
        drag(event);
    }
    void dragMoveEvent(QDragMoveEvent* event) override { drag(event); }
    void dragLeaveEvent(QDragLeaveEvent*) override { light(false); }
    void dropEvent(QDropEvent* event) override
    {
        drag(event);
        light(false);
        dropped(event->mimeData());
    }

private:
    // Taken also where nothing is moved: a tab then goes back to its place,
    // and is not dropped outside the window, which would give it one.
    void drag(QDropEvent* event)
    {
        event->setDropAction(Qt::MoveAction);
        event->accept();
        const bool lit = takes(event->mimeData());
        if (lit != std::exchange(m_lit, lit))
            update();
    }
    void light(bool lit)
    {
        m_rest.stop();
        m_lit = lit;
        update();
    }
    const TabSidebar* m_sidebar;
    QTimer m_rest;
    bool m_lit = false;
};

void BrowserWindow::installSpaces()
{
    m_spaceFoot = new QWidget(m_tabSidebar);
    auto* column = new QVBoxLayout(m_spaceFoot);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto* line = new QFrame(m_spaceFoot);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    column->addWidget(line);
    m_spaceMarks = new QWidget(m_spaceFoot);
    auto* grid = new QGridLayout(m_spaceMarks);
    grid->setContentsMargins(6, 3, 6, 3);
    grid->setSpacing(2);
    column->addWidget(m_spaceMarks);
    m_tabSidebar->layout()->addWidget(m_spaceFoot);
    // The sideways swipe, wherever in the sidebar it is.
    for (QWidget* part : { static_cast<QWidget*>(m_tabSidebar), m_tabScroll->viewport(), m_sidebarBookmarks->viewport() })
        part->installEventFilter(this);
}

bool BrowserWindow::spaceSwipeEvent(QObject* object, QEvent* event)
{
    if (event->type() != QEvent::Wheel || !m_tabScroll || !m_sidebarBookmarks || !m_model
        || (object != m_tabSidebar && object != m_tabScroll->viewport() && object != m_sidebarBookmarks->viewport() && !isPinTree(object)))
        return false;
    auto* wheel = static_cast<QWheelEvent*>(event);
    if (wheel->phase() == Qt::ScrollBegin || wheel->phase() == Qt::ScrollEnd)
        m_model->swipeSpacesEnded();
    // Fingers in pixels, a wheel in notches (120 units); Qt counts up and
    // left as positive.
    const bool fingers = !wheel->pixelDelta().isNull();
    const QPointF moved = fingers ? QPointF(wheel->pixelDelta()) : QPointF(wheel->angleDelta()) / 120;
    if (moved.isNull())
        return false;
    // Only a scroll with a sideways part is one: the rest scrolls the tabs.
    return m_model->swipeSpaces(-moved.x(), -moved.y(), fingers) && std::abs(moved.x()) > 0;
}

void BrowserWindow::spacesChanged()
{
    if (!m_model || !m_spaceFoot)
        return;
    // The strip's tabs (and the pinned tiles) are those of the space.
    showStripTabs();
    updateSidebarRows();
    updatePinnedTiles();
    if (const auto& space = m_model->activeSpace().id; std::exchange(m_revealedSpace, space) != space)
        revealSelectedTab();
    fillSpacesMenu();
    fillSpaceFoot();
    liveFoldersChanged();
    browser().liveFoldersShown();
}

void BrowserWindow::fillSpaceFoot()
{
    const bool on = m_model->spacesOn();
    m_spaceFoot->setVisible(on);
    m_tabSidebar->setTheme(on ? m_model->activeSpace().space.theme : std::nullopt);
    const QColor tint = on ? SpaceColor(m_model->activeSpace().space) : QColor();
    m_tabSidebar->setTint(tint);
    if (!on)
        return;
    const bool collapsed = browser().profile().verticalTabsCollapsed;
    const std::string active = m_model->activeSpace().id;
    // Only another one is shown: the marks stay, also for a drag over them.
    std::string shape = collapsed ? std::string() : std::to_string(m_tabSidebar->minimumWidth());
    if (!collapsed)
        for (const auto& entry : browser().spaces())
            shape += "\n" + entry.id + "\n" + summit::SpaceMark(entry.space) + "\n" + entry.space.name + "\n" + entry.space.color + (browser().mayShowSpace(entry.id) ? "" : "\nlocked");
    if (std::exchange(m_spaceShape, shape) == shape && !shape.empty()) {
        for (auto* button : m_spaceMarks->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly)) {
            button->setChecked(button->property("summitSpace").toString() == qt("s" + active));
            button->update();
        }
        return;
    }
    // Kept by the keyboard's focus: which mark had it.
    QString focused;
    for (auto* button : m_spaceMarks->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly)) {
        if (button->hasFocus())
            focused = button->property("summitSpace").toString();
        button->hide();
        button->deleteLater();
    }
    auto* grid = static_cast<QGridLayout*>(m_spaceMarks->layout());
    while (auto* item = grid->takeAt(0))
        delete item;
    for (int column = 0; column < grid->columnCount(); ++column)
        grid->setColumnStretch(column, 0);
    const QMargins margins = grid->contentsMargins();
    const int room = m_tabSidebar->minimumWidth() - margins.left() - margins.right();
    const int columns = collapsed ? 1 : std::max(1, (room + grid->spacing()) / (kMark + grid->spacing()));
    int at = 0;
    auto add = [&](SpaceButton* button) {
        grid->addWidget(button, at / columns, at % columns, columns == 1 ? Qt::AlignHCenter : Qt::Alignment());
        button->show();
        ++at;
    };
    for (const auto& entry : browser().spaces()) {
        // Collapsed: the window's space alone, whose click lists them all.
        if (collapsed && entry.id != active)
            continue;
        auto* button = new SpaceButton(m_spaceMarks, m_tabSidebar);
        button->setProperty("summitSpace", qt("s" + entry.id));
        button->setText(qt(summit::SpaceMark(entry.space)));
        button->locked = !browser().mayShowSpace(entry.id);
        const QString name = qt(entry.space.name) + (button->locked ? QStringLiteral(" (locked)") : QString());
        button->setToolTip(name);
        button->setAccessibleName(name);
        button->setCheckable(true);
        button->setChecked(entry.id == active);
        button->color = SpaceColor(entry.space);
        connect(button, &QAbstractButton::clicked, this, [this, button, collapsed, id = entry.id] {
            button->setChecked(id == m_model->activeSpace().id);
            if (collapsed)
                showSpaceList(button->mapToGlobal(QPoint(0, 0)));
            else // Not inside the click: the marks are made again.
                QTimer::singleShot(0, this, [this, id] { m_model->selectSpace(id); });
        });
        button->menu = [this, id = entry.id](const QPoint& where) {
            QTimer::singleShot(0, this, [this, id, where] {
                QMenu menu(this);
                fillSpaceMenu(&menu, id);
                menu.exec(where - QPoint(0, menu.sizeHint().height()));
            });
        };
        if (!collapsed) {
            button->setAcceptDrops(true);
            button->takes = [this, id = entry.id](const QMimeData* data) { return m_model->dropsOnSpace(draggedPin(data), draggedTab(data), id); };
            button->rested = [this, id = entry.id] {
                if (browser().mayShowSpace(id))
                    m_model->selectSpace(id);
            };
            button->dropped = [this, id = entry.id](const QMimeData* data) {
                const auto* tab = draggedTab(data);
                // After the drag: the rows are made again.
                QTimer::singleShot(0, this, [this, id, pin = draggedPin(data), tab = tab ? tab->id() : 0] {
                    if (!m_model)
                        return;
                    if (m_model->dropsOnSpace(pin, m_model->find(tab), id))
                        m_model->dropOnSpace(pin, m_model->find(tab), id);
                    else if (tab)
                        m_model->takeBackTabDrag(tab);
                });
            };
        }
        add(button);
        if (focused == button->property("summitSpace").toString())
            button->setFocus(Qt::OtherFocusReason);
    }
    if (!collapsed) {
        auto* plus = new SpaceButton(m_spaceMarks, m_tabSidebar);
        plus->plus = true;
        plus->setProperty("summitSpace", QStringLiteral("+"));
        plus->setToolTip(QStringLiteral("New Space…"));
        plus->setAccessibleName(QStringLiteral("New Space"));
        connect(plus, &QAbstractButton::clicked, this, [this] { QTimer::singleShot(0, this, [this] { editSpace({}, true); }); });
        add(plus);
        if (focused == QLatin1String("+"))
            plus->setFocus(Qt::OtherFocusReason);
    }
    if (columns > 1)
        grid->setColumnStretch(columns, 1);
}

// Every space, the window's checked; New Space… is the caller's.
void BrowserWindow::addSpaceChoices(QMenu* menu)
{
    auto* group = new QActionGroup(menu);
    const std::string active = m_model->activeSpace().id;
    for (const auto& entry : browser().spaces()) {
        auto* action = new QAction(qt(summit::SpaceMark(entry.space) + "  " + entry.space.name + (browser().mayShowSpace(entry.id) ? "" : " (locked)")).replace(QLatin1Char('&'), QStringLiteral("&&")), menu);
        action->setCheckable(true);
        action->setChecked(entry.id == active);
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, id = entry.id] { m_model->selectSpace(id); });
        menu->addAction(action);
    }
}

void BrowserWindow::askSpace()
{
    const Tab* tab = selectedTab();
    if (!tab || !m_model->spacesOn())
        return;
    QStringList names;
    std::vector<std::string> ids;
    for (const auto& entry : browser().spaces())
        if (entry.id != m_model->spaceOf(*tab).id) {
            names << qt(summit::SpaceMark(entry.space) + "  " + entry.space.name);
            ids.push_back(entry.id);
        }
    if (ids.empty())
        return;
    QInputDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Move Tab to Space"));
    dialog.setLabelText(QStringLiteral("Space:"));
    dialog.setComboBoxItems(names);
    dialog.setOkButtonText(QStringLiteral("Move"));
    const uint64_t id = tab->id();
    if (dialog.exec() != QDialog::Accepted || !m_model)
        return;
    auto* choice = dialog.findChild<QComboBox*>();
    const int at = choice ? choice->currentIndex() : -1;
    if (Tab* moved = m_model->find(id); moved && at >= 0 && size_t(at) < ids.size())
        m_model->moveTabToSpace(*moved, ids[size_t(at)]);
}

void BrowserWindow::showSpaceList(const QPoint& where)
{
    // The collapsed sidebar's one mark: every space, then New Space.
    QMenu menu(this);
    addSpaceChoices(&menu);
    menu.addSeparator();
    connect(menu.addAction(QStringLiteral("New Space…")), &QAction::triggered, this, [this] { editSpace({}, true); });
    auto* current = menu.addMenu(QStringLiteral("Current Space"));
    fillSpaceMenu(current, m_model->activeSpace().id);
    menu.exec(where - QPoint(0, menu.sizeHint().height()));
}

void BrowserWindow::fillSpaceMenu(QMenu* menu, const std::string& id)
{
    const auto& spaces = browser().spaces();
    const auto& entry = summit::ResolveSpace(spaces, id);
    connect(menu->addAction(QStringLiteral("Edit…")), &QAction::triggered, this, [this, id] { editSpace(id, false); });
    auto* colors = menu->addMenu(QStringLiteral("Color"));
    auto* colorGroup = new QActionGroup(colors);
    auto color = [&](const QString& label, const std::string& name) {
        auto* action = colors->addAction(label, this, [id, name] { browser().setSpaceColor(id, name); });
        action->setCheckable(true);
        action->setChecked(entry.space.color == name && !entry.space.theme);
        colorGroup->addAction(action);
        return action;
    };
    for (const auto& each : summit::desktop::kTabGroupColors)
        color(QString::fromUtf8(each.label), each.name)->setIcon(ColorIcon(QColor(QRgb(each.rgb))));
    colors->addSeparator();
    color(QStringLiteral("None"), {});
    connect(menu->addAction(QStringLiteral("Theme…")), &QAction::triggered, this, [this, id] { editSpaceTheme(id); });
    // The container its new tabs open in.
    auto* containers = menu->addMenu(QStringLiteral("Container for New Tabs"));
    auto* containerGroup = new QActionGroup(containers);
    auto container = [&](const QString& label, uint32_t value) {
        auto* action = containers->addAction(QString(label).replace(QLatin1Char('&'), QStringLiteral("&&")), this,
            [id, value] { browser().setSpaceContainer(id, value); });
        action->setCheckable(true);
        action->setChecked((browser().findContainer(entry.container) ? entry.container : 0) == value);
        containerGroup->addAction(action);
    };
    container(QStringLiteral("No Container"), 0);
    for (const auto& each : browser().containers())
        if (!browser().isTemporaryContainer(each.id))
            container(qt(each.name), each.id);
    menu->addSeparator();
    // With the tabs across the top there is no foot with a left and right.
    const bool vertical = browser().profile().verticalTabs;
    auto* earlier = menu->addAction(vertical ? QStringLiteral("Move Space Left") : QStringLiteral("Move Space Earlier"), this,
        [id] { browser().moveSpace(id, -1); });
    auto* later = menu->addAction(vertical ? QStringLiteral("Move Space Right") : QStringLiteral("Move Space Later"), this,
        [id] { browser().moveSpace(id, 1); });
    earlier->setEnabled(spaces.front().id != entry.id);
    later->setEnabled(spaces.back().id != entry.id);
    menu->addSeparator();
    const bool locked = !browser().mayShowSpace(entry.id);
    if (locked)
        menu->addAction(QStringLiteral("Unlock…"), this, [this, id] { m_model->selectSpace(id); });
    else
        menu->addAction(browser().hasLock(entry.id) ? QStringLiteral("Lock") : QStringLiteral("Lock This Space…"), this, [this, id] { browser().lockSpace(*m_model, id); });
    if (browser().hasLock(entry.id))
        menu->addAction(QStringLiteral("Remove the Lock…"), this, [this, id] { browser().removeSpaceLock(*m_model, id); });
    menu->addSeparator();
    // (Of a locked one they would say what is in it.)
    if (!locked) {
    menu->addAction(QStringLiteral("Close Unpinned Tabs"), this, [this, id] { m_model->clearSpace(id); })
        ->setEnabled(!m_model->clearableTabs(id).empty());
    if (m_model->pinsOn())
        menu->addAction(QStringLiteral("Return All Pinned Tabs to Their Pages"), this, [this, id] { m_model->returnPins(id); })
            ->setEnabled(m_model->leftPins(id));
    menu->addAction(QStringLiteral("Copy Links"), this, [this, id] { m_model->copySpaceLinks(id); });
    menu->addSeparator();
    }
    menu->addAction(locked ? QStringLiteral("Delete Space…") : QStringLiteral("Delete Space"), this, [this, id] { browser().deleteSpace(*m_model, id); })->setEnabled(spaces.size() > 1);
}

// View › Spaces: the spaces, Next and Previous Space (whose actions stay,
// for their keys), New Space… and the current space's menu.
void BrowserWindow::fillSpacesMenu()
{
    if (!m_spacesMenu)
        return;
    const bool on = m_model->spacesOn(), several = on && browser().spaces().size() > 1;
    m_nextSpace->setEnabled(several);
    m_previousSpace->setEnabled(several);
    m_spacesMenu->menuAction()->setVisible(on);
}

void BrowserWindow::spacesMenuOpens()
{
    m_spacesMenu->removeAction(m_nextSpace);
    m_spacesMenu->removeAction(m_previousSpace);
    m_spacesMenu->clear();
    qDeleteAll(m_spacesMenu->findChildren<QMenu*>(Qt::FindDirectChildrenOnly));
    qDeleteAll(m_spacesMenu->findChildren<QActionGroup*>(Qt::FindDirectChildrenOnly));
    if (!m_model->spacesOn())
        return;
    addSpaceChoices(m_spacesMenu);
    m_spacesMenu->addSeparator();
    m_spacesMenu->addAction(m_nextSpace);
    m_spacesMenu->addAction(m_previousSpace);
    m_spacesMenu->addSeparator();
    connect(m_spacesMenu->addAction(QStringLiteral("&New Space…")), &QAction::triggered, this, [this] { editSpace({}, true); });
    fillSpaceMenu(m_spacesMenu->addMenu(QStringLiteral("&Current Space")), m_model->activeSpace().id);
}

void BrowserWindow::addTabSpaceMenu(QMenu& menu, const Tab& tab)
{
    // (A pin's menu has it among the pins' items.)
    if (!m_model->spacesOn() || tab.pinned())
        return;
    auto* spaces = menu.addMenu(QStringLiteral("Space"));
    const uint64_t id = tab.id();
    for (const auto& entry : browser().spaces()) {
        if (entry.id == m_model->spaceOf(tab).id)
            continue;
        spaces->addAction(qt(summit::SpaceMark(entry.space) + "  " + entry.space.name).replace(QLatin1Char('&'), QStringLiteral("&&")), this,
            [this, id, space = entry.id] {
                if (auto* tab = m_model->find(id))
                    m_model->moveTabToSpace(*tab, space);
            });
    }
    if (!spaces->isEmpty())
        spaces->addSeparator();
    spaces->addAction(QStringLiteral("New Space…"), this, [this, id] { editSpace({}, true, id); });
}

// The name and icon of a new space (into which a tab may move), or of one
// to rename.
void BrowserWindow::editSpace(const std::string& id, bool fresh, uint64_t moving)
{
    const summit::Space space = fresh ? summit::Space {} : summit::ResolveSpace(browser().spaces(), id).space;
    QDialog dialog(this);
    dialog.setWindowTitle(fresh ? QStringLiteral("New Space") : QStringLiteral("Edit Space"));
    auto* form = new QFormLayout(&dialog);
    auto* name = new QLineEdit(qt(space.name), &dialog);
    name->setMinimumWidth(name->fontMetrics().averageCharWidth() * 32);
    name->setMaxLength(summit::kMaxSpaceName);
    name->selectAll();
    auto* icon = new QLineEdit(qt(space.icon), &dialog);
    icon->setPlaceholderText(QStringLiteral("An emoji or a letter or two"));
    icon->setToolTip(QStringLiteral("Empty: the name's first letter"));
    icon->setMaxLength(summit::kMaxSpaceIcon);
    form->addRow(QStringLiteral("&Name:"), name);
    form->addRow(QStringLiteral("&Icon:"), icon);
    QComboBox* hours = nullptr;
    if (!fresh) {
        hours = new QComboBox(&dialog);
        hours->addItem(QStringLiteral("As in Preferences"), -1);
        static constexpr const char* times[] = { "Never", "8 hours", "12 hours", "1 day", "7 days", "30 days" };
        static_assert(std::size(times) == std::size(summit::kCloseUnusedChoices));
        for (size_t i = 0; i < std::size(times); ++i)
            hours->addItem(QLatin1String(times[i]), summit::kCloseUnusedChoices[i]);
        hours->setCurrentIndex(std::max(0, hours->findData(space.hours)));
        form->addRow(QStringLiteral("Close &tabs not used for:"), hours);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* done = buttons->addButton(fresh ? QStringLiteral("C&reate") : QStringLiteral("&Done"), QDialogButtonBox::AcceptRole);
    done->setDefault(true);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto check = [done, name] { done->setEnabled(!name->text().trimmed().isEmpty()); };
    check();
    connect(name, &QLineEdit::textChanged, &dialog, check);
    if (dialog.exec() != QDialog::Accepted || !m_model)
        return;
    if (!fresh) {
        browser().renameSpace(id, name->text().toStdString(), icon->text().toStdString());
        browser().setSpaceHours(id, hours->currentData().toInt());
    } else if (Tab* tab = moving ? m_model->find(moving) : nullptr; !moving || tab)
        if (!m_model->newSpace(name->text().toStdString(), icon->text().toStdString(), tab))
            showNotice(QStringLiteral("There can be at most %1 spaces.").arg(summit::kMaxSpaces));
}

} // namespace summit::kde
