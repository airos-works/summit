// Summit for KDE: first-run setup (#647, core/FirstRun.h,
// docs/first-run.md), as air/OS's FirstRunWindow: a QWizard over the first
// window of a new profile (and Run Setup Again): welcome (Use
// Recommended Settings, or Customise), Summit's own connections, the search
// engine, the protection level, and importing, passwords and the default
// browser. Browser::finishFirstRun applies it.
#include "BrowserWindow.h"
#include "common/DefaultBrowser.h"
#include "common/OwnConnections.h"
#include "core/FirstRun.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QFrame>
#include <QVBoxLayout>
#include <QWizard>
#include <QWizardPage>

#include <string>
#include <utility>
#include <vector>

using summit::desktop::Browser;
namespace firstrun = summit::firstrun;

namespace summit::kde {

namespace {

QString qt(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QLabel* Text(QWidget* parent, const std::string& text, bool dim = false)
{
    auto* label = new QLabel(qt(text), parent);
    label->setWordWrap(true);
    if (dim)
        label->setEnabled(false);
    return label;
}

class SetupWizard final : public QWizard {
public:
    SetupWizard(QWidget* parent, summit::desktop::Window* window, bool first)
        : QWizard(parent)
        , m_windowId(window ? window->id() : 0)
        , m_first(first)
        , m_choices(firstrun::Recommended(Browser::shared().profile()))
    {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(QStringLiteral("Set Up Summit"));
        setWizardStyle(QWizard::ModernStyle);
        setWindowModality(Qt::WindowModal);
        setOption(QWizard::NoCancelButton, first);
        setOption(QWizard::HaveCustomButton1, true);
        // Again: the profile's current choices on every page, kept as they are.
        setButtonText(QWizard::CustomButton1, first ? QStringLiteral("Use Recommended Settings") : QStringLiteral("Keep Current Settings"));
        setButtonText(QWizard::FinishButton, QStringLiteral("Done"));
        if (first)
            setWindowFlag(Qt::WindowCloseButtonHint, false);
        build();
        connect(this, &QWizard::customButtonClicked, this, [this](int) { finish(true); });
        connect(this, &QWizard::currentIdChanged, this, [this](int id) {
            button(QWizard::CustomButton1)->setVisible(id == 0);
            setButtonText(QWizard::NextButton, id == 0 ? QStringLiteral("Customise…") : QStringLiteral("Next"));
        });
        connect(this, &QWizard::accepted, this, [this] { finish(false); });
        setButtonText(QWizard::NextButton, QStringLiteral("Customise…"));
        resize(600, 520);
    }

    void reject() override
    {
        // The first time it must be answered: Summit's own connections wait.
        // (Not when Summit quits, as at a log-out: it asks again next time.)
        if (m_first && !m_finished && !Browser::shared().quitting())
            return;
        QWizard::reject();
    }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        if (m_first && !m_finished && !Browser::shared().quitting()) {
            event->ignore();
            return;
        }
        QWizard::closeEvent(event);
    }

private:
    summit::desktop::Window* modelWindow() const
    {
        for (const auto& window : Browser::shared().windows())
            if (window->id() == m_windowId)
                return window.get();
        return nullptr;
    }

    // Every page's content scrolls: QWizard is as tall as its tallest
    // page's minimum (word-wrapped labels ask for a lot), and a compositor
    // that keeps the window's first size (cage) or a small screen would cut
    // off the buttons. Returns the layout to fill.
    static QVBoxLayout* ScrolledLayout(QWizardPage* page)
    {
        auto* outer = new QVBoxLayout(page);
        outer->setContentsMargins(0, 0, 0, 0);
        auto* scroll = new QScrollArea(page);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* content = new QWidget(scroll);
        scroll->setWidget(content);
        outer->addWidget(scroll);
        return new QVBoxLayout(content);
    }

    QRadioButton* radio(QButtonGroup* group, QVBoxLayout* layout, QWidget* page, const std::string& label, const std::string& blurb,
        bool checked)
    {
        auto* button = new QRadioButton(qt(label), page);
        button->setChecked(checked);
        group->addButton(button);
        layout->addWidget(button);
        if (!blurb.empty()) {
            auto* text = Text(page, blurb, true);
            text->setContentsMargins(24, 0, 0, 4);
            layout->addWidget(text);
        }
        return button;
    }

    void build()
    {
        // Welcome.
        auto* welcome = new QWizardPage(this);
        welcome->setTitle(m_first ? QStringLiteral("Welcome to Summit") : QStringLiteral("Set Up Summit"));
        auto* welcomeLayout = ScrolledLayout(welcome);
        welcomeLayout->addWidget(Text(welcome, "Summit is set up to protect your privacy: it blocks trackers and ads from other sites, "
            "adds noise to fingerprinting and searches with DuckDuckGo. It makes a few connections of its own (updates, filter lists, "
            "safety lists); none is made before you choose here."));
        welcomeLayout->addWidget(Text(welcome, m_first ? "Use Recommended Settings keeps exactly these defaults. Customise lets you "
            "choose the connections, the search engine, the protection level, importing, passwords and the default browser. You can "
            "change everything later in Settings, or with Help › Run Setup Again."
            : "Keep Current Settings leaves everything as it is. Customise shows your current choices for the connections, the "
            "search engine, the protection level, passwords and the default browser, to change them.", true));
        welcomeLayout->addStretch();
        addPage(welcome);

        // Summit's own connections (#625).
        auto* connections = new QWizardPage(this);
        connections->setTitle(QStringLiteral("Summit's Own Connections"));
        connections->setSubTitle(QStringLiteral("Requests Summit makes by itself, not for a page you open. Each says where it goes."));
        auto* connectionsLayout = ScrolledLayout(connections);
        m_master = new QCheckBox(QStringLiteral("Summit may make its own connections"), connections);
        m_master->setChecked(m_choices.ownConnections);
        connectionsLayout->addWidget(m_master);
        for (const auto& connection : summit::desktop::OwnConnections()) {
            if (!connection.switchable)
                continue;
            auto* box = new QCheckBox(QString::fromUtf8(connection.name), connections);
            box->setChecked(!m_choices.ownConnectionsOff.contains(connection.id));
            box->setToolTip(qt(std::string(connection.destination) + "; " + connection.when + ".\nOff: " + connection.whenOff + "."));
            box->setEnabled(m_master->isChecked());
            connect(m_master, &QCheckBox::toggled, box, &QWidget::setEnabled);
            auto* indent = new QHBoxLayout;
            indent->addSpacing(24);
            indent->addWidget(box);
            connectionsLayout->addLayout(indent);
            m_connections.emplace_back(connection.id, box);
        }
        connectionsLayout->addStretch();
        addPage(connections);

        // The search engine.
        auto* search = new QWizardPage(this);
        search->setTitle(QStringLiteral("Search Engine"));
        search->setSubTitle(QStringLiteral("For what you type in the address field that is not an address."));
        auto* searchLayout = ScrolledLayout(search);
        auto* engines = new QButtonGroup(search);
        for (const auto& [id, name] : Browser::shared().firstRunEngines())
            m_engines.emplace_back(id, radio(engines, searchLayout, search, name, std::string(firstrun::EngineBlurb(id)),
                id == m_choices.searchEngine));
        searchLayout->addStretch();
        addPage(search);

        // The protection level.
        auto* protection = new QWizardPage(this);
        protection->setTitle(QStringLiteral("Protection"));
        protection->setSubTitle(QStringLiteral("Against trackers, ads and fingerprinting, for every site. A site can have its own level "
                                               "from the shield in the toolbar."));
        auto* protectionLayout = ScrolledLayout(protection);
        auto* levels = new QButtonGroup(protection);
        for (const auto& level : firstrun::Levels())
            m_levels.emplace_back(std::string(level.id), radio(levels, protectionLayout, protection, std::string(level.label),
                std::string(level.blurb), level.id == m_choices.contentBlocking));
        protectionLayout->addStretch();
        addPage(protection);

        // Importing, passwords and the default browser.
        auto* rest = new QWizardPage(this);
        rest->setTitle(QStringLiteral("Bookmarks, Passwords and Links"));
        auto* restLayout = ScrolledLayout(rest);
        auto* import = new QPushButton(QStringLiteral("Import from Another Browser…"), rest);
        connect(import, &QPushButton::clicked, this, [this] {
            if (auto* window = modelWindow())
                if (auto* shown = dynamic_cast<BrowserWindow*>(window->delegate()))
                    shown->showImport();
        });
        auto* importRow = new QHBoxLayout;
        importRow->addWidget(import);
        importRow->addStretch();
        restLayout->addLayout(importRow);
        restLayout->addWidget(Text(rest, "Bookmarks, history, open tabs, passwords and cookies, from a browser on this computer; or a bookmarks file.", true));
        restLayout->addSpacing(12);
        auto* passwords = new QButtonGroup(rest);
        m_passwords.emplace_back("summit", radio(passwords, restLayout, rest, "Summit saves passwords (encrypted, on this computer)", {},
            m_choices.passwords == "summit"));
        for (const auto& manager : firstrun::PasswordManagers())
            m_passwords.emplace_back(std::string(manager.id), radio(passwords, restLayout, rest,
                "Use " + std::string(manager.name) + " (opens its page to install the extension)", {}, manager.id == m_choices.passwords));
        m_passwords.emplace_back("none", radio(passwords, restLayout, rest, "Do not save passwords", {}, m_choices.passwords == "none"));
        restLayout->addSpacing(12);
        m_default = new QCheckBox(QStringLiteral("Make Summit the default browser"), rest);
        if (summit::desktop::QueryDefaultBrowser().isDefault) {
            m_default->setText(QStringLiteral("Summit is the default browser"));
            m_default->setChecked(true);
            m_default->setEnabled(false);
        }
        restLayout->addWidget(m_default);
        restLayout->addStretch();
        addPage(rest);
    }

    void finish(bool recommended)
    {
        if (std::exchange(m_finished, true))
            return;
        if (!recommended) {
            m_choices.ownConnections = m_master->isChecked();
            m_choices.ownConnectionsOff.clear();
            for (const auto& [id, box] : m_connections)
                if (!box->isChecked())
                    m_choices.ownConnectionsOff.insert(id);
            for (const auto& [id, button] : m_engines)
                if (button->isChecked())
                    m_choices.searchEngine = id;
            for (const auto& [id, button] : m_levels)
                if (button->isChecked()) {
                    m_choices.contentBlocking = id;
                    m_choices.fingerprintingProtection = id != "off";
                }
            for (const auto& [id, button] : m_passwords)
                if (button->isChecked())
                    m_choices.passwords = id;
            m_choices.makeDefaultBrowser = m_default->isEnabled() && m_default->isChecked();
        }
        Browser::shared().finishFirstRun(m_choices, recommended, modelWindow());
        if (recommended)
            close();
    }

    uint64_t m_windowId;
    bool m_first;
    bool m_finished = false;
    firstrun::Choices m_choices;
    QCheckBox* m_master = nullptr;
    QCheckBox* m_default = nullptr;
    std::vector<std::pair<std::string, QCheckBox*>> m_connections;
    std::vector<std::pair<std::string, QRadioButton*>> m_engines, m_levels, m_passwords;
};

} // namespace

void showFirstRun(QWidget* parent, summit::desktop::Window* window, bool first)
{
    auto* wizard = new SetupWizard(parent, window, first);
    // The first setup went with its window unanswered: the next one shows it.
    if (first)
        QObject::connect(wizard, &QObject::destroyed, [] {
            if (Browser::shared().firstRunPending())
                Browser::shared().firstRunClosed();
        });
    wizard->show();
}

} // namespace summit::kde
