// Summit for KDE: the shield of a browser window (#319, #483), a toolbar
// button with what the protections did on the page, and a panel under it with
// the site's own choices, as air/OS's shield panel (src/ui/ShieldPanel.cpp)
// has them: the blocker's level, cross-site cookies, fingerprinting
// protection, cookie notices, tracking parameters, scripts, Only HTTPS,
// hardened mode, staying signed in when Summit clears data on quit, and
// Forget This Site.
#include "BrowserWindow.h"
#include "core/ExtensionPrivacy.h"
#include "core/PrivacyStats.h"
#include "NavigationIcon.h"

#include <QPlainTextEdit>
#include <QDialogButtonBox>
#include <QDialog>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <vector>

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

QString Blocked(size_t count)
{
    return QString::number(count) + (count == 1 ? QStringLiteral(" tracker or ad blocked on this page")
                                                : QStringLiteral(" trackers and ads blocked on this page"));
}

// The panel's line under the site's name: what was blocked on the page shown.
QString Summary(Tab& tab, const std::string& site)
{
    auto& profile = browser().profile();
    const auto choices = profile.ShieldChoices(site);
    const auto& protections = tab.protections();
    QString summary;
    if (choices.shields.compatibility)
        summary = QStringLiteral("Compatibility mode: nothing is blocked and no extension runs on this site.");
    else if (choices.shields.off)
        summary = QStringLiteral("Shields are down: nothing is blocked on this site.");
    else if (summit::ContentBlockingInForce(profile, tab.isPrivate()) == "off")
        summary = QStringLiteral("Blocking trackers and ads is off in the settings.");
    else if (!browser().protections().blockerAvailable())
        summary = QStringLiteral("The blocker is off (SUMMIT_CONTENT_BLOCKER=0).");
    else
        summary = protections.Stopped() ? Blocked(protections.Stopped()) + QLatin1Char('.') : QStringLiteral("Nothing was blocked on this page.");
    if (!choices.shields.off && !choices.shields.compatibility && protections.cookieNoticeHidden)
        summary += QStringLiteral(" A cookie notice was hidden.");
    if (!choices.shields.compatibility && !tab.isTor()) {
        if (const auto change = browser().extensions().blockingChangeText(tab.isPrivate()); !change.empty())
            summary += QLatin1Char('\n') + qt(change);
    }
    return summary;
}

} // namespace

void BrowserWindow::buildShieldButton()
{
    m_shield = new QToolButton(m_toolbar);
    m_shield->setAutoRaise(true);
    m_shield->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_shield->setAccessibleName(QStringLiteral("Site protections"));
    connect(m_shield, &QToolButton::clicked, this, [this] { showShieldPanel(); });
    m_shieldAction = m_toolbar->addWidget(m_shield);
}

void BrowserWindow::updateShield()
{
    if (!m_shield)
        return;
    Tab* tab = selectedTab();
    const std::string site = tab ? Browser::shieldSite(*tab) : std::string();
    // Compatibility mode (#628) has them down too.
    const auto shields = site.empty() ? summit::SiteShields() : browser().profile().ShieldChoices(site).shields;
    const bool down = !site.empty() && (shields.off || shields.compatibility);
    const size_t count = tab ? tab->protections().Stopped() : 0;
    m_shield->setIcon(navigationIcon(down ? NavigationIcon::ShieldOff : NavigationIcon::Shield));
    m_shield->setText(count ? QString::number(count) : QString());
    m_shield->setToolButtonStyle(count ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    m_shield->setToolTip(down ? QStringLiteral("Shields are down for this site")
            : count ? QStringLiteral("Shields — ") + Blocked(count) : QStringLiteral("Shields — nothing blocked on this page"));
    // The open panel follows the page (a reload after a change in it).
    if (m_shieldSummary && tab && site == m_shieldPanelSite) {
        if (const QString summary = Summary(*tab, site); summary != m_shieldSummary->text()) {
            m_shieldSummary->setText(summary);
            m_shieldSummary->parentWidget()->adjustSize();
        }
        const auto text = qt(tab->protections().ReadersText());
        if (text != m_shieldReaders->toPlainText()) {
            m_shieldReaders->setPlainText(text);
            m_shieldReadersHeading->setVisible(!text.isEmpty());
            m_shieldReaders->setVisible(!text.isEmpty());
            m_shieldSummary->parentWidget()->adjustSize();
        }
    }
}

void BrowserWindow::showShieldPanel()
{
    Tab* tab = selectedTab();
    auto* panel = new QFrame(this, Qt::Popup);
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setFrameShape(QFrame::StyledPanel);
    auto* layout = new QVBoxLayout(panel);
    auto label = [&](const QString& text, bool heading = false) {
        auto* widget = new QLabel(text, panel);
        widget->setWordWrap(true);
        if (heading) {
            QFont font = widget->font();
            font.setBold(true);
            font.setPointSizeF(font.pointSizeF() * 1.2);
            widget->setFont(font);
        }
        layout->addWidget(widget);
        return widget;
    };
    const std::string site = tab ? Browser::shieldSite(*tab) : std::string();
    auto show = [&] {
        panel->setMinimumWidth(360);
        panel->adjustSize();
        QPoint origin = m_shield->mapToGlobal(QPoint(m_shield->width() - panel->width(), m_shield->height()));
        panel->move(origin);
        panel->show();
    };
    if (!tab || site.empty()) {
        label(QStringLiteral("Shields"), true);
        label(QStringLiteral("Summit's protections apply to websites; this page is not one."));
        show();
        return;
    }
    auto& profile = browser().profile();
    const auto choices = profile.ShieldChoices(site);
    label(qt(site), true);
    m_shieldSummary = label(Summary(*tab, site));
    m_shieldPanelSite = site;
    m_shieldReadersHeading = label(QStringLiteral("Read by scripts"), true);
    m_shieldReaders = new QPlainTextEdit(panel);
    m_shieldReaders->setReadOnly(true);
    m_shieldReaders->setMaximumHeight(92);
    m_shieldReaders->setAccessibleName(m_shieldReadersHeading->text());
    layout->addWidget(m_shieldReaders);
    m_shieldReaders->setPlainText(qt(tab->protections().ReadersText()));
    m_shieldReadersHeading->setVisible(!tab->protections().readers.empty());
    m_shieldReaders->setVisible(!tab->protections().readers.empty());
    // The page's certificate, as air/OS's Connection security window.
    if (tab->url().rfind("https://", 0) == 0) {
        auto* certificate = new QPushButton(QIcon::fromTheme(QStringLiteral("security-high")), QStringLiteral("View Certificate…"), panel);
        certificate->setFlat(true);
        layout->addWidget(certificate, 0, Qt::AlignLeft);
        const uint64_t id = tab->id();
        connect(certificate, &QPushButton::clicked, this, [this, panel, id] {
            panel->close();
            if (Tab* tab = m_model->find(id))
                showCertificate(*tab);
        });
    }
    if (!browser().shieldEditable(*tab)) {
        if (tab->isTor())
            label(QStringLiteral("Hardened mode is always on in Tor windows: no JIT, WebAssembly, WebGL or WebRTC."));
        label(QStringLiteral("The site's choices are made in a normal window."));
        show();
        return;
    }

    // Each control changes one choice; the page loads again with it.
    const uint64_t id = tab->id();
    auto change = [this, id](const char* permission, int32_t state) {
        for (auto& window : browser().windows()) {
            if (Tab* tab = window->find(id)) {
                browser().changeShield(*tab, permission, state);
                break;
            }
        }
        updateShield();
    };
    std::vector<QWidget*> dependent;
    // Compatibility mode (#628), first: the shields down and no extension
    // on the site, until Reset; the page loads again with it.
    const bool compatibility = choices.shields.compatibility;
    const QString compatibilityChanges = QStringLiteral("Blocking, cross-site cookie and fingerprinting protection, "
        "the site's own user agent and web font choices, and extensions are off for this site.");
    auto* compatibleRow = new QWidget(panel);
    auto* compatibleLayout = new QHBoxLayout(compatibleRow);
    compatibleLayout->setContentsMargins(0, 0, 0, 0);
    auto* compatible = new QCheckBox(QStringLiteral("Compatibility mode for this site"), compatibleRow);
    compatible->setChecked(compatibility);
    compatible->setToolTip(compatibilityChanges);
    compatibleLayout->addWidget(compatible, 1);
    auto* reset = new QPushButton(QStringLiteral("Reset"), compatibleRow);
    reset->setVisible(compatibility);
    compatibleLayout->addWidget(reset);
    layout->addWidget(compatibleRow);
    auto* compatibleNote = label(QStringLiteral("Cookie and fingerprinting protection and the site's user agent and font choices are off too."));
    compatibleNote->setToolTip(compatibilityChanges);
    compatibleNote->setVisible(compatibility);
    connect(reset, &QPushButton::clicked, compatible, [compatible] { compatible->setChecked(false); });

    auto* shields = new QCheckBox(QStringLiteral("Shields for this site"), panel);
    shields->setChecked(!choices.shields.off && !compatibility);
    shields->setEnabled(!compatibility);
    layout->addWidget(shields);

    auto* blockingRow = new QWidget(panel);
    auto* blockingLayout = new QHBoxLayout(blockingRow);
    blockingLayout->setContentsMargins(0, 0, 0, 0);
    blockingLayout->addWidget(new QLabel(QStringLiteral("Trackers and ads:"), blockingRow));
    auto* blocking = new QComboBox(blockingRow);
    const QString level = profile.contentBlocking == "aggressive" ? QStringLiteral("Aggressive")
        : profile.contentBlocking == "off" ? QStringLiteral("Off") : QStringLiteral("Standard");
    blocking->addItem(QStringLiteral("Default (") + level + QLatin1Char(')'), -1);
    blocking->addItem(QStringLiteral("Standard"), 1);
    blocking->addItem(QStringLiteral("Aggressive"), 2);
    blocking->addItem(QStringLiteral("Off"), 0);
    blocking->setCurrentIndex(choices.blockerOff ? 3 : choices.shields.blocking == "standard" ? 1 : choices.shields.blocking == "aggressive" ? 2 : 0);
    blockingLayout->addWidget(blocking, 1);
    layout->addWidget(blockingRow);
    dependent.push_back(blockingRow);
    connect(blocking, &QComboBox::currentIndexChanged, panel, [blocking, change](int) {
        change("content-blocker", blocking->currentData().toInt());
    });

    // Cross-site cookies (#483): Allow lets what the site's pages embed keep
    // its cookies under "Prevent cross-site tracking" (shields down do too).
    auto* cookiesRow = new QWidget(panel);
    auto* cookiesLayout = new QHBoxLayout(cookiesRow);
    cookiesLayout->setContentsMargins(0, 0, 0, 0);
    cookiesLayout->addWidget(new QLabel(QStringLiteral("Cross-site cookies:"), cookiesRow));
    auto* cookies = new QComboBox(cookiesRow);
    cookies->addItem(QStringLiteral("Block"), -1);
    cookies->addItem(QStringLiteral("Allow"), 1);
    cookies->setCurrentIndex(choices.crossSiteCookies ? 1 : 0);
    cookies->setToolTip(summit::PreventCrossSiteTrackingInForce(profile, tab->isPrivate())
        ? QStringLiteral("Allow: what its pages embed keeps its cookies (some sign-ins need it).")
        : QStringLiteral("Allowed everywhere: Prevent cross-site tracking is off."));
    cookiesLayout->addWidget(cookies, 1);
    layout->addWidget(cookiesRow);
    dependent.push_back(cookiesRow);
    connect(cookies, &QComboBox::currentIndexChanged, panel, [cookies, change](int) {
        change("cross-site-cookies", cookies->currentData().toInt());
    });

    struct Toggle {
        const char* title;
        bool active;
        const char* permission;
    };
    const Toggle toggles[] = {
        { "Fingerprinting protection", !choices.fingerprintingOff, "fingerprinting" },
        { "Hide cookie notices", !choices.shields.cookieNoticesShown, "cookie-notices" },
        { "Remove tracking parameters from links", !choices.shields.linkTrackingKept, "link-tracking" },
    };
    for (const auto& toggle : toggles) {
        auto* box = new QCheckBox(QString::fromUtf8(toggle.title), panel);
        box->setChecked(toggle.active);
        layout->addWidget(box);
        dependent.push_back(box);
        const char* permission = toggle.permission;
        connect(box, &QCheckBox::toggled, panel, [change, permission](bool on) { change(permission, on ? -1 : 0); });
    }
    for (auto* widget : dependent)
        widget->setEnabled(!choices.shields.off && !compatibility);
    connect(shields, &QCheckBox::toggled, panel, [change, dependent](bool on) {
        for (auto* widget : dependent)
            widget->setEnabled(on);
        change("shields", on ? -1 : 0);
    });
    connect(compatible, &QCheckBox::toggled, panel, [change, dependent, shields, reset, compatibleNote, id, panel](bool on) {
        reset->setVisible(on);
        compatibleNote->setVisible(on);
        change("compatibility", on ? 1 : -1);
        // The shields switch and the controls under it follow (shown, not chosen).
        bool down = false;
        for (auto& window : browser().windows())
            if (Tab* tab = window->find(id)) {
                down = browser().profile().ShieldChoices(Browser::shieldSite(*tab)).shields.off;
                break;
            }
        {
            QSignalBlocker quiet(shields);
            shields->setChecked(!on && !down);
        }
        shields->setEnabled(!on);
        for (auto* widget : dependent)
            widget->setEnabled(!on && !down);
        panel->adjustSize();
    });

    // Scripts and HTTPS keep the site's choice with shields down (as air/OS).
    auto* scripts = new QCheckBox(QStringLiteral("Block scripts (the site's pages run no JavaScript)"), panel);
    scripts->setChecked(choices.shields.scriptsOff);
    layout->addWidget(scripts);
    connect(scripts, &QCheckBox::toggled, panel, [change](bool on) { change("javascript", on ? 0 : -1); });
    // HTTPS-Only (#343): the site's choice, else Preferences'; under it what
    // this page's connection is.
    const bool continued = browser().siteHttpContinued(*tab);
    auto* https = new QCheckBox(QStringLiteral("Only HTTPS"), panel);
    https->setChecked(!continued && browser().siteHttpsOnly(*tab));
    layout->addWidget(https);
    const bool everywhere = profile.httpsOnly;
    connect(https, &QCheckBox::toggled, panel, [change, everywhere](bool on) {
        // Back to the default where that is what was asked for.
        change("https-only", on ? (everywhere ? -1 : 1) : (everywhere ? 0 : -1));
    });
    label(tab->secure() ? QStringLiteral("This page came over a secure connection (HTTPS).")
            : continued ? tab->isTor() ? QStringLiteral("Not secure: http allowed for this site until the Tor windows close.") : tab->isPrivate() ? QStringLiteral("Not secure: http allowed for this site until the private windows close.") : QStringLiteral("Not secure: http allowed for this site until Summit quits.")
            : tab->url().rfind("https://", 0) == 0 ? QStringLiteral("This page's certificate is not one Summit trusts.")
                                                    : QStringLiteral("Not secure: this page came over http."));

    // Hardened mode protects the computer, not privacy: shields down leave it.
    const auto policy = browser().hardeningFor(*tab);
    auto* hardened = new QCheckBox(policy.unfamiliar
        ? QStringLiteral("Hardened for an unfamiliar site (uncheck to trust)")
        : QStringLiteral("Hardened mode (no JIT, WebAssembly, WebGL or WebRTC)"), panel);
    hardened->setChecked(policy.enabled);
    hardened->setEnabled(!tab->unrecorded());
    layout->addWidget(hardened);
    connect(hardened, &QCheckBox::toggled, panel, [this, id](bool on) {
        for (auto& window : browser().windows()) {
            if (Tab* tab = window->find(id)) {
                browser().setSiteHardened(*tab, on);
                break;
            }
        }
        updateToolbar();
    });
    // #639: the site's user agent and web fonts, and Reader view always.
    auto* agentRow = new QWidget(panel);
    auto* agentLayout = new QHBoxLayout(agentRow);
    agentLayout->setContentsMargins(0, 0, 0, 0);
    agentLayout->addWidget(new QLabel(QStringLiteral("User agent:"), agentRow));
    auto* agent = new QComboBox(agentRow);
    for (int index = 0; const auto& choice : summit::SiteUserAgentChoices()) {
        agent->addItem(QString::fromUtf8(choice.label), index ? index : -1);
        if (choices.shields.userAgent == choice.id)
            agent->setCurrentIndex(index);
        ++index;
    }
    agent->setToolTip(QStringLiteral("What this site is told the browser is, in its requests and to its scripts."));
    agentLayout->addWidget(agent, 1);
    layout->addWidget(agentRow);
    connect(agent, &QComboBox::currentIndexChanged, panel, [agent, change](int) { change("user-agent", agent->currentData().toInt()); });
    auto* fontsRow = new QWidget(panel);
    auto* fontsLayout = new QHBoxLayout(fontsRow);
    fontsLayout->setContentsMargins(0, 0, 0, 0);
    fontsLayout->addWidget(new QLabel(QStringLiteral("Web fonts:"), fontsRow));
    auto* fonts = new QComboBox(fontsRow);
    QString fontsDefault = QStringLiteral("Default");
    for (const auto& choice : summit::WebFontChoices()) {
        if (profile.webFonts == choice.id)
            fontsDefault = QStringLiteral("Default (%1)").arg(QString::fromUtf8(choice.label));
    }
    fonts->addItem(fontsDefault, -1);
    for (int index = 0; const auto& choice : summit::WebFontChoices()) {
        fonts->addItem(QString::fromUtf8(choice.label), index);
        if (choices.shields.webFonts == choice.id)
            fonts->setCurrentIndex(fonts->count() - 1);
        ++index;
    }
    fonts->setToolTip(QStringLiteral("Icons drawn with a font may show as boxes when web fonts are blocked."));
    fontsLayout->addWidget(fonts, 1);
    layout->addWidget(fontsRow);
    connect(fonts, &QComboBox::currentIndexChanged, panel, [fonts, change](int) { change("web-fonts", fonts->currentData().toInt()); });
    // #730: the answer of this page's address, before Preferences' one.
    auto* autoplayRow = new QWidget(panel);
    auto* autoplayLayout = new QHBoxLayout(autoplayRow);
    autoplayLayout->setContentsMargins(0, 0, 0, 0);
    autoplayLayout->addWidget(new QLabel(QStringLiteral("Media that play by themselves:"), autoplayRow));
    auto* autoplay = new QComboBox(autoplayRow);
    autoplay->addItems({ profile.autoplay == "allow" ? QStringLiteral("Default (Allow)")
            : profile.autoplay == "block" ? QStringLiteral("Default (Block)") : QStringLiteral("Default (Only without sound)"),
        QStringLiteral("Allow"), QStringLiteral("Block") });
    const auto autoplayAnswer = browser().siteAutoplay(*tab);
    autoplay->setCurrentIndex(!autoplayAnswer ? 0 : *autoplayAnswer ? 1 : 2);
    autoplayRow->setEnabled(!tab->unrecorded());
    autoplayLayout->addWidget(autoplay, 1);
    layout->addWidget(autoplayRow);
    connect(autoplay, &QComboBox::currentIndexChanged, panel, [id](int index) {
        for (auto& window : browser().windows()) {
            if (Tab* tab = window->find(id)) {
                browser().setSiteAutoplay(*tab, index > 0 ? std::optional(index == 1) : std::nullopt);
                break;
            }
        }
    });
    auto* reader = new QCheckBox(QStringLiteral("Always use Reader on this site"), panel);
    reader->setChecked(choices.shields.readerAlways);
    layout->addWidget(reader);
    connect(reader, &QCheckBox::toggled, panel, [change](bool on) { change("reader", on ? 1 : -1); });

    // #328, #952: kept also when Summit clears data as it quits.
    auto* closingRow = new QWidget(panel);
    auto* closingLayout = new QHBoxLayout(closingRow);
    closingLayout->setContentsMargins(0, 0, 0, 0);
    auto* closingLabel = new QLabel(QStringLiteral("When its tabs close:"), closingRow);
    closingLayout->addWidget(closingLabel);
    auto* closing = new QComboBox(closingRow);
    closingLabel->setBuddy(closing);
    closing->addItem(profile.forgetSitesOnClose ? QStringLiteral("Default (forget it)") : QStringLiteral("Default (keep it)"), -1);
    closing->addItem(QStringLiteral("Forget this site"), 1);
    closing->addItem(QStringLiteral("Keep it (stay signed in)"), 0);
    closing->setCurrentIndex(choices.shields.keepSignedIn ? 2 : choices.shields.forgetOnClose ? 1 : 0);
    closingLayout->addWidget(closing, 1);
    layout->addWidget(closingRow);
    connect(closing, &QComboBox::currentIndexChanged, panel, [closing, change](int) { change("forget-on-close", closing->currentData().toInt()); });

    auto* forget = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-clear-history")), QStringLiteral("Forget This Site…"), panel);
    layout->addWidget(forget, 0, Qt::AlignLeft);
    connect(forget, &QPushButton::clicked, this, [this, panel, site = summit::RegistrableDomain(site)] {
        panel->close();
        confirm("Forget " + site + "?",
            browser().forgetSiteText(site), "Forget", [site](bool forget) {
                if (forget)
                    browser().forgetSite(site);
            });
    });
    label(QStringLiteral("Changes apply as the page loads again."));
    show();
}

void BrowserWindow::showCertificate(Tab& tab)
{
    auto summary = browser().certificateSummary(tab);
    if (summary.heading.empty()) {
        showNotice(QStringLiteral("This page has no certificate."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Connection Security"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* heading = new QLabel(QString::fromStdString(summary.heading), &dialog);
    QFont font = heading->font();
    font.setBold(true);
    heading->setFont(font);
    layout->addWidget(heading);
    auto* text = new QPlainTextEdit(QString::fromStdString(summary.text), &dialog);
    text->setReadOnly(true);
    text->setMinimumSize(430, 260);
    layout->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(570, 410);
    dialog.exec();
}

} // namespace summit::kde
