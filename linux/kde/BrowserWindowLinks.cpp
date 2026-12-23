// Summit for KDE: small windows (#716), and the commands mouse gestures and
// the extra mouse buttons run (#717). What they do is in
// common/LinkRouting.cpp and common/PageMouse.cpp. docs/linux.md.
#include "BrowserWindow.h"

#include <QMenu>
#include <QToolBar>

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
        m_commands[id] = action;
        return action;
    };
    m_smallWindow = add("small-window", QStringLiteral("Open in Small Window"), [this] {
        if (auto* tab = selectedTab(); tab && Browser::shared().canBeSmall(*tab))
            Browser::shared().moveToSmallWindow(*tab);
    });
    add("scroll-top", QStringLiteral("Scroll to Top"), [this] {
        if (auto* tab = selectedTab())
            Browser::shared().scrollToEnd(*tab, false);
    });
    add("scroll-bottom", QStringLiteral("Scroll to Bottom"), [this] {
        if (auto* tab = selectedTab())
            Browser::shared().scrollToEnd(*tab, true);
    });
    // A small window's way out of it, at the end of its bar.
    m_mainWindow = m_toolbar->addAction(QIcon::fromTheme(QStringLiteral("window-restore"), QIcon::fromTheme(QStringLiteral("view-restore"))),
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
    m_smallWindow->setEnabled(m_model && !small && !m_model->isTor() && m_model->webApp().empty());
    // Room for the address: what the menus have too.
    if (small)
        m_vpnAction->setVisible(false);
    // A narrower tool bar would put the address into its overflow menu, and a
    // page chooses the size of a window it opens. (A web app has no address.)
    setMinimumWidth(m_model && m_model->webApp().empty() ? 420 : 0);
}

void BrowserWindow::runCommandById(const std::string& id)
{
    if (auto* action = m_model ? commandAction(id) : nullptr; action && action->isEnabled())
        action->trigger();
}

} // namespace summit::kde
