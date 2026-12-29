// Summit for KDE: MCP clients in the window (#648, docs/mcp.md "Agent
// browsing"): the robot's tooltip names the client in control of the
// selected tab, with Stop; tabs a client controls are orange (updateTab); a
// new client is asked about before it acts. And the keys the user gave
// commands (#642, core/Shortcuts.h) on the window's actions.
#include "BrowserWindow.h"
#include "core/Commands.h"
#include "core/Shortcuts.h"

#include <QAbstractButton>
#include <QAction>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QToolBar>
#include <QVariant>

#include <algorithm>
#include <set>
#include <string>

using summit::desktop::Browser;
namespace shortcuts = summit::shortcuts;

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

} // namespace

void BrowserWindow::remoteControlChanged()
{
    auto& mcp = browser().mcp();
    const auto description = mcp.remoteControlDescription(*m_model);
    std::map<uint64_t, std::string> controlled;
    for (const auto& tab : m_model->tabs())
        if (const auto control = mcp.control(*m_model, *tab))
            controlled[tab->id()] = control->session + "\n" + control->client;
    if (controlled != m_controlledTabs) {
        std::swap(controlled, m_controlledTabs);
        for (const auto& tab : m_model->tabs())
            if (controlled.contains(tab->id()) != m_controlledTabs.contains(tab->id()))
                updateTab(*tab);
    }
    auto* tab = selectedTab();
    const auto control = tab ? mcp.control(*m_model, *tab) : std::nullopt;
    m_agentSession = control ? control->session : std::string();
    m_stopAgent->setVisible(control.has_value());
    std::string tip = description;
    if (control)
        tip = control->client + " is acting in this tab through Summit's MCP server. Stop ends its session"
            + (control->agentTab ? " and closes its tabs." : ".");
    // Not for a client's own tab while the client is idle: only Stop then.
    const bool visible = !description.empty();
    m_remoteControl->setToolTip(qt(tip));
    m_remoteControl->setAccessibleDescription(qt(tip));
    m_stopAgent->setToolTip(qt(tip));
    if (m_remoteControlAction)
        m_remoteControlAction->setVisible(visible);
    else if (visible == m_remoteControl->isHidden()) {
        m_remoteControl->setVisible(visible);
        m_address->setTextMargins(visible ? m_remoteControl->width() + 6 : 0, 0, 0, 0);
        m_address->update();
    }
}

std::function<void()> BrowserWindow::askMcpClient(const std::string& client, const std::string& address,
    std::function<void(summit::mcp::Approval)> answer)
{
    const bool local = summit::mcp::LocalAddress(address);
    auto* box = new QMessageBox(QMessageBox::Question, qt("Allow " + client + " to Control Summit?"),
        qt("“" + client + "” connected to Summit's MCP server " + (local ? "from this computer" : "from " + address)
            + " and wants to read pages and act in them: open tabs, click, type and run scripts."),
        QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* deny = box->addButton(QStringLiteral("Deny"), QMessageBox::RejectRole);
    auto* once = box->addButton(QStringLiteral("Allow Once"), QMessageBox::AcceptRole);
    auto* minutes = box->addButton(QStringLiteral("Allow for 30 Minutes"), QMessageBox::AcceptRole);
    auto* always = box->addButton(QStringLiteral("Always Allow"), QMessageBox::AcceptRole);
    box->setDefaultButton(deny);
    box->setEscapeButton(deny);
    auto shared = std::make_shared<std::function<void(summit::mcp::Approval)>>(std::move(answer));
    connect(box, &QMessageBox::buttonClicked, this, [shared, once, minutes, always](QAbstractButton* button) {
        if (!*shared)
            return;
        auto done = std::exchange(*shared, nullptr);
        done(button == once ? summit::mcp::Approval::Once
                : button == minutes ? summit::mcp::Approval::ThirtyMinutes
                : button == always ? summit::mcp::Approval::Always
                                   : summit::mcp::Approval::Denied);
    });
    // Closed by its title bar: the person did not want it.
    connect(box, &QDialog::finished, this, [shared] {
        if (*shared)
            std::exchange(*shared, nullptr)(summit::mcp::Approval::Denied);
    });
    // Gone without an answer, with its window.
    connect(box, &QObject::destroyed, [shared] {
        if (*shared)
            std::exchange(*shared, nullptr)(summit::mcp::Approval::None);
    });
    raise();
    activateWindow();
    box->open();
    return [box = QPointer<QMessageBox>(box)] {
        if (box)
            box->reject();
    };
}

void BrowserWindow::showFirstRun(bool first)
{
    raise();
    activateWindow();
    summit::kde::showFirstRun(this, m_model, first);
}

QAction* BrowserWindow::shortcutAction(std::string_view id) const
{
    // The toolbar's actions whose texts change with the page.
    if (id == "reload")
        return m_reloadKeys;
    if (id == "bookmark")
        return m_bookmark;
    return commandAction(id);
}

void BrowserWindow::shortcutsChanged()
{
    applyShortcuts();
}

void BrowserWindow::applyShortcuts()
{
    // Looked up once, not for every command and action.
    const auto actions = menuActions();
    const QScopedValueRollback known(m_menuActions, &actions);
    if (m_defaultShortcuts.empty()) {
        // The menus' keys are the defaults; the registry's where they
        // differ (Copy Address is Ctrl+Shift+C here). Once per process.
        static bool frontEndSet = false;
        std::map<std::string, std::string> frontEnd;
        for (const auto* command : shortcuts::Editable()) {
            auto* action = shortcutAction(command->id);
            if (!action)
                continue;
            const auto keys = action->shortcuts();
            m_defaultShortcuts[std::string(command->id)] = keys;
            std::string first;
            // The first with Ctrl (Reload's F5 is not one the registry has).
            for (const auto& key : keys)
                if (first.empty())
                    first = SequenceShortcut(key);
            if (first != shortcuts::Normalize(command->shortcut))
                frontEnd[std::string(command->id)] = first;
        }
        if (!std::exchange(frontEndSet, true)) {
            shortcuts::SetFrontEndDefaults(std::move(frontEnd));
            shortcuts::Sanitize(browser().profile().shortcuts);
        }
    }
    const auto& settings = browser().profile().shortcuts;
    QList<QKeySequence> taken;
    std::vector<QAction*> customized;
    std::set<const QAction*> commands;
    for (const auto& [id, defaults] : m_defaultShortcuts) {
        auto* action = shortcutAction(id);
        if (!action)
            continue;
        commands.insert(action);
        if (!shortcuts::Customized(settings, id)) {
            action->setShortcuts(defaults);
            continue;
        }
        QList<QKeySequence> keys;
        if (const auto sequence = ShortcutSequence(shortcuts::ShortcutFor(settings, id)); !sequence.isEmpty()) {
            keys << sequence;
            taken << sequence;
        }
        action->setShortcuts(keys);
        customized.push_back(action);
    }
    // No other action keeps keys the user gave a command (and the others
    // have theirs back when the user takes them away again).
    for (auto* action : findChildren<QAction*>()) {
        if (std::find(customized.begin(), customized.end(), action) != customized.end())
            continue;
        // Its own keys, kept on it the first time.
        if (!action->property("summitKeys").isValid())
            action->setProperty("summitKeys", QVariant::fromValue(action->shortcuts()));
        auto keys = action->property("summitKeys").value<QList<QKeySequence>>();
        if (commands.contains(action))
            keys = action->shortcuts();
        for (const auto& sequence : taken)
            keys.removeAll(sequence);
        if (keys != action->shortcuts())
            action->setShortcuts(keys);
    }
}

} // namespace summit::kde
