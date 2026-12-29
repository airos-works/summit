// Summit for KDE: small windows (#716), and the commands mouse gestures and
// the extra mouse buttons run (#717). What they do is in
// common/LinkRouting.cpp and common/PageMouse.cpp. docs/linux.md.
#include "BrowserWindow.h"
#include "NavigationIcon.h"

#include <QEvent>
#include <QMenu>
#include <QPointer>
#include <QToolBar>
#include <QWindow>

using summit::desktop::Browser;

namespace summit::kde {

void BrowserWindow::installLinkCommands()
{
    auto add = [this](const char* id, const QString& text, std::function<void()> run) {
        auto* action = new QAction(text, this);
        connect(action, &QAction::triggered, this, [this, run = std::move(run)] {
            if (m_model)
                run();
        });
        addAction(action); // Its keys work (Preferences › Shortcuts).
        m_commands[id] = action;
        return action;
    };
    m_smallWindow = add("small-window", QStringLiteral("Open in Small Window"), [this] {
        if (auto* tab = selectedTab(); tab && Browser::shared().canBeSmall(*tab))
            Browser::shared().moveToSmallWindow(*tab);
    });
    add("duplicate-tab", QStringLiteral("Duplicate Tab"), [this] {
        if (auto* tab = selectedTab(); tab && !tab->url().empty())
            m_model->newTab(tab->url(), true, tab, 0, tab->container());
    });
    add("split-view", QStringLiteral("Split View"), [this] { tileWithMessage(m_model->toggleSplit()); });
    add("media-controls", QStringLiteral("Media Controls"), [this] { showMediaControls(); });
    add("scroll-top", QStringLiteral("Scroll to Top"), [this] {
        if (auto* tab = selectedTab())
            Browser::shared().scrollToEnd(*tab, false);
    });
    add("scroll-bottom", QStringLiteral("Scroll to Bottom"), [this] {
        if (auto* tab = selectedTab())
            Browser::shared().scrollToEnd(*tab, true);
    });
    if (Browser::shared().canKeepAbove) {
        m_keepAbove = m_toolbar->addAction(navigationIcon(NavigationIcon::Pin),
            QStringLiteral("Keep Above Other Windows"));
        m_keepAbove->setToolTip(QStringLiteral("Keep Above Other Windows"));
        m_keepAbove->setCheckable(true);
        m_toolbar->widgetForAction(m_keepAbove)->setObjectName(QStringLiteral("keepAbove")); // for its pressed look
        connect(m_keepAbove, &QAction::toggled, this, [this](bool on) {
            if (m_model)
                m_model->setKeepAbove(on);
        });
    }
    // A small window's way out of it, at the end of its bar.
    m_mainWindow = m_toolbar->addAction(navigationIcon(NavigationIcon::MainWindow),
        QStringLiteral("Open in Main Window"));
    m_mainWindow->setToolTip(QStringLiteral("Open in Main Window"));
    connect(m_mainWindow, &QAction::triggered, this, [this] {
        if (m_model)
            Browser::shared().openInMainWindow(*m_model);
    });
    updateSmallWindow();
}

void BrowserWindow::updateSmallWindow()
{
    if (!m_mainWindow)
        return;
    const bool small = m_model && m_model->small();
    m_mainWindow->setVisible(small);
    if (m_keepAbove) {
        m_keepAbove->setVisible(small);
        m_keepAbove->setChecked(m_model && m_model->keepsAbove());
    }
    m_smallWindow->setEnabled(m_model && !small && !m_model->isTor() && m_model->webApp().empty());
    // Room for the address: what the menus have too.
    // (These two stay the window's own actions, so their keys work.)
    if (small) {
        m_vpnAction->setVisible(false);
        m_toolbar->removeAction(m_forward);
        m_toolbar->removeAction(m_bookmark);
    }
    // A narrower tool bar would put the address into its overflow menu, and a
    // page chooses the size of a window it opens. (A web app has no address.)
    setMinimumWidth(m_model && m_model->webApp().empty() ? (small ? 450 : 420) : 0);
}

void BrowserWindow::setKeepAbove(bool above)
{
    // On the platform's window: QWidget's own call would hide this one and
    // make another. The widget only learns of it, for when it is shown again.
    overrideWindowFlags(windowFlags().setFlag(Qt::WindowStaysOnTopHint, above));
    if (auto* handle = windowHandle())
        handle->setFlag(Qt::WindowStaysOnTopHint, above);
    updateSmallWindow();
}

namespace {

// Names a window's parent to the window manager as it is shown: the platform
// window it had before may have gone with the page put into it.
struct ShownOver : QObject {
    ShownOver(QWidget* window, QWidget* front)
        : QObject(window)
        , front(front)
    {
        window->installEventFilter(this);
    }

    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::Show) {
            auto* window = static_cast<QWidget*>(object);
            window->winId(); // makes its platform window
            if (auto* handle = window->windowHandle())
                handle->setTransientParent(front ? front->windowHandle() : nullptr);
        }
        return false;
    }

    QPointer<QWidget> front;
};

} // namespace

void BrowserWindow::stayOver(QWidget* window, BrowserWindow* front)
{
    ShownOver* over = nullptr;
    for (auto* child : window->children())
        if (auto* found = dynamic_cast<ShownOver*>(child))
            over = found;
    if (over)
        over->front = front;
    else if (front)
        new ShownOver(window, front);
    else
        return;
    // Under X11, Qt tells the window manager of the relation only for a dialog.
    window->setWindowFlags((window->windowFlags() & ~Qt::WindowType_Mask) | (front ? Qt::Dialog : Qt::Window)
        | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
}

void BrowserWindow::runCommandById(const std::string& id)
{
    if (auto* action = m_model ? commandAction(id) : nullptr; action && action->isEnabled())
        action->trigger();
}

} // namespace summit::kde
