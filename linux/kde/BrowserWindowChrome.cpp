// Summit for KDE: Compact Mode and Focus Mode (#686), as air/OS's
// (src/ui/BrowserWindowCompact.cpp); the shared part is
// linux/common/WindowChrome.cpp. Revealed bars push the page down, as
// showing the bookmarks bar does. docs/browser-ui.md.
#include "BrowserWindow.h"
#include "WebViewWidget.h"

#include <QAction>
#include <QApplication>
#include <QDragMoveEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QScreen>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVariantAnimation>
#include <QWidgetAction>

#include <cmath>
#include <utility>

using summit::desktop::Browser;

namespace summit::kde {

namespace {
Browser& browser()
{
    return Browser::shared();
}
}

void BrowserWindow::installChrome()
{
    // Focus Mode's thin line along the window's top: the toolbar is up there.
    m_revealStrip = new QWidget(this);
    m_revealStrip->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_revealStrip->setAutoFillBackground(true);
    {
        QPalette palette = m_revealStrip->palette();
        palette.setColor(QPalette::Window, this->palette().color(QPalette::Mid));
        m_revealStrip->setPalette(palette);
    }
    m_revealStrip->hide();
    // Hidden toolbars' actions keep their keys: Qt ignores an action whose
    // widgets are all hidden.
    for (QAction* action : { m_back, m_forward, m_reload, m_bookmark })
        addAction(action);
    // Going on from the address field with Tab: the sidebar shows as well,
    // to be reached by the keyboard.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (m_model && now && now->window() == this && m_model->chromeHides() && testAttribute(Qt::WA_KeyboardFocusChange)
            && now != m_address && focusInChrome())
            m_model->revealChrome(true, true);
    });
    chromeChanged();
}

// Every pointer move in the window, the page's and a drag's included: the
// window's own events, before they go to a widget.
void BrowserWindow::chromePointerEvent(QEvent* event)
{
    if (!m_model || !m_model->chromeTracksPointer())
        return;
    auto moved = [this](const QPointF& at) { m_model->chromePointerMoved(at.x(), at.y(), width(), height()); };
    switch (event->type()) {
    case QEvent::MouseMove:
        // No button is down any more (a drag's release goes to the drag).
        if (static_cast<QMouseEvent*>(event)->buttons() == Qt::NoButton)
            m_chromePressed = false;
        moved(static_cast<QMouseEvent*>(event)->position());
        break;
    // Not Enter: it also comes when a menu closes, with a place the pointer
    // may never have been at.
    case QEvent::DragEnter:
    case QEvent::DragMove:
        moved(static_cast<QDragMoveEvent*>(event)->position());
        break;
    case QEvent::Leave:
    case QEvent::DragLeave:
        m_model->chromePointerLeft();
        break;
    case QEvent::MouseButtonPress: {
        const auto at = static_cast<QMouseEvent*>(event)->position();
        const auto use = chromeExtent();
        const auto shown = m_model->chromeShown();
        m_chromePressed = (shown.top && at.y() <= use.top) || (shown.side && (browser().sidebarOnRight() ? width() - at.x() : at.x()) <= use.side);
        break;
    }
    case QEvent::MouseButtonRelease:
        m_chromePressed = false;
        break;
    default:
        break;
    }
}

// How far down and right the bars and the sidebar reach.
BrowserWindow::ChromeInUse BrowserWindow::chromeExtent() const
{
    ChromeInUse use;
    use.top = m_barsAway ? m_barsHeight : centralWidget()->y();
    use.side = !m_tabEdge->isVisible() ? 0
        : browser().sidebarOnRight() ? width() - m_tabEdge->mapTo(this, QPoint(0, 0)).x() : m_tabEdge->mapTo(this, QPoint(m_tabEdge->width(), 0)).x();
    return use;
}

// The keyboard's focus is in the bars or the sidebar.
bool BrowserWindow::focusInChrome() const
{
    auto* focus = focusWidget();
    if (!focus)
        return false;
    for (QWidget* part : { static_cast<QWidget*>(m_toolbar), static_cast<QWidget*>(m_bookmarksBar), m_tabRow->parentWidget(), static_cast<QWidget*>(m_tabSidebar) })
        if (part && (focus == part || part->isAncestorOf(focus)))
            return true;
    return false;
}

BrowserWindow::ChromeInUse BrowserWindow::chromeInUse()
{
    auto use = chromeExtent();
    use.held = m_chromePressed || m_chromeWanted || focusWidget() == m_address || m_suggestions->isVisible()
        // Reached with Tab, not left focused by a click.
        || (testAttribute(Qt::WA_KeyboardFocusChange) && focusInChrome())
        || QApplication::activePopupWidget() || QApplication::activeModalWidget() || m_downloadsPanel;
    return use;
}

bool BrowserWindow::bookmarksBarWanted() const
{
    // Not in pop-ups and web apps, as air/OS's; with vertical tabs, the items
    // are in the tabs' sidebar instead.
    return browser().bookmarksBarShown() && m_model->type() != "popup" && m_model->webApp().empty()
        && !browser().profile().verticalTabs;
}

// Pop-ups and web apps have the menu of their toolbar's button alone.
bool BrowserWindow::menuBarWanted() const
{
    return m_showMenuBar->isChecked() && (!m_model || (m_model->type() != "popup" && m_model->webApp().empty()));
}

// What of the bars and the tabs shows now.
void BrowserWindow::showChromeParts()
{
    const auto shown = m_model->chromeShown();
    // The bars come back as a picture first (slideBars).
    const bool top = shown.top && !m_fullscreenPage && !m_barsAway;
    const bool tabs = !m_fullscreenPage && m_model->type() != "popup" && m_model->webApp().empty();
    const bool vertical = browser().profile().verticalTabs;
    menuBar()->setVisible(top && menuBarWanted());
    m_tabRow->parentWidget()->setVisible(top && tabs && !vertical);
    m_toolbar->setVisible(top);
    m_bookmarksBar->setVisible(top && bookmarksBarWanted() && !browser().profile().bookmarks.Bar().children.empty());
    m_tabSidebar->setVisible(tabs && vertical && shown.side);
    m_tabEdge->setVisible(tabs && vertical && shown.side);
    auto* tab = selectedTab();
    m_progress->setVisible(top && tab && tab->loading());
    if (!shown.status)
        updateStatus();
    if (!m_revealStrip)
        return;
    m_revealStrip->setGeometry(0, 0, width(), 3);
    m_revealStrip->setVisible(shown.strip && !m_fullscreenPage);
    m_revealStrip->raise();
}

// The bars go while the page is scrolled down, and come back (#732). The page
// has the window's height from the start of the slide until its end, so it is
// laid out once each way; the bars' picture and the page move together.
void BrowserWindow::slideBars()
{
    const bool away = m_model->chromeScrolledAway() && !m_fullscreenPage;
    auto* layout = centralWidget()->layout();
    auto place = [this, layout](double gone) {
        const int shown = m_barsHeight - static_cast<int>(std::lround(m_barsHeight * gone));
        layout->setContentsMargins(0, shown, 0, -shown);
        if (m_barsPicture)
            m_barsPicture->move(0, shown - m_barsHeight);
    };
    auto finish = [this, layout](bool away) {
        if (m_barsSlide)
            m_barsSlide->stop();
        if (m_barsPicture)
            std::exchange(m_barsPicture, nullptr)->deleteLater();
        layout->setContentsMargins(0, 0, 0, 0);
        m_barsAway = away;
    };
    if (away == m_barsAim)
        return;
    m_barsAim = away;
    if (away && !m_barsAway)
        m_barsHeight = centralWidget()->y();
    const int time = style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this);
    // At once without animations, and when something in the bars is wanted now.
    if (time <= 0 || m_chromeWanted || m_barsHeight <= 0 || m_fullscreenPage || m_model->chromeModeHides() || !isVisible()) {
        finish(away);
        return;
    }
    if (!m_barsPicture) {
        const qreal ratio = devicePixelRatioF();
        QPixmap picture(QSize(width(), m_barsHeight) * ratio);
        picture.setDevicePixelRatio(ratio);
        picture.fill(palette().color(QPalette::Window));
        QPainter painter(&picture);
        const bool tabs = m_model->type() != "popup" && m_model->webApp().empty() && !browser().profile().verticalTabs;
        for (const auto& [bar, shown] : { std::pair<QWidget*, bool> { menuBar(), menuBarWanted() },
                 { m_tabRow->parentWidget(), tabs }, { m_toolbar, true },
                 { m_bookmarksBar, bookmarksBarWanted() && !browser().profile().bookmarks.Bar().children.empty() } })
            if (bar && shown)
                painter.drawPixmap(bar->mapTo(this, QPoint()), bar->grab());
        painter.end();
        m_barsPicture = new QLabel(this);
        m_barsPicture->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_barsPicture->setPixmap(picture);
        m_barsPicture->resize(width(), m_barsHeight);
        m_barsPicture->show();
        m_barsPicture->raise();
    }
    m_barsAway = true;
    if (!m_barsSlide) {
        m_barsSlide = new QVariantAnimation(this);
        m_barsSlide->setEasingCurve(QEasingCurve::OutCubic);
    }
    // Turned around on the way: from where they are.
    const bool turned = m_barsSlide->state() == QAbstractAnimation::Running;
    const double from = turned ? m_barsSlide->currentValue().toDouble() : away ? 0 : 1, to = away ? 1 : 0;
    m_barsSlide->stop();
    m_barsSlide->disconnect(this);
    connect(m_barsSlide, &QVariantAnimation::valueChanged, this, [place](const QVariant& gone) { place(gone.toDouble()); });
    connect(m_barsSlide, &QVariantAnimation::finished, this, [this, finish] {
        finish(m_barsAim);
        showChromeParts();
    });
    m_barsSlide->setStartValue(from);
    m_barsSlide->setEndValue(to);
    m_barsSlide->setDuration(200);
    place(from);
    m_barsSlide->start();
}

void BrowserWindow::chromeChanged()
{
    if (!m_model || !m_revealStrip)
        return;
    m_compactMode->setChecked(m_model->compactMode());
    m_focusMode->setChecked(m_model->focusMode());
    for (auto* action : { m_compactMode, m_focusMode })
        action->setEnabled(m_model->type() != "popup");
    // The focus does not stay in bars that go.
    if (!m_model->chromeShown().top && focusInChrome())
        focusPage();
    // Focus Mode has the address field in the toolbar.
    if (m_model->addressInSidebar() != m_addressAside)
        updateTabLayout();
    slideBars();
    showChromeParts();
    revealSelectedTab();
    // Its cards are in the shown sidebar, else on the toolbar's button.
    mediaCardsChanged();
}

// Moves the toolbar to the vertical tabs' sidebar and back (#1036): Back,
// Forward, Reload and the main menu, the address field under them. What the
// menus have too has no room there, and extensions' buttons go into their
// menu.
void BrowserWindow::placeAddress()
{
    const bool aside = m_model && m_model->addressInSidebar();
    if (aside == m_addressAside || !m_menuAction)
        return;
    // What is typed goes on after the move: the text stays, not selected.
    if (m_address->hasFocus() && !m_movingAddress) {
        m_movingAddress = true;
        const int from = m_address->selectionStart(), length = m_address->selectionLength(), cursor = m_address->cursorPosition();
        // Once its new place shows.
        QTimer::singleShot(0, this, [this, from, length, cursor] {
            m_address->setFocus();
            if (from >= 0)
                m_address->setSelection(from, length);
            else
                m_address->setCursorPosition(cursor);
            m_movingAddress = false;
        });
    }
    m_addressAside = aside;
    hideSuggestions();
    auto* bar = static_cast<QHBoxLayout*>(m_sideBar->layout());
    auto* row = static_cast<QHBoxLayout*>(m_sideAddress->layout());
    const QList<QAction*> fields { m_shieldAction, m_containerChipAction, m_siteChipAction, m_addressAction };
    if (aside) {
        m_toolbarActions = m_toolbar->actions();
        const QList<QAction*> kept { m_back, m_forward, m_reload, m_actionMenu, m_stopAgent, m_captureAction, m_otrAction, m_downloadsAction };
        for (QAction* action : std::as_const(m_toolbarActions))
            if (auto* widget = m_toolbar->widgetForAction(action); !kept.contains(action) && !(widget && widget->objectName() == QLatin1String("torBadge")))
                m_toolbar->removeAction(action);
        // (Their widgets are free now; an action no longer shows or hides its own.)
        for (QAction* action : fields) {
            auto* widget = static_cast<QWidgetAction*>(action)->defaultWidget();
            row->addWidget(widget, widget == m_address ? 1 : 0);
            widget->setVisible(action->isVisible());
            connect(action, &QAction::changed, m_sideAddress, [widget, action] { widget->setVisible(action->isVisible()); });
        }
        removeToolBar(m_toolbar);
        bar->addWidget(m_toolbar, 1);
        bar->addWidget(m_menuButton);
        m_menuButton->show();
        m_toolbar->installEventFilter(this);
    } else {
        m_toolbar->removeEventFilter(this);
        for (QAction* action : fields) {
            disconnect(action, &QAction::changed, m_sideAddress, nullptr);
            row->removeWidget(static_cast<QWidgetAction*>(action)->defaultWidget());
        }
        bar->removeWidget(m_menuButton);
        bar->removeWidget(m_toolbar);
        insertToolBar(m_bookmarksBar, m_toolbar);
        insertToolBarBreak(m_bookmarksBar);
        const auto present = m_toolbar->actions();
        QAction* before = nullptr;
        for (auto it = m_toolbarActions.crbegin(); it != m_toolbarActions.crend(); before = *it++)
            if (!present.contains(*it))
                m_toolbar->insertAction(before, *it);
    }
    m_sideBar->setVisible(aside);
    m_sideAddress->setVisible(aside);
    updateInsecure();
    extensionActionsChanged();
    tintIcons();
}

void BrowserWindow::focusPage()
{
    if (auto* tab = selectedTab(); tab && pageWidget(*tab))
        pageWidget(*tab)->setFocus();
    else if (auto* focus = focusWidget())
        focus->clearFocus();
}

// Runs THEN with the bars shown and in their place: at once, or once hidden
// ones are laid out (a menu asked for with the keyboard opens at its button).
void BrowserWindow::withChrome(std::function<void()> then)
{
    if (!m_model || !m_model->chromeHides() || (m_model->chromeShown().top && !m_chromeWanted)) {
        then();
        return;
    }
    ++m_chromeWanted;
    m_model->revealChrome(true);
    QTimer::singleShot(40, this, [this, then = std::move(then)] {
        --m_chromeWanted;
        then();
    });
}

void BrowserWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    if (m_revealStrip)
        m_revealStrip->setGeometry(0, 0, width(), 3);
    frameStep(m_sizeSteps);
}

void BrowserWindow::moveEvent(QMoveEvent* event)
{
    QMainWindow::moveEvent(event);
    frameStep(m_moveSteps);
}

// Qt does not say that a window is tiled. The desktop tiles, maximizes and
// restores in a step or two; a person who drags an edge makes many. Only the
// size after those is the window's normal one, or one that is nearly the same
// (#916).
void BrowserWindow::frameStep(int& steps)
{
    if (!m_model || !isVisible())
        return;
    ++steps;
    if (!m_frameTimer) {
        m_frameTimer = new QTimer(this);
        m_frameTimer->setSingleShot(true);
        connect(m_frameTimer, &QTimer::timeout, this, [this] { frameSettled(); });
    }
    m_frameTimer->start(400);
}

void BrowserWindow::frameSettled()
{
    constexpr int kDrag = 3;
    if (m_frameTimer)
        m_frameTimer->stop();
    const int sized = std::exchange(m_sizeSteps, 0), moved = std::exchange(m_moveSteps, 0);
    if (!m_model || (windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen | Qt::WindowMinimized)))
        return;
    const auto& old = m_model->frame();
    // Wayland tells no program where its windows are.
    static const bool placed = QGuiApplication::platformName() == QLatin1String("xcb");
    const bool nearly = std::abs(width() - old.width) <= 100 && std::abs(height() - old.height) <= 100;
    if (sized >= kDrag || (sized && nearly))
        m_model->frameChanged(placed ? x() : 0, placed ? y() : 0, width(), height());
    else if (placed && !sized && moved >= kDrag)
        m_model->frameChanged(x(), y(), old.width, old.height);
}

void BrowserWindow::setFrame(const summit::desktop::WindowFrame& frame)
{
    // A screen the window's title bar is on, where the desktop lets a program
    // place its windows (X11).
    const bool placed = QGuiApplication::platformName() == QLatin1String("xcb") && (frame.left || frame.top);
    const QScreen* on = placed ? QGuiApplication::screenAt(QPoint(frame.left + frame.width / 2, frame.top + 8)) : nullptr;
    QSize most;
    if (on)
        most = on->availableGeometry().size();
    else {
        for (const QScreen* screen : QGuiApplication::screens())
            most = most.expandedTo(screen->availableGeometry().size());
    }
    const QSize size(frame.width, frame.height);
    resize(most.isEmpty() ? size : size.boundedTo(most));
    if (on)
        move(frame.left, frame.top);
    if (frame.maximized)
        QWidget::setWindowState(windowState() | Qt::WindowMaximized);
}

} // namespace summit::kde
