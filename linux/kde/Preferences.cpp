// Summit for KDE: the parts of Preferences for Summit's privacy protections
// (#483), saved site permissions (#485), the proxy (#484), update checks
// (#481) and Clear History and Website Data.
#include "Announce.h"
#include "BrowserWindow.h"
#include "EntryProblem.h"
#include "core/SpaceLock.h"
#include "core/EntryProblems.h"
#include "common/Fingerprint.h"
#include "common/LiveFolders.h"
#include "common/OwnConnections.h"
#include "common/Passkeys.h"
#include "common/Passwords.h"
#include "common/Secrets.h"
#include "core/AutoFill.h"

#include "core/Address.h"
#include "core/ContentBlockerService.h"
#include "core/LogText.h"
#include "core/NetworkSettings.h"
#include "core/Profile.h"
#include "core/SinceLastVisit.h"

#include <QCheckBox>
#include <QIcon>
#include <QPixmap>
#include <QMessageBox>
#include "ConfirmLoss.h"
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QPointer>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QClipboard>
#include <QSpinBox>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QHBoxLayout>
#include <QStyle>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <ctime>
#include <thread>
#include <functional>
#include <memory>

using summit::desktop::Browser;

namespace summit::kde {

namespace {

QString qt(const std::string& text)
{
    return QString::fromStdString(text);
}

QCheckBox* flagBox(QWidget* parent, const char* text, const char* tip, bool summit::Profile::*field)
{
    auto* box = new QCheckBox(QString::fromUtf8(text), parent);
    if (tip)
        box->setToolTip(QString::fromUtf8(tip));
    box->setChecked(Browser::shared().profile().*field);
    QObject::connect(box, &QCheckBox::toggled, parent, [field](bool on) {
        Browser::shared().profile().*field = on;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    return box;
}

void fillPermissions(QTreeWidget* tree)
{
    tree->clear();
    for (const auto& saved : Browser::shared().savedPermissions()) {
        QString state = QString::fromUtf8(saved.allowed ? "Allowed" : "Blocked");
        if (saved.until)
            state += QStringLiteral(" until ")
                + QDateTime::fromSecsSinceEpoch(saved.until).toString(QStringLiteral("d MMM HH:mm"));
        auto* item = new QTreeWidgetItem(tree, { qt(saved.site), qt(summit::desktop::PermissionLabel(saved.permission)), state });
        item->setData(0, Qt::UserRole, qt(saved.permission));
        item->setData(1, Qt::UserRole, qt(saved.origin));
    }
    tree->resizeColumnToContents(0);
    tree->resizeColumnToContents(1);
}

// Certificate exceptions (#409, #483): what the warning's Continue accepted.
void fillCertificates(QTreeWidget* tree)
{
    tree->clear();
    for (const auto& certificate : Browser::shared().trustedCertificates()) {
        auto* item = new QTreeWidgetItem(tree, { qt(certificate.host),
            QDateTime::fromSecsSinceEpoch(certificate.added).toString(QStringLiteral("d MMM yyyy, HH:mm")),
            qt(certificate.subject.empty() ? certificate.sha256.substr(0, 16) + "…" : certificate.subject) });
        item->setData(0, Qt::UserRole, qt(certificate.sha256));
        item->setToolTip(2, QStringLiteral("SHA-256 ") + qt(certificate.sha256));
    }
}

// air/OS's vault::RunWhenAllowed (#421): where the fingerprint reader knows a
// finger, a dialog waits for one ("Touch the fingerprint reader to WHAT.")
// before done(true); without one, or within five minutes of the last, at
// once. Cancel, or a reader that did not confirm: done(false).
void ConfirmUser(QWidget* anchor, const std::string& what, std::function<void(bool allowed)> then)
{
    auto& reader = summit::desktop::Fingerprint::shared();
    if (!reader.confirmationNeeded()) {
        then(true);
        return;
    }
    auto* dialog = new QDialog(anchor->window());
    dialog->setWindowTitle(QStringLiteral("Confirm with Your Finger"));
    dialog->setObjectName(QStringLiteral("fingerprintConfirm"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(dialog);
    auto* row = new QHBoxLayout;
    auto* glyph = new QLabel(dialog);
    glyph->setPixmap(QIcon::fromTheme(QStringLiteral("fingerprint"), QIcon::fromTheme(QStringLiteral("auth-fingerprint-symbolic"))).pixmap(48, 48));
    row->addWidget(glyph);
    auto* text = new QLabel(QString::fromStdString("Touch the fingerprint reader to " + what + "."), dialog);
    text->setWordWrap(true);
    row->addWidget(text, 1);
    layout->addLayout(row);
    auto* status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    auto finished = std::make_shared<bool>(false);
    auto shared = std::make_shared<std::function<void(bool)>>(std::move(then));
    QObject::connect(dialog, &QDialog::finished, dialog, [finished, shared] {
        if (*finished)
            return;
        *finished = true;
        summit::desktop::Fingerprint::shared().stop();
        (*shared)(false);
    });
    QPointer<QDialog> guarded = dialog;
    QPointer<QLabel> statusGuard = status;
    QPointer<QWidget> anchorGuard = anchor;
    dialog->open();
    reader.confirmUser([statusGuard](const std::string& line) {
        if (statusGuard)
            statusGuard->setText(QString::fromStdString(line));
    }, [finished, guarded, anchorGuard, shared](bool confirmed) {
        if (*finished)
            return;
        *finished = true;
        if (guarded)
            guarded->close();
        if (!confirmed && anchorGuard)
            QMessageBox::information(anchorGuard->window(), QStringLiteral("Fingerprint"),
                QStringLiteral("The fingerprint reader did not confirm it."));
        (*shared)(confirmed);
    });
}

// Below a choice that clears form values, while they are synced (#1321).
void addFormsSyncedHint(QVBoxLayout* layout, QCheckBox* choice)
{
    const char* text = Browser::shared().formsSyncedText();
    if (!text)
        return;
    auto* style = choice->style();
    auto* hint = new QLabel(QString::fromUtf8(text), choice->parentWidget());
    hint->setWordWrap(true);
    hint->setContentsMargins(style->pixelMetric(QStyle::PM_IndicatorWidth) + style->pixelMetric(QStyle::PM_CheckBoxLabelSpacing), 0, 0, 0);
    layout->addWidget(hint);
    choice->setAccessibleDescription(hint->text());
}

} // namespace

QWidget* protectionPreferences(QWidget* parent)
{
    auto& browser = Browser::shared();
    auto& profile = browser.profile();
    auto* group = new QGroupBox(QStringLiteral("Protections"), parent);
    auto* form = new QFormLayout(group);
    auto* blocking = new QComboBox(group);
    blocking->addItems({ QStringLiteral("Off"), QStringLiteral("Standard"), QStringLiteral("Aggressive") });
    blocking->setCurrentIndex(profile.contentBlocking == "off" ? 0 : profile.contentBlocking == "aggressive" ? 2 : 1);
    blocking->setToolTip(browser.protections().blockerAvailable()
            ? QStringLiteral("Summit's lists (EasyList, EasyPrivacy, uBlock filters) stop trackers and ads, and hide cookie notices.")
            : QStringLiteral("Off: started with SUMMIT_CONTENT_BLOCKER=0."));
    QObject::connect(blocking, &QComboBox::currentIndexChanged, group, [](int index) {
        static const char* values[] = { "off", "standard", "aggressive" };
        Browser::shared().profile().contentBlocking = values[std::clamp(index, 0, 2)];
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Block trackers and ads:"), blocking);
    // Web fonts (#639): every site's default; the shield panel chooses for one.
    auto* fonts = new QComboBox(group);
    for (const auto& choice : summit::WebFontChoices()) {
        fonts->addItem(QString::fromUtf8(choice.label));
        if (profile.webFonts == choice.id)
            fonts->setCurrentIndex(fonts->count() - 1);
    }
    fonts->setToolTip(QStringLiteral("Blocked fonts save data on font-heavy sites; icons drawn with a font may show as boxes. "
                                     "The shield button chooses for one site."));
    QObject::connect(fonts, &QComboBox::currentIndexChanged, group, [](int index) {
        const auto& choices = summit::WebFontChoices();
        Browser::shared().profile().webFonts = choices[std::clamp<size_t>(size_t(std::max(index, 0)), 0, choices.size() - 1)].id;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Web fonts:"), fonts);
    addFilterListRows(form);
    // Click to load (#469): the blocker stops embedded players and posts
    // and the page shows a placeholder.
    auto* embeds = new QCheckBox(QStringLiteral("Click to load embedded videos and posts"), group);
    embeds->setToolTip(QStringLiteral("YouTube, Vimeo, X, Facebook, Instagram and TikTok players and posts load when you click their "
                                      "placeholder, so those sites do not learn which pages you read."));
    embeds->setChecked(summit::ContentBlockerService::Shared().SwitchOn("embeds"));
    QObject::connect(embeds, &QCheckBox::toggled, group, [](bool on) { summit::ContentBlockerService::Shared().SetSwitch("embeds", on); });
    form->addRow(embeds);
    form->addRow(flagBox(group, "Protect against fingerprinting",
        "Pages read canvas, WebGL and audio with a little noise, and see fewer details of this computer.",
        &summit::Profile::fingerprintingProtection));
    // Blend in (#472, as air/OS's).
    form->addRow(flagBox(group, "Blend in: tell protected sites this is Safari on a Mac",
        "Sites see US English and may expect Mac shortcuts, which Ctrl gives. Web calendars and clocks use the VPN or proxy "
        "exit time zone when known. Tor windows always use Blend in and UTC.",
        &summit::Profile::fingerprintingBlendIn));
    form->addRow(flagBox(group, "Remove tracking parameters from links", "On the way to another site, as in private windows.",
        &summit::Profile::removeTrackingParameters));
    form->addRow(flagBox(group, "Skip tracking redirects", "Links through known redirectors go straight to where they lead.",
        &summit::Profile::skipTrackingRedirects));
    // Bounce tracking (#326, #483).
    form->addRow(flagBox(group, "Forget sites that pages only bounce through",
        "Cookies and storage of a site you passed through without using it are removed an hour later.",
        &summit::Profile::forgetBounceTrackers));
    auto* gpc = new QCheckBox(QStringLiteral("Tell websites not to sell or share my data"), group);
    gpc->setToolTip(QStringLiteral("Global Privacy Control, for the pages loaded from now on."));
    gpc->setChecked(profile.network.gpc);
    QObject::connect(gpc, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().network.gpc = on;
        Browser::shared().saveSoon();
    });
    form->addRow(gpc);
    // My filters (#320): the rules Block Element… made, and the person's own.
    auto* editFilters = new QPushButton(QStringLiteral("Edit My Filters…"), group);
    editFilters->setToolTip(QStringLiteral("Your own rules, in the lists' syntax: Block Element… (the page's menu) adds them here."));
    QObject::connect(editFilters, &QPushButton::clicked, group, [group] {
        QDialog dialog(group);
        dialog.setWindowTitle(QStringLiteral("My Filters"));
        auto* layout = new QVBoxLayout(&dialog);
        auto* text = new QLabel(QStringLiteral("One rule per line, as in the block lists: example.com##.banner hides, ||ads.example^ blocks, @@ "
                                               "allows, ! is a comment."), &dialog);
        text->setWordWrap(true);
        layout->addWidget(text);
        auto* edit = new QPlainTextEdit(&dialog);
        edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        edit->setPlainText(QString::fromStdString(summit::ContentBlockerService::Shared().MyFilters()));
        edit->setMinimumSize(480, 240);
        layout->addWidget(edit);
        auto* note = new QLabel(&dialog);
        note->setWordWrap(true);
        layout->addWidget(note);
        auto check = [edit, note] {
            const auto problems = summit::ContentBlockerService::Problems(edit->toPlainText().toStdString());
            QStringList lines;
            for (size_t i = 0; i < problems.size() && i < 3; ++i)
                lines << QStringLiteral("Line %1: %2").arg(problems[i].first).arg(QString::fromStdString(problems[i].second));
            if (problems.size() > 3)
                lines << QStringLiteral("…and %1 more.").arg(problems.size() - 3);
            note->setText(lines.isEmpty() ? QStringLiteral("Saved rules apply from the next page load on.") : lines.join(QLatin1Char('\n')));
        };
        check();
        QObject::connect(edit, &QPlainTextEdit::textChanged, &dialog, check);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        if (dialog.exec() == QDialog::Accepted)
            summit::ContentBlockerService::Shared().SetMyFilters(edit->toPlainText().toStdString());
    });
    form->addRow(QStringLiteral("My filters:"), editFilters);
    // Safe Browsing (#150, #483): the switch, the lists' state, Update Now.
    auto* safe = new QCheckBox(QStringLiteral("Warn about fraudulent and malicious websites"), group);
    safe->setToolTip(QStringLiteral("Checked against block lists kept on this computer: the pages you visit are not sent anywhere."));
    safe->setChecked(browser.safeBrowsing().enabled());
    QObject::connect(safe, &QCheckBox::toggled, group, [](bool on) { Browser::shared().safeBrowsing().setEnabled(on); });
    form->addRow(safe);
    // HTTPS-Only (#343), for the pages loaded from now on; a site's own
    // choice is the shield's Only HTTPS. (HTTPS-First is always on: the
    // engine's, SUMMIT_HTTPS_FIRST=0 turns it off.)
    form->addRow(flagBox(group, "Always use HTTPS: warn before loading a page over http",
        "Turn it on or off for one site with the shield's Only HTTPS.", &summit::Profile::httpsOnly));
    // As air/OS's Preferences › Privacy (#416, #339).
    form->addRow(flagBox(group, "Preload pages and connect to sites ahead of time",
        "Faster pages; sites may see a connection for a page you never open. Always off in private windows and with Strict blocking.",
        &summit::Profile::preloadPages));
    // As Android's switch (#1058, #480).
    const auto found = browser.localAuthorityCount();
    form->addRow(flagBox(group, ("Trust certificate authorities added to this computer ("
            + (found ? std::to_string(found) + " found)" : std::string("none found)"))).c_str(),
        "For networks that inspect encrypted traffic, such as a company's, and for your own servers. Applies when Summit starts again.",
        &summit::Profile::trustLocalAuthorities));
    {
        auto* policy = new QComboBox(group);
        for (const auto& [id, name] : std::initializer_list<std::pair<const char*, const char*>> { { "default", "Every network connection" },
                 { "default_public_and_private_interfaces", "The main connection (recommended)" },
                 { "default_public_interface_only", "Only the public address" }, { "disable_non_proxied_udp", "Only through relay servers" } }) {
            policy->addItem(QString::fromUtf8(name), QString::fromUtf8(id));
            if (Browser::shared().profile().webrtcIPPolicy == id)
                policy->setCurrentIndex(policy->count() - 1);
        }
        policy->setToolTip(QStringLiteral("Calls and other WebRTC connections: which of this computer's addresses sites and "
            "the other side may learn. With a proxy, relay servers only."));
        QObject::connect(policy, &QComboBox::currentIndexChanged, policy, [policy](int) {
            Browser::shared().profile().webrtcIPPolicy = policy->currentData().toString().toStdString();
            Browser::shared().applySettings();
            Browser::shared().saveSoon();
        });
        form->addRow(QStringLiteral("WebRTC may use:"), policy);
    }
    auto* lists = new QWidget(group);
    auto* listsLayout = new QHBoxLayout(lists);
    listsLayout->setContentsMargins(0, 0, 0, 0);
    auto* listsState = new QLabel(lists);
    listsState->setWordWrap(true);
    auto* update = new QPushButton(QStringLiteral("Update Now"), lists);
    QObject::connect(update, &QPushButton::clicked, lists, [] { Browser::shared().safeBrowsing().updateNow(); });
    listsLayout->addWidget(listsState, 1);
    listsLayout->addWidget(update);
    auto refresh = [listsState, update] {
        const auto status = Browser::shared().safeBrowsing().status();
        listsState->setText(qt(summit::desktop::SafeBrowsing::describe(status)));
        update->setEnabled(!status.updating);
    };
    refresh();
    auto* timer = new QTimer(lists);
    QObject::connect(timer, &QTimer::timeout, lists, refresh);
    timer->start(2000);
    form->addRow(lists);
    auto* clear = new QPushButton(QStringLiteral("Clear History and Website Data…"), group);
    QObject::connect(clear, &QPushButton::clicked, group, [group] { showClearDataDialog(group->window()); });
    form->addRow(clear);
    form->setAlignment(clear, Qt::AlignLeft);
    // When Summit quits, clear (#328): the sites to keep (addSiteDataRows)
    // do not lose their cookies and data.
    auto* quit = new QWidget(group);
    auto* quitLayout = new QVBoxLayout(quit);
    quitLayout->setContentsMargins(0, 0, 0, 0);
    static const std::pair<const char*, const char*> kinds[] = { { "history", "Browsing history" },
        { "cookies", "Cookies and website data (not of the sites to keep)" }, { "cache", "Cached pages and images" },
        { "downloads", "The downloads list" } };
    for (const auto& [kind, title] : kinds) {
        auto* box = new QCheckBox(QString::fromUtf8(title), quit);
        box->setChecked(profile.clearOnQuit.contains(kind));
        const char* name = kind;
        QObject::connect(box, &QCheckBox::toggled, quit, [name](bool on) {
            auto& choices = Browser::shared().profile().clearOnQuit;
            if (on)
                choices.insert(name);
            else
                choices.erase(name);
            Browser::shared().saveSoon();
        });
        quitLayout->addWidget(box);
        if (strcmp(kind, "history"))
            continue;
        // Their own choice, off at first (#1321).
        auto* forms = new QCheckBox(QStringLiteral("Form values"), quit);
        forms->setChecked(profile.clearFormsOnQuit);
        QObject::connect(forms, &QCheckBox::toggled, quit, [](bool on) {
            Browser::shared().profile().clearFormsOnQuit = on;
            Browser::shared().saveSoon();
        });
        quitLayout->addWidget(forms);
        addFormsSyncedHint(quitLayout, forms);
    }
    form->addRow(QStringLiteral("When Summit quits, clear:"), quit);
    addSiteDataRows(form);
    // Private and Tor windows (#430), as air/OS's: locked or closed after
    // minutes without input.
    auto minutesBox = [group](std::vector<int> choices, int summit::Profile::*field) {
        auto* box = new QComboBox(group);
        for (int minutes : choices) {
            const QString label = !minutes ? QStringLiteral("Never")
                : minutes < 60 ? QStringLiteral("After %1 %2 without input").arg(minutes).arg(minutes == 1 ? QStringLiteral("minute") : QStringLiteral("minutes"))
                : QStringLiteral("After %1 %2 without input").arg(minutes / 60).arg(minutes == 60 ? QStringLiteral("hour") : QStringLiteral("hours"));
            box->addItem(label, minutes);
            if (minutes == Browser::shared().profile().*field)
                box->setCurrentIndex(box->count() - 1);
        }
        QObject::connect(box, &QComboBox::currentIndexChanged, box, [box, field](int) {
            Browser::shared().profile().*field = box->currentData().toInt();
            Browser::shared().saveSoon();
        });
        return box;
    };
    form->addRow(QStringLiteral("Lock private and Tor windows:"), minutesBox({ 0, 1, 5, 15, 30, 60 }, &summit::Profile::lockPrivateWindowsMinutes));
    auto* saver = new QCheckBox(QStringLiteral("Also when the screen saver starts"), group);
    saver->setChecked(profile.lockPrivateWindowsOnScreenSaver);
    QObject::connect(saver, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().lockPrivateWindowsOnScreenSaver = on;
        Browser::shared().saveSoon();
    });
    form->addRow(QString(), saver);
    form->addRow(QStringLiteral("Close private and Tor windows:"),
        minutesBox({ 0, 60, 2 * 60, 4 * 60, 8 * 60, 24 * 60 }, &summit::Profile::closePrivateWindowsMinutes));
    auto* lockHint = new QLabel(QStringLiteral("Locked windows are hidden and their media paused until unlocked; "
        "File › Lock Private Windows locks them at once."), group);
    lockHint->setWordWrap(true);
    form->addRow(QString(), lockHint);
    // Locked spaces (#1377).
    auto* spaces = new QComboBox(group);
    for (const int minutes : summit::spacelock::kMinutes) {
        spaces->addItem(!minutes ? QStringLiteral("Never") : QStringLiteral("After %1 without input").arg(minutes == 1 ? QStringLiteral("1 minute")
            : minutes == 60 ? QStringLiteral("1 hour") : QStringLiteral("%1 minutes").arg(minutes)), minutes);
        if (minutes == profile.spaceLocks.minutes)
            spaces->setCurrentIndex(spaces->count() - 1);
    }
    QObject::connect(spaces, &QComboBox::currentIndexChanged, spaces, [spaces](int) {
        Browser::shared().profile().spaceLocks.minutes = spaces->currentData().toInt();
        Browser::shared().scheduleSpaceLock();
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Lock spaces:"), spaces);
    auto* withScreen = new QCheckBox(QStringLiteral("Also with the screen"), group);
    withScreen->setChecked(profile.spaceLocks.withScreen);
    withScreen->setToolTip(QStringLiteral("A space’s menu gives it a lock. They are locked at each start, and show after your password or fingerprint."));
    QObject::connect(withScreen, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().spaceLocks.withScreen = on;
        Browser::shared().saveSoon();
    });
    form->addRow(QString(), withScreen);
    auto* never = new QLineEdit(qt(summit::desktop::SiteListText({ profile.neverSuggest.begin(), profile.neverSuggest.end() })), group);
    never->setPlaceholderText(QStringLiteral("example.com, music.example.org"));
    never->setToolTip(QStringLiteral("The address field doesn't offer or complete their pages. Their history and bookmarks stay. A site covers its subdomains."));
    QObject::connect(never, &QLineEdit::editingFinished, group, [never] {
        std::string wrong;
        const auto list = summit::desktop::ParseSiteList(never->text().toStdString(), &wrong);
        if (refuse(never, summit::desktop::SiteListProblem(wrong)))
            return;
        never->setText(qt(summit::desktop::SiteListText(list)));
        Browser::shared().profile().neverSuggest.clear();
        for (const auto& site : list)
            Browser::shared().profile().NeverSuggest(site);
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Sites never suggested:"), never);
    return group;
}

QCheckBox* automationBox(QWidget* parent)
{
    // As air/OS's (docs/linux.md "WebDriver").
    return flagBox(parent, "Allow remote automation (WebDriver) of this profile",
        "Without it, only a Summit started with --profile and another profile can be automated.", &summit::Profile::automationAllowed);
}

QCheckBox* developerModeBox(QWidget* parent)
{
    // #443: packages no store signed (a folder, a ZIP file, a package sent
    // by someone) install only with this on.
    return flagBox(parent, "Extension developer mode: install extensions no store has signed",
        "Install extensions that neither the Chrome Web Store nor Mozilla has signed. Only for extensions you trust.",
        &summit::Profile::extensionDeveloperMode);
}

QGroupBox* mcpGroup(QWidget* parent)
{
    auto& service = Browser::shared().mcp();
    auto* group = new QGroupBox(QStringLiteral("Debugging Tools (MCP Server)"), parent);
    auto* form = new QFormLayout(group);
    auto* text = new QLabel(service.fromEnvironment()
            ? QStringLiteral("Set by SUMMIT_MCP in the environment.")
            : QStringLiteral("Lets a debugging client such as Claude Code look inside Summit: its tabs and pages, processes and log. "
                             "Every window says so while it is on. Clients need the access token."),
        group);
    text->setWordWrap(true);
    form->addRow(text);
    auto* enabled = new QCheckBox(QStringLiteral("Let debugging tools connect to Summit"), group);
    enabled->setChecked(service.enabled());
    QObject::connect(enabled, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().mcpEnabled = on;
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    });
    form->addRow(enabled);
    auto* port = new QSpinBox(group);
    port->setRange(1024, 65535);
    port->setValue(service.port());
    QObject::connect(port, &QSpinBox::editingFinished, group, [port] {
        Browser::shared().profile().mcpPort = port->value();
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    });
    form->addRow(QStringLiteral("Port:"), port);
    auto* local = new QCheckBox(QStringLiteral("Only from this computer"), group);
    local->setToolTip(QStringLiteral("Off: every network interface, protected by the token."));
    local->setChecked(service.localOnly());
    QObject::connect(local, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().mcpLocalOnly = on;
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    });
    form->addRow(local);
    auto* privateWindows = new QCheckBox(QStringLiteral("Also in private windows"), group);
    privateWindows->setChecked(service.privateWindows());
    QObject::connect(privateWindows, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().mcpPrivateWindows = on;
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    });
    form->addRow(privateWindows);
    // Client approval (#648): a new client is asked about before it acts
    // (clients from other computers always are, unless allowed always).
    auto* ask = new QCheckBox(QStringLiteral("Ask before new MCP clients act"), group);
    ask->setToolTip(QStringLiteral("Allow Once, for 30 Minutes or Always. Clients from other computers are always asked about."));
    ask->setChecked(Browser::shared().profile().mcpAskClients);
    QObject::connect(ask, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().mcpAskClients = on;
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    });
    form->addRow(ask);
    auto* forget = new QPushButton(QStringLiteral("Forget Clients Allowed Always (%1)").arg(Browser::shared().profile().mcpApprovedClients.size()), group);
    forget->setEnabled(!Browser::shared().profile().mcpApprovedClients.empty());
    QObject::connect(forget, &QPushButton::clicked, group, [forget] {
        Browser::shared().profile().mcpApprovedClients.clear();
        summit::mcp::Clients::Shared().SetAlwaysApproved({});
        Browser::shared().saveSoon();
        forget->setText(QStringLiteral("Forget Clients Allowed Always (0)"));
        forget->setEnabled(false);
    });
    form->addRow(forget);
    form->setAlignment(forget, Qt::AlignLeft);
    for (QWidget* widget : std::initializer_list<QWidget*> { enabled, port, local, privateWindows, ask })
        widget->setEnabled(!service.fromEnvironment());
    auto* status = new QLabel(qt(service.status()), group);
    status->setWordWrap(true);
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* timer = new QTimer(status);
    QObject::connect(timer, &QTimer::timeout, status, [status] { status->setText(qt(Browser::shared().mcp().status())); });
    timer->start(1000);
    form->addRow(QStringLiteral("Status:"), status);
    auto* buttons = new QHBoxLayout;
    auto* copy = new QPushButton(QStringLiteral("Copy Client Configuration"), group);
    QObject::connect(copy, &QPushButton::clicked, group, [] {
        QGuiApplication::clipboard()->setText(qt(Browser::shared().mcp().clientConfiguration()));
    });
    auto* token = new QPushButton(QStringLiteral("New Access Token"), group);
    token->setToolTip(QStringLiteral("Clients with the old token can no longer connect."));
    token->setEnabled(!service.fromEnvironment());
    QObject::connect(token, &QPushButton::clicked, group, [group] {
        if (ConfirmLoss(group, QStringLiteral("New Access Token"),
                QStringLiteral("Make a new access token? Clients with the old one can no longer connect."), QStringLiteral("New Token")))
            Browser::shared().mcp().newToken();
    });
    buttons->addWidget(copy);
    buttons->addWidget(token);
    buttons->addStretch();
    form->addRow(buttons);
    return group;
}

QGroupBox* translationGroup(QWidget* parent)
{
    using summit::desktop::Translation;
    auto* group = new QGroupBox(QStringLiteral("Translation"), parent);
    auto* form = new QFormLayout(group);
    auto* text = new QLabel(QStringLiteral("Pages in other languages are translated on this computer; no text is sent anywhere. A "
                                           "language's files (20 to 40 MB) download the first time it is used."),
        group);
    text->setWordWrap(true);
    form->addRow(text);
    auto* target = new QComboBox(group);
    target->addItem(QStringLiteral("The System's Language"), QString());
    for (const auto& code : Translation::languages())
        target->addItem(qt(Translation::languageName(code)), qt(code));
    const int current = target->findData(qt(Browser::shared().profile().translation.target));
    target->setCurrentIndex(current < 0 ? 0 : current);
    QObject::connect(target, &QComboBox::currentIndexChanged, group, [target](int) {
        Browser::shared().profile().translation.target = target->currentData().toString().toStdString();
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Translate pages to:"), target);
    auto* offer = new QCheckBox(QStringLiteral("Offer to translate pages in other languages"), group);
    offer->setChecked(Browser::shared().profile().translation.offer);
    QObject::connect(offer, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().translation.offer = on;
        Browser::shared().saveSoon();
    });
    form->addRow(offer);
    auto* automatic = new QCheckBox(QStringLiteral("Translate automatically when Blend in is on"), group);
    automatic->setChecked(Browser::shared().profile().translation.autoBlendIn);
    QObject::connect(automatic, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().translation.autoBlendIn = on;
        Browser::shared().saveSoon();
    });
    form->addRow(automatic);
    auto* hint = new QLabel(QStringLiteral("Uses downloaded languages only. Use the Translate button to show the original or exclude a site."), group);
    hint->setWordWrap(true);
    form->addRow(hint);
    addTranslationRows(form);
    return group;
}

// Since Last Visit (docs/since-last-visit.md), as air/OS's Preferences ›
// Since Last Visit: the switch, the style, the gap that makes a new visit,
// how long pages are remembered (and Forget), and the sites where it is off.
QGroupBox* sinceLastVisitGroup(QWidget* parent)
{
    namespace slv = summit::sincelastvisit;
    using Choices = summit::SinceLastVisitPreferences;
    const auto& preferences = Browser::shared().profile().sinceLastVisit;
    auto* group = new QGroupBox(QStringLiteral("Since Last Visit"), parent);
    auto* form = new QFormLayout(group);
    auto* text = new QLabel(QStringLiteral("Right-click a page and choose Track Changes. When you come back to it, what is new or "
                                           "changed is marked, and you keep tracking it from there or stop. Not in private or Tor windows."),
        group);
    text->setWordWrap(true);
    form->addRow(text);
    auto* enabled = new QCheckBox(QStringLiteral("Offer Track Changes in the page menu"), group);
    enabled->setChecked(preferences.enabled);
    form->addRow(enabled);
    auto* style = new QComboBox(group);
    for (const auto& choice : slv::kStyles) {
        style->addItem(QString::fromUtf8(choice.label), QString::fromUtf8(choice.id));
        if (preferences.style == choice.id)
            style->setCurrentIndex(style->count() - 1);
    }
    QObject::connect(style, &QComboBox::currentIndexChanged, group, [style](int) {
        Browser::shared().profile().sinceLastVisit.style = style->currentData().toString().toStdString();
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Show changes:"), style);
    QObject::connect(enabled, &QCheckBox::toggled, group, [style](bool on) {
        Browser::shared().profile().sinceLastVisit.enabled = on;
        Browser::shared().saveSoon();
        style->setEnabled(on);
    });
    style->setEnabled(preferences.enabled);
    // The tracked pages (each can stop being tracked, or all of them).
    auto* pagesLabel = new QLabel(QStringLiteral("Tracked pages (only fingerprints of their paragraphs are kept, on this computer; "
                                                 "never the text):"), group);
    pagesLabel->setWordWrap(true);
    form->addRow(pagesLabel);
    auto* pages = new QListWidget(group);
    pages->setMaximumHeight(140);
    form->addRow(pages);
    auto* status = new QLabel(group);
    auto* stop = new QPushButton(QStringLiteral("Stop Tracking"), group);
    auto* stopAll = new QPushButton(QStringLiteral("Stop Tracking All…"), group);
    stop->setEnabled(false);
    stopAll->setEnabled(false);
    QPointer<QListWidget> list = pages;
    QPointer<QLabel> statusLabel = status;
    QPointer<QPushButton> stopAllButton = stopAll;
    auto fill = [list, statusLabel, stopAllButton] {
        Browser::shared().sinceLastVisit().pages([list, statusLabel, stopAllButton](std::vector<slv::Store::Page> tracked) {
            if (!list || !statusLabel || !stopAllButton)
                return;
            list->clear();
            for (const auto& page : tracked) {
                auto* item = new QListWidgetItem(qt(summit::desktop::SinceLastVisit::label(page.key)), list);
                item->setData(Qt::UserRole, qt(page.key));
                item->setToolTip(item->text());
            }
            statusLabel->setText(tracked.empty() ? QStringLiteral("No pages tracked")
                                                 : QStringLiteral("%1 %2 tracked").arg(tracked.size())
                                                       .arg(tracked.size() == 1 ? QStringLiteral("page") : QStringLiteral("pages")));
            stopAllButton->setEnabled(!tracked.empty());
        });
    };
    fill();
    QObject::connect(pages, &QListWidget::currentRowChanged, group, [stop](int row) { stop->setEnabled(row >= 0); });
    QObject::connect(stop, &QPushButton::clicked, group, [pages, fill] {
        if (!pages->currentItem())
            return;
        Browser::shared().sinceLastVisit().untrackKey(pages->currentItem()->data(Qt::UserRole).toString().toStdString(), fill);
    });
    QObject::connect(stopAll, &QPushButton::clicked, group, [group, fill] {
        if (!ConfirmLoss(group, QStringLiteral("Stop Tracking All"),
                QStringLiteral("Stop tracking changes on every page? What Summit kept of them is forgotten."), QStringLiteral("Stop Tracking All")))
            return;
        Browser::shared().sinceLastVisit().forgetAll();
        fill();
    });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status, 1);
    buttons->addWidget(stop);
    buttons->addWidget(stopAll);
    form->addRow(buttons);
    auto* keep = new QComboBox(group);
    for (int days : Choices::kKeepChoices) {
        keep->addItem(qt(slv::KeepLabel(days)), days);
        if (preferences.keepDays == days)
            keep->setCurrentIndex(keep->count() - 1);
    }
    QObject::connect(keep, &QComboBox::currentIndexChanged, group, [keep, fill](int) {
        const int days = keep->currentData().toInt();
        Browser::shared().profile().sinceLastVisit.keepDays = days;
        Browser::shared().saveSoon();
        // Pages not visited for longer than the new setting go now.
        if (days > 0)
            Browser::shared().sinceLastVisit().prune(days, fill);
    });
    keep->setToolTip(QStringLiteral("Clearing history or a site's cookies and data also stops tracking its pages."));
    form->addRow(QStringLiteral("Stop tracking pages not visited for:"), keep);
    return group;
}

// Preferences › General › Energy (#626, #640), as air/OS's.
QGroupBox* energyGroup(QWidget* parent)
{
    namespace energy = summit::energy;
    const auto& profile = Browser::shared().profile();
    auto* group = new QGroupBox(QStringLiteral("Energy"), parent);
    auto* form = new QFormLayout(group);
    auto* text = new QLabel(QStringLiteral("While Energy Saver saves, pages' animations run at 30 frames a second, background work waits "
                                           "longer, and tabs you don't use are unloaded (they load again when you select them)."),
        group);
    text->setWordWrap(true);
    form->addRow(text);
    auto* mode = new QComboBox(group);
    const std::string current = energy::ModeName(energy::ParseMode(profile.energySaver));
    for (const auto& choice : summit::desktop::kEnergyModes) {
        mode->addItem(QString::fromUtf8(choice.label), QString::fromUtf8(choice.id));
        if (current == choice.id)
            mode->setCurrentIndex(mode->count() - 1);
    }
    mode->setToolTip(QStringLiteral("On battery: also when the system's power saver is on."));
    QObject::connect(mode, &QComboBox::currentIndexChanged, group, [mode](int) {
        Browser::shared().profile().energySaver = mode->currentData().toString().toStdString();
        Browser::shared().energySettingsChanged();
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Energy Saver:"), mode);
    auto* unload = new QComboBox(group);
    for (int minutes : energy::UnloadChoices()) {
        unload->addItem(qt(energy::UnloadLabel(minutes)), minutes);
        if (profile.unloadUnusedMinutes == minutes)
            unload->setCurrentIndex(unload->count() - 1);
    }
    // A value from elsewhere (sync, an edited profile) shows as itself.
    if (unload->findData(profile.unloadUnusedMinutes) < 0) {
        unload->addItem(qt(energy::UnloadLabel(profile.unloadUnusedMinutes)), profile.unloadUnusedMinutes);
        unload->setCurrentIndex(unload->count() - 1);
    }
    unload->setToolTip(QStringLiteral("Not tabs on screen, playing sound, using the camera, microphone or screen, downloading, "
                                      "with a changed form or a form's answer."));
    QObject::connect(unload, &QComboBox::currentIndexChanged, group, [unload](int) {
        Browser::shared().profile().unloadUnusedMinutes = unload->currentData().toInt();
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("While saving, unload tabs not used for:"), unload);
    addMemorySaverRow(form, group);
    auto* sites = new QLineEdit(qt(summit::desktop::SiteListText(profile.keepAwakeSites)), group);
    sites->setPlaceholderText(QStringLiteral("example.com, music.example.org"));
    sites->setToolTip(QStringLiteral("Never unloaded by Energy Saver or Memory Saver nor warned about. A site covers its subdomains."));
    QObject::connect(sites, &QLineEdit::editingFinished, group, [sites] {
        std::string wrong;
        auto list = summit::desktop::ParseSiteList(sites->text().toStdString(), &wrong);
        if (refuse(sites, summit::desktop::SiteListProblem(wrong)))
            return;
        sites->setText(qt(summit::desktop::SiteListText(list)));
        Browser::shared().profile().keepAwakeSites = std::move(list);
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Keep these sites awake:"), sites);
    auto* warnings = new QCheckBox(QStringLiteral("Warn about background tabs that use a lot of power"), group);
    warnings->setToolTip(QStringLiteral("A hidden tab using most of a processor core for two minutes."));
    warnings->setChecked(profile.busyTabWarnings);
    QObject::connect(warnings, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().busyTabWarnings = on;
        Browser::shared().saveSoon();
    });
    form->addRow(warnings);
    return group;
}

QGroupBox* webAppsGroup(QWidget* parent)
{
    auto* group = new QGroupBox(QStringLiteral("Web Apps"), parent);
    auto* layout = new QVBoxLayout(group);
    auto* list = new QListWidget(group);
    list->setMaximumHeight(120);
    auto fill = [list] {
        list->clear();
        for (const auto& app : Browser::shared().webApps().apps()) {
            auto* item = new QListWidgetItem(qt(app.name) + QStringLiteral(" — ") + qt(app.startURL), list);
            item->setData(Qt::UserRole, qt(app.id));
        }
        if (!list->count())
            list->addItem(QStringLiteral("No website is installed as an app (File › Install as App…)"));
    };
    fill();
    layout->addWidget(list);
    auto* remove = new QPushButton(QStringLiteral("Remove"), group);
    remove->setToolTip(QStringLiteral("Removes the app's launcher; the site's data stays."));
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(remove);
    layout->addLayout(buttons);
    QObject::connect(remove, &QPushButton::clicked, group, [list, fill] {
        for (auto* item : list->selectedItems()) {
            const auto id = item->data(Qt::UserRole).toString().toStdString();
            if (!id.empty())
                Browser::shared().webApps().remove(id);
        }
        fill();
    });
    return group;
}

QGroupBox* profilesGroup(QWidget* parent)
{
    auto* group = new QGroupBox(QStringLiteral("Profiles"), parent);
    auto* layout = new QVBoxLayout(group);
    auto* text = new QLabel(QStringLiteral("Each profile has its own history, bookmarks, settings, extensions, cookies and website data, "
                                           "in windows of its own (File › Profiles › New Profile… makes one)."),
        group);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* list = new QListWidget(group);
    list->setMaximumHeight(110);
    auto fill = [list] {
        list->clear();
        for (const auto& entry : Browser::shared().profiles().entries) {
            const bool mine = entry.id == summit::desktop::CurrentProfileID();
            const auto& color = summit::FindProfileColor(entry.color);
            QPixmap swatch(14, 14);
            swatch.fill(QColor(color.red, color.green, color.blue));
            auto* item = new QListWidgetItem(QIcon(swatch), qt(entry.name + (mine ? " (this window's)" : "")), list);
            item->setData(Qt::UserRole, qt(entry.id));
        }
    };
    fill();
    layout->addWidget(list);
    auto* buttons = new QHBoxLayout;
    auto* open = new QPushButton(QStringLiteral("Open"), group);
    auto* remove = new QPushButton(QStringLiteral("Delete…"), group);
    buttons->addStretch();
    buttons->addWidget(open);
    buttons->addWidget(remove);
    layout->addLayout(buttons);
    QObject::connect(open, &QPushButton::clicked, group, [list] {
        if (auto* item = list->currentItem())
            Browser::shared().openProfile(item->data(Qt::UserRole).toString().toStdString());
    });
    QObject::connect(remove, &QPushButton::clicked, group, [group, list, fill] {
        auto* item = list->currentItem();
        if (!item)
            return;
        const auto id = item->data(Qt::UserRole).toString().toStdString();
        const auto* entry = Browser::shared().profiles().Find(id);
        if (!entry)
            return;
        if (!ConfirmLoss(group, QStringLiteral("Delete Profile"),
                QStringLiteral("Delete the profile “%1”?\n\nIts history, bookmarks, cookies, website data, extensions and settings go to the Trash.")
                    .arg(qt(entry->name)), QStringLiteral("Delete Profile")))
            return;
        if (auto error = Browser::shared().deleteProfile(id); !error.empty())
            QMessageBox::warning(group, QStringLiteral("Delete Profile"), qt(error));
        fill();
    });
    return group;
}

// Preferences › Privacy › Summit's Own Connections (#417), as air/OS's: the
// master switch and a switch for each (#625); a connection a new version
// added waits for Allow or Keep Off.
QGroupBox* ownConnectionsGroup(QWidget* parent)
{
    auto* group = new QGroupBox(QStringLiteral("Summit's Own Connections"), parent);
    auto* layout = new QVBoxLayout(group);
    auto* hint = new QLabel(QStringLiteral("Requests Summit makes by itself, not for a page you opened. None carries an "
        "install id or usage data; all use a generic user agent and your proxy."), group);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto save = [] {
        auto& browser = Browser::shared();
        summit::SetOwnConnectionChoices(browser.profile().services);
        browser.saveSoon();
        browser.liveFolders().changed(); // They say when they are off.
    };
    const auto& choices = Browser::shared().profile().services;
    auto* master = new QCheckBox(QStringLiteral("Let Summit make its own connections"), group);
    master->setObjectName(QStringLiteral("ownConnectionsEnabled"));
    master->setToolTip(QStringLiteral("Off: Summit contacts nothing by itself, only the sites you open and the connections "
                                      "you set up (secure DNS, Sync, Tor)."));
    master->setChecked(choices.enabled);
    QObject::connect(master, &QCheckBox::toggled, group, [save](bool on) {
        Browser::shared().profile().services.enabled = on;
        save();
    });
    layout->addWidget(master);
    std::vector<std::pair<std::string, QCheckBox*>> boxes;
    auto* list = new QWidget(group);
    list->setObjectName(QStringLiteral("ownConnections"));
    auto* rows = new QVBoxLayout(list);
    rows->setContentsMargins(18, 0, 0, 0);
    for (const auto& connection : summit::desktop::OwnConnections()) {
        QString text = QStringLiteral("To: %1<br>When: %2").arg(QString::fromUtf8(connection.destination).toHtmlEscaped(),
            QString::fromUtf8(connection.when).toHtmlEscaped());
        if (connection.switchable) {
            auto* box = new QCheckBox(QString::fromUtf8(connection.name), list);
            box->setObjectName(QStringLiteral("ownConnection-") + QString::fromUtf8(connection.id));
            box->setChecked(summit::OwnConnectionAllowed(choices, connection.id));
            box->setEnabled(choices.enabled);
            QObject::connect(master, &QCheckBox::toggled, box, &QWidget::setEnabled);
            const std::string id = connection.id;
            QObject::connect(box, &QCheckBox::clicked, box, [id, save](bool on) {
                summit::SetOwnConnectionOn(Browser::shared().profile().services, id, on);
                save();
            });
            boxes.emplace_back(connection.id, box);
            rows->addWidget(box);
            text += QStringLiteral("<br>Off: %1").arg(QString::fromUtf8(connection.whenOff).toHtmlEscaped());
            if (*connection.control)
                text += QStringLiteral("<br>Also turned off by: %1").arg(QString::fromUtf8(connection.control).toHtmlEscaped());
        } else {
            auto* name = new QLabel(QStringLiteral("<b>%1</b>").arg(QString::fromUtf8(connection.name).toHtmlEscaped()), list);
            rows->addWidget(name);
            text += QStringLiteral("<br>Turned off by: %1").arg(QString::fromUtf8(connection.control).toHtmlEscaped());
        }
        auto* details = new QLabel(text, list);
        details->setTextFormat(Qt::RichText);
        details->setWordWrap(true);
        details->setContentsMargins(24, 0, 0, 6);
        details->setTextInteractionFlags(Qt::TextSelectableByMouse);
        rows->addWidget(details);
    }
    if (const auto pending = summit::PendingOwnConnections(choices); !pending.empty()) {
        auto* row = new QWidget(group);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        auto* text = new QLabel(QString::fromUtf8(summit::OwnConnectionsNotice(pending)), row);
        text->setWordWrap(true);
        line->addWidget(text, 1);
        for (const bool allow : { false, true }) {
            auto* button = new QPushButton(allow ? QStringLiteral("Allow") : QStringLiteral("Keep Off"), row);
            QObject::connect(button, &QPushButton::clicked, row, [row, allow, save, boxes] {
                auto& services = Browser::shared().profile().services;
                summit::AnswerPendingOwnConnections(services, allow);
                save();
                for (const auto& [id, box] : boxes)
                    box->setChecked(summit::OwnConnectionAllowed(services, id));
                row->hide();
            });
            line->addWidget(button);
        }
        layout->addWidget(row);
    }
    list->setVisible(false);
    auto* show = new QPushButton(QStringLiteral("Show What Summit Connects To"), group);
    show->setCheckable(true);
    QObject::connect(show, &QPushButton::toggled, list, [list, show](bool on) {
        list->setVisible(on);
        show->setText(on ? QStringLiteral("Hide the List") : QStringLiteral("Show What Summit Connects To"));
    });
    auto* row = new QHBoxLayout;
    row->addWidget(show);
    row->addStretch(1);
    layout->addLayout(row);
    layout->addWidget(list);
    return group;
}

// Preferences › Privacy › Tor (#556): bridges for Tor windows.
QGroupBox* torGroup(QWidget* parent)
{
    auto& browser = Browser::shared();
    auto* group = new QGroupBox(QStringLiteral("Tor"), parent);
    auto* form = new QFormLayout(group);
    auto* about = new QLabel(QStringLiteral("Private windows with Tor (File › New Private Window with Tor) send every page through "
        "Summit's own tor. Where Tor is blocked, a bridge reaches it. Changing the bridges restarts tor if Tor windows are open."), group);
    about->setWordWrap(true);
    form->addRow(about);
    auto* bridges = new QComboBox(group);
    for (const auto& choice : summit::tor::BridgeChoices()) {
        bridges->addItem(QString::fromUtf8(choice.label), QString::fromUtf8(choice.id));
        if (browser.torSettings().bridges == choice.id)
            bridges->setCurrentIndex(bridges->count() - 1);
    }
    form->addRow(QStringLiteral("Bridges:"), bridges);
    auto* lines = new QPlainTextEdit(QString::fromStdString(browser.torSettings().customBridges), group);
    lines->setPlaceholderText(QStringLiteral("Bridge lines from bridges.torproject.org, one a line"));
    lines->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    lines->setMaximumHeight(110);
    auto* check = new QLabel(group);
    check->setWordWrap(true);
    auto describe = [check](const std::string& text) {
        std::vector<std::string> errors;
        auto parsed = summit::tor::ParseBridgeLines(text, &errors);
        check->setText(QString::fromStdString(errors.empty() ? (parsed.empty() ? std::string("No bridges entered.")
            : std::to_string(parsed.size()) + (parsed.size() == 1 ? " bridge." : " bridges.")) : errors.front()));
    };
    describe(browser.torSettings().customBridges);
    form->addRow(QStringLiteral("Your bridges:"), lines);
    form->addRow(QString(), check);
    auto showLines = [form, lines, check](bool on) {
        form->setRowVisible(lines, on);
        form->setRowVisible(check, on);
    };
    showLines(browser.torSettings().bridges == "custom");
    QObject::connect(bridges, &QComboBox::currentIndexChanged, group, [bridges, showLines](int) {
        auto settings = Browser::shared().torSettings();
        settings.bridges = bridges->currentData().toString().toStdString();
        showLines(settings.bridges == "custom");
        Browser::shared().setTorSettings(settings);
    });
    QObject::connect(lines, &QPlainTextEdit::textChanged, group, [lines, describe] {
        auto settings = Browser::shared().torSettings();
        settings.customBridges = lines->toPlainText().toStdString();
        describe(settings.customBridges);
        Browser::shared().setTorSettings(settings);
    });
    auto* onion = new QCheckBox(QStringLiteral("Open sites' .onion addresses automatically in Tor windows"), group);
    onion->setChecked(browser.torSettings().openOnionAutomatically);
    QObject::connect(onion, &QCheckBox::toggled, group, [](bool on) {
        auto settings = Browser::shared().torSettings();
        settings.openOnionAutomatically = on;
        Browser::shared().setTorSettings(settings);
    });
    form->addRow(onion);
    const std::string tor = summit::desktop::TorService::torProgram();
    const std::string transport = summit::desktop::TorService::transportProgram();
    auto* program = new QLabel(QString::fromStdString(tor.empty()
        ? "Not installed: install your distribution's tor package (sudo apt install tor, sudo dnf install tor)."
        : tor + (transport.empty() ? " (no lyrebird or obfs4proxy: bridges with a transport need one)" : ", transports: " + transport)), group);
    program->setWordWrap(true);
    form->addRow(QStringLiteral("tor:"), program);
    return group;
}

// Preferences › Privacy › Passwords, as air/OS's (Preferences › Browsing ›
// Passwords): the switch, the saved accounts (Show, Remove), Import, Export,
// Check Passwords, and the sites saving was refused for.
QGroupBox* passwordsGroup(QWidget* parent)
{
    auto& profile = Browser::shared().profile();
    auto* group = new QGroupBox(QStringLiteral("Passwords"), parent);
    auto* layout = new QVBoxLayout(group);
    auto* text = new QLabel(QStringLiteral("Saved in the desktop's keyring (KWallet, GNOME Keyring), encrypted and unlocked with your "
                                           "login. Private windows fill in but never save."),
        group);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* offer = new QCheckBox(QStringLiteral("Offer to save passwords after you sign in to a site"), group);
    offer->setChecked(profile.savePasswords);
    QObject::connect(offer, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().savePasswords = on;
        Browser::shared().saveSoon();
    });
    layout->addWidget(offer);
    auto* suggest = new QCheckBox(QStringLiteral("Suggest strong passwords for new accounts"), group);
    suggest->setToolTip(QStringLiteral("At the key in the address field, when you make an account or change a password; saved when you send the form."));
    suggest->setChecked(profile.suggestPasswords);
    QObject::connect(suggest, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().suggestPasswords = on;
        Browser::shared().saveSoon();
    });
    layout->addWidget(suggest);
    auto* tree = new QTreeWidget(group);
    tree->setObjectName(QStringLiteral("savedPasswords"));
    tree->setHeaderLabels({ QStringLiteral("Site"), QStringLiteral("Account") });
    tree->setRootIsDecorated(false);
    tree->setMinimumHeight(110);
    tree->setMaximumHeight(180);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addWidget(tree);
    auto* buttons = new QHBoxLayout;
    auto* importButton = new QPushButton(QStringLiteral("Import…"), group);
    auto* exportButton = new QPushButton(QStringLiteral("Export…"), group);
    auto* check = new QPushButton(QStringLiteral("Check Passwords…"), group);
    auto* show = new QPushButton(QStringLiteral("Show Password…"), group);
    auto* remove = new QPushButton(QStringLiteral("Remove"), group);
    show->setEnabled(false);
    remove->setEnabled(false);
    // The selected account's buttons, then the list's: two rows, so that a
    // narrow window keeps them all in sight.
    buttons->addWidget(show);
    buttons->addWidget(remove);
    buttons->addStretch();
    layout->addLayout(buttons);
    auto* listButtons = new QHBoxLayout;
    for (auto* button : { importButton, exportButton, check })
        listButtons->addWidget(button);
    listButtons->addStretch();
    layout->addLayout(listButtons);

    // Rows: data 0 = origin, 1 = user; never-saved sites have kind "never".
    auto fill = std::make_shared<std::function<void()>>();
    *fill = [tree, show, remove] {
        QPointer<QTreeWidget> guard(tree);
        summit::desktop::ListFormLogins([guard, show, remove](std::vector<summit::desktop::SavedFormLogin> logins, bool available) {
            if (!guard)
                return;
            guard->clear();
            show->setEnabled(false);
            remove->setEnabled(false);
            if (!available) {
                auto* item = new QTreeWidgetItem(guard, { QStringLiteral("No keyring: Summit could not reach the Secret Service") });
                item->setFlags(Qt::NoItemFlags);
            } else if (logins.empty()) {
                auto* item = new QTreeWidgetItem(guard, { QStringLiteral("No password is saved") });
                item->setFlags(Qt::NoItemFlags);
                item->setData(0, Qt::UserRole + 1, QStringLiteral("empty"));
            }
            for (auto& login : logins) {
                auto* item = new QTreeWidgetItem(guard, { qt(login.origin), login.user.empty() ? QStringLiteral("(no user name)") : qt(login.user) });
                item->setData(0, Qt::UserRole, qt(login.origin));
                item->setData(1, Qt::UserRole, qt(login.user));
                std::fill(login.password.begin(), login.password.end(), '\0');
            }
            for (const auto& origin : Browser::shared().profile().passwordNever) {
                auto* item = new QTreeWidgetItem(guard, { qt(origin), QStringLiteral("Never saved") });
                item->setData(0, Qt::UserRole, qt(origin));
                item->setData(0, Qt::UserRole + 1, QStringLiteral("never"));
            }
            // The passkeys Summit made (#111): Remove only (a passkey has
            // nothing to show).
            summit::desktop::Passkeys::list([guard](std::vector<summit::desktop::Passkeys::Saved> passkeys, bool) {
                if (!guard || passkeys.empty())
                    return;
                for (int i = guard->topLevelItemCount() - 1; i >= 0; --i) {
                    if (guard->topLevelItem(i)->data(0, Qt::UserRole + 1).toString() == QStringLiteral("empty"))
                        delete guard->takeTopLevelItem(i);
                }
                for (const auto& passkey : passkeys) {
                    const std::string user = passkey.user.empty() ? passkey.displayName : passkey.user;
                    auto* item = new QTreeWidgetItem(guard, { qt(passkey.site), QStringLiteral("Passkey: %1").arg(
                        user.empty() ? QStringLiteral("(no user name)") : qt(user)) });
                    item->setData(0, Qt::UserRole, qt(passkey.site));
                    item->setData(1, Qt::UserRole, qt(passkey.credential));
                    item->setData(0, Qt::UserRole + 1, QStringLiteral("passkey"));
                }
            });
        });
    };
    (*fill)();
    QObject::connect(tree, &QTreeWidget::itemSelectionChanged, group, [tree, show, remove] {
        auto* item = tree->currentItem();
        const bool any = item && !item->data(0, Qt::UserRole).toString().isEmpty();
        const QString kind = any ? item->data(0, Qt::UserRole + 1).toString() : QString();
        show->setEnabled(any && kind != QStringLiteral("never") && kind != QStringLiteral("passkey"));
        remove->setEnabled(any);
    });
    QObject::connect(show, &QPushButton::clicked, group, [tree, group] {
        auto* item = tree->currentItem();
        if (!item)
            return;
        const std::string origin = item->data(0, Qt::UserRole).toString().toStdString();
        const std::string user = item->data(1, Qt::UserRole).toString().toStdString();
        QPointer<QGroupBox> guard(group);
        ConfirmUser(group, "show the password", [guard, origin, user](bool allowed) {
        if (!allowed)
            return;
        summit::desktop::LookUpFormLogins(origin, [guard, origin, user](std::vector<summit::desktop::FormLogin> logins, bool) {
            for (auto& login : logins) {
                if (guard && login.user == user) {
                    auto* box = new QMessageBox(QMessageBox::Information, QStringLiteral("Saved Password"),
                        QStringLiteral("Site: %1\nAccount: %2\nPassword: %3").arg(qt(origin), user.empty() ? QStringLiteral("(none)") : qt(user), qt(login.password)),
                        QMessageBox::Close, guard->window());
                    box->setObjectName(QStringLiteral("savedPassword"));
                    box->setAttribute(Qt::WA_DeleteOnClose);
                    box->open();
                }
                std::fill(login.password.begin(), login.password.end(), '\0');
            }
        });
        });
    });
    QObject::connect(remove, &QPushButton::clicked, group, [tree, remove, fill] {
        auto* item = tree->currentItem();
        if (!item)
            return;
        const std::string origin = item->data(0, Qt::UserRole).toString().toStdString();
        if (item->data(0, Qt::UserRole + 1).toString() == QStringLiteral("never")) {
            Browser::shared().profile().passwordNever.erase(origin);
            Browser::shared().saveSoon();
            (*fill)();
            return;
        }
        remove->setEnabled(false);
        QPointer<QTreeWidget> guard(tree);
        if (item->data(0, Qt::UserRole + 1).toString() == QStringLiteral("passkey")) {
            if (!ConfirmLoss(tree->window(), QStringLiteral("Remove Passkey"),
                    QStringLiteral("Remove the passkey for %1? You can no longer sign in to the site with it.").arg(qt(origin)), QStringLiteral("Remove Passkey"))) {
                if (guard)
                    remove->setEnabled(true);
                return;
            }
            summit::desktop::Passkeys::remove(origin, item->data(1, Qt::UserRole).toString().toStdString(), [guard, fill](bool) {
                if (guard)
                    (*fill)();
            });
            return;
        }
        const std::string user = item->data(1, Qt::UserRole).toString().toStdString();
        if (!ConfirmLoss(tree->window(), QStringLiteral("Remove Password"),
                (user.empty() ? QStringLiteral("Remove the saved password for %1?").arg(qt(origin))
                              : QStringLiteral("Remove the saved password of %1 for %2?").arg(qt(user), qt(origin))), QStringLiteral("Remove Password"))) {
            if (guard)
                remove->setEnabled(true);
            return;
        }
        summit::desktop::RemoveFormLogin(origin, user, [guard, fill] {
            if (guard)
                (*fill)();
        });
    });
    auto tell = [](QPointer<QGroupBox> guard, const char* title) {
        return [guard, title](std::string text) {
            if (!guard)
                return;
            auto* box = new QMessageBox(QMessageBox::Information, QString::fromUtf8(title), qt(text), QMessageBox::Close, guard->window());
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->open();
        };
    };
    QObject::connect(importButton, &QPushButton::clicked, group, [group, fill, tell] {
        const QString path = QFileDialog::getOpenFileName(group->window(), QStringLiteral("Import Passwords (CSV)"), QString(),
            QStringLiteral("CSV files (*.csv);;All files (*)"));
        if (path.isEmpty())
            return;
        auto report = tell(QPointer<QGroupBox>(group), "Passwords");
        QPointer<QGroupBox> guard(group);
        summit::desktop::ImportPasswords(path.toStdString(), [report, guard, fill](std::string text) {
            report(text);
            if (guard)
                (*fill)();
        });
    });
    QObject::connect(exportButton, &QPushButton::clicked, group, [group, tell] {
        // Warned before anything is written (#421).
        const auto answer = QMessageBox::warning(group->window(), QStringLiteral("Export Passwords"),
            QStringLiteral("The file will hold your saved passwords unencrypted: anyone and any program that can read it gets "
                           "them. Keep it safe, and delete it when you no longer need it."),
            QMessageBox::Cancel | QMessageBox::Save, QMessageBox::Cancel);
        if (answer != QMessageBox::Save)
            return;
        QPointer<QGroupBox> guard(group);
        ConfirmUser(group, "export the passwords", [guard, tell](bool allowed) {
            if (!guard || !allowed)
                return;
            const QString path = QFileDialog::getSaveFileName(guard->window(), QStringLiteral("Export Passwords"),
                QDir::home().filePath(QStringLiteral("Summit passwords.csv")), QStringLiteral("CSV files (*.csv)"));
            if (!path.isEmpty())
                summit::desktop::ExportPasswords(path.toStdString(), tell(guard, "Passwords"));
        });
    });
    QObject::connect(check, &QPushButton::clicked, group, [group, tell] {
        QMessageBox box(QMessageBox::Question, QStringLiteral("Check Passwords"),
            QStringLiteral("Summit looks for weak and reused passwords on this computer.\n\nIt can also check them against "
                           "passwords known from data breaches with Have I Been Pwned (haveibeenpwned.com): only the first 5 "
                           "characters of each password's SHA-1 hash are sent, never the password or the site."),
            QMessageBox::NoButton, group->window());
        auto* here = box.addButton(QStringLiteral("Check Here Only"), QMessageBox::AcceptRole);
        auto* breaches = box.addButton(QStringLiteral("Also Check Breaches"), QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() != here && box.clickedButton() != breaches)
            return;
        summit::desktop::CheckPasswords(box.clickedButton() == breaches, tell(QPointer<QGroupBox>(group), "Check Passwords"));
    });
    return group;
}

QGroupBox* autoFillGroup(QWidget* parent)
{
    auto& profile = Browser::shared().profile();
    auto* group = new QGroupBox(QStringLiteral("AutoFill"), parent);
    auto* layout = new QVBoxLayout(group);
    auto* text = new QLabel(QStringLiteral("Fields of a form list what fits them, in Summit's own list, which the page cannot read; "
                                           "only what you choose goes to the page. Private windows fill in but never save."),
        group);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* addresses = new QCheckBox(QStringLiteral("Fill in addresses (names, addresses, e-mail addresses, telephone numbers)"), group);
    addresses->setChecked(profile.autoFill);
    QObject::connect(addresses, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().autoFill = on;
        Browser::shared().saveSoon();
    });
    layout->addWidget(addresses);
    auto* history = new QCheckBox(QStringLiteral("Remember what you type into forms (never passwords or card numbers)"), group);
    history->setChecked(profile.formHistory);
    QObject::connect(history, &QCheckBox::toggled, group, [](bool on) {
        Browser::shared().profile().formHistory = on;
        Browser::shared().saveSoon();
    });
    layout->addWidget(history);
    // As air/OS's Preferences › Browsing › Context Menu (#638).
    layout->addWidget(flagBox(group, "Shift+right-click shows Summit's menu, even where a page replaces it",
        "The page does not see that click. Force Paste in a field's menu pastes where a page blocks pasting.", &summit::Profile::shiftContextMenu));
    auto* list = new QListWidget(group);
    list->setMaximumHeight(110);
    auto fill = [list] {
        list->clear();
        for (const auto& address : Browser::shared().profile().autoFillAddresses) {
            std::string name = summit::autofill::AddressName(address), summary = summit::autofill::AddressSummary(address);
            auto* item = new QListWidgetItem(qt(name.empty() ? summary : name + " — " + summary), list);
            item->setData(Qt::UserRole, qt(address.id));
        }
        if (!list->count())
            list->addItem(QStringLiteral("No address is saved: sending a form with a new address offers to save it."));
    };
    fill();
    layout->addWidget(list);
    auto* buttons = new QHBoxLayout;
    const auto count = Browser::shared().formHistoryCount();
    auto* clear = new QPushButton(QStringLiteral("Clear Form History (%1)").arg(count), group);
    clear->setEnabled(count > 0);
    QObject::connect(clear, &QPushButton::clicked, group, [clear, group] {
        if (!ConfirmLoss(group, QStringLiteral("Clear Form History"),
                QStringLiteral("Clear everything Summit remembers of what you typed into forms?"), QStringLiteral("Clear Form History")))
            return;
        Browser::shared().clearFormHistory();
        clear->setText(QStringLiteral("Clear Form History (0)"));
        clear->setEnabled(false);
    });
    auto* remove = new QPushButton(QStringLiteral("Remove Address"), group);
    QObject::connect(remove, &QPushButton::clicked, group, [list, fill] {
        for (auto* item : list->selectedItems()) {
            const auto id = item->data(Qt::UserRole).toString().toStdString();
            if (!id.empty())
                std::erase_if(Browser::shared().profile().autoFillAddresses, [&](const summit::AutoFillAddress& saved) { return saved.id == id; });
        }
        Browser::shared().saveSoon();
        fill();
    });
    buttons->addWidget(clear);
    buttons->addStretch();
    buttons->addWidget(remove);
    layout->addLayout(buttons);

    // Payment cards (#149, as air/OS's): in the keyring, by brand and last
    // four digits with the name and expiry; Add Card… (never the security
    // code) and Remove.
    auto* cardsText = new QLabel(QStringLiteral("Saved cards: filled in on secure pages after you confirm (with your finger where the "
                                                "fingerprint reader knows one)."),
        group);
    cardsText->setWordWrap(true);
    layout->addWidget(cardsText);
    auto* cards = new QListWidget(group);
    cards->setObjectName(QStringLiteral("savedCards"));
    cards->setMaximumHeight(110);
    auto fillCards = std::make_shared<std::function<void()>>();
    *fillCards = [guarded = QPointer<QListWidget>(cards)] {
        if (!guarded)
            return;
        QPointer<QListWidget> guard = guarded;
        summit::desktop::ListCardsLater([guard](std::vector<summit::AutoFillCard> saved, bool available) {
            if (!guard)
                return;
            guard->clear();
            for (const auto& card : saved) {
                std::string detail = card.name;
                if (const auto expiry = summit::CardExpiry(card); !expiry.empty())
                    detail += (detail.empty() ? "expires " : ", expires ") + expiry;
                auto* item = new QListWidgetItem(qt(summit::MaskedCard(card) + (detail.empty() ? "" : " — " + detail)), guard);
                item->setData(Qt::UserRole, qt(card.id));
            }
            if (!guard->count())
                guard->addItem(available ? QStringLiteral("No card is saved: sending a form with a new card on a secure page offers to save it.")
                                         : QStringLiteral("No keyring: Summit could not reach the Secret Service."));
        });
    };
    (*fillCards)();
    layout->addWidget(cards);
    auto* cardButtons = new QHBoxLayout;
    auto* addCard = new QPushButton(QStringLiteral("Add Card…"), group);
    auto* removeCard = new QPushButton(QStringLiteral("Remove Card"), group);
    QObject::connect(addCard, &QPushButton::clicked, group, [group, fillCards] {
        QDialog dialog(group->window());
        dialog.setWindowTitle(QStringLiteral("Add a Card"));
        auto* form = new QFormLayout(&dialog);
        form->addRow(new QLabel(QStringLiteral("Summit keeps it in your keyring, without the security code."), &dialog));
        auto* name = new QLineEdit(&dialog);
        auto* number = new QLineEdit(&dialog);
        auto* month = new QSpinBox(&dialog);
        month->setRange(0, 12);
        month->setSpecialValueText(QStringLiteral("None"));
        auto* year = new QSpinBox(&dialog);
        const int thisYear = QDate::currentDate().year();
        year->setRange(0, thisYear + 20);
        year->setSpecialValueText(QStringLiteral("None"));
        year->setValue(thisYear + 2);
        form->addRow(QStringLiteral("Name on card:"), name);
        form->addRow(QStringLiteral("Card number:"), number);
        form->addRow(QStringLiteral("Expiry month:"), month);
        form->addRow(QStringLiteral("Expiry year:"), year);
        auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
        box->addButton(QStringLiteral("Add"), QDialogButtonBox::AcceptRole);
        QObject::connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        form->addRow(box);
        if (dialog.exec() != QDialog::Accepted)
            return;
        summit::AutoFillCard card;
        card.name = name->text().toStdString();
        card.number = summit::CardNumberDigits(number->text().toStdString());
        card.month = month->value();
        card.year = year->value();
        number->clear();
        if (card.number.empty()) {
            QMessageBox::warning(group->window(), QStringLiteral("Add a Card"),
                QStringLiteral("That is not a card number: 12 to 19 digits that pass the card number check."));
            return;
        }
        QPointer<QGroupBox> guard(group);
        summit::desktop::SaveCardLater(std::move(card), [guard, fillCards](bool saved) {
            if (!guard)
                return;
            if (!saved)
                QMessageBox::warning(guard->window(), QStringLiteral("Add a Card"), QStringLiteral("The keyring did not take the card."));
            (*fillCards)();
        });
    });
    QObject::connect(removeCard, &QPushButton::clicked, group, [cards, fillCards] {
        for (auto* item : cards->selectedItems()) {
            const auto id = item->data(Qt::UserRole).toString().toStdString();
            if (!id.empty())
                summit::desktop::RemoveCardLater(id, [fillCards] { (*fillCards)(); });
        }
    });
    cardButtons->addWidget(addCard);
    cardButtons->addStretch();
    cardButtons->addWidget(removeCard);
    layout->addLayout(cardButtons);
    return group;
}

QWidget* sitePermissionsPage(QWidget* parent)
{
    auto* page = new QWidget(parent);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(siteDefaultsGroup(page));
    auto* text = new QLabel(QStringLiteral("What sites may use without asking again, or may not ask for. Screen sharing and clipboard "
                                           "reading are never remembered."),
        page);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* tree = new QTreeWidget(page);
    tree->setHeaderLabels({ QStringLiteral("Site"), QStringLiteral("Permission"), QStringLiteral("Answer") });
    // "b.example on a.example" needs the room.
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->setRootIsDecorated(false);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(tree);
    auto* buttons = new QHBoxLayout;
    auto* remove = new QPushButton(QStringLiteral("Remove"), page);
    auto* removeAll = new QPushButton(QStringLiteral("Remove All"), page);
    buttons->addStretch();
    buttons->addWidget(remove);
    buttons->addWidget(removeAll);
    layout->addLayout(buttons);
    fillPermissions(tree);
    QObject::connect(remove, &QPushButton::clicked, page, [tree] {
        for (auto* item : tree->selectedItems())
            Browser::shared().removeSavedPermission(item->data(0, Qt::UserRole).toString().toStdString(),
                item->data(1, Qt::UserRole).toString().toStdString());
        fillPermissions(tree);
    });
    QObject::connect(removeAll, &QPushButton::clicked, page, [tree] {
        Browser::shared().removeAllSavedPermissions();
        fillPermissions(tree);
    });

    // Certificate exceptions (#409, #483).
    auto* certificatesText = new QLabel(QStringLiteral("Accepted certificates: those you chose to trust although Summit could not "
                                                       "verify them, such as a router's own. Each lapses a week after you accepted it. "
                                                       "A removed certificate is refused again once Summit restarts."),
        page);
    certificatesText->setWordWrap(true);
    layout->addWidget(certificatesText);
    auto* certificates = new QTreeWidget(page);
    certificates->setHeaderLabels({ QStringLiteral("Site"), QStringLiteral("Accepted"), QStringLiteral("Certificate") });
    certificates->setRootIsDecorated(false);
    certificates->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(certificates);
    auto* certificateButtons = new QHBoxLayout;
    auto* removeCertificate = new QPushButton(QStringLiteral("Remove"), page);
    auto* removeCertificates = new QPushButton(QStringLiteral("Remove All"), page);
    certificateButtons->addStretch();
    certificateButtons->addWidget(removeCertificate);
    certificateButtons->addWidget(removeCertificates);
    layout->addLayout(certificateButtons);
    fillCertificates(certificates);
    QObject::connect(removeCertificate, &QPushButton::clicked, page, [certificates] {
        for (auto* item : certificates->selectedItems())
            Browser::shared().removeTrustedCertificate(item->text(0).toStdString(), item->data(0, Qt::UserRole).toString().toStdString());
        fillCertificates(certificates);
    });
    QObject::connect(removeCertificates, &QPushButton::clicked, page, [certificates] {
        Browser::shared().removeAllTrustedCertificates();
        fillCertificates(certificates);
    });
    return page;
}

// Secure DNS (#484), as air/OS's Preferences › Network: Off, Automatic, a
// provider, or a custom DoH address.
QGroupBox* secureDNSGroup(QWidget* parent)
{
    auto* group = new QGroupBox(QStringLiteral("Secure DNS"), parent);
    auto* form = new QFormLayout(group);
    // (mode, provider) in the menu's order.
    auto choices = std::make_shared<std::vector<std::pair<std::string, std::string>>>();
    auto* mode = new QComboBox(group);
    mode->addItem(QStringLiteral("Off"));
    choices->push_back({ "off", "" });
    mode->addItem(QStringLiteral("Automatic"));
    choices->push_back({ "automatic", "" });
    for (const auto& provider : summit::network::SecureDNSProviders()) {
        mode->addItem(qt(provider.name));
        choices->push_back({ "provider", provider.id });
    }
    mode->addItem(QStringLiteral("Custom"));
    choices->push_back({ "custom", "" });
    const auto& dns = Browser::shared().profile().network.dns;
    for (size_t index = 0; index < choices->size(); ++index) {
        if ((*choices)[index].first == dns.mode && (dns.mode != "provider" || (*choices)[index].second == dns.provider))
            mode->setCurrentIndex(int(index));
    }
    form->addRow(QStringLiteral("Secure DNS:"), mode);
    auto* nextDNS = new QLineEdit(qt(dns.nextDNSId), group);
    form->addRow(QStringLiteral("NextDNS configuration ID:"), nextDNS);
    auto* custom = new QLineEdit(qt(dns.customURL), group);
    custom->setPlaceholderText(QStringLiteral("https://dns.example/dns-query"));
    form->addRow(QStringLiteral("DNS over HTTPS address:"), custom);
    auto* inUse = new QLabel(group);
    inUse->setWordWrap(true);
    form->addRow(QStringLiteral("In use:"), inUse);
    auto* note = new QLabel(QStringLiteral("Looks names up over HTTPS (DNS over HTTPS). Automatic uses it when the system's name "
        "server offers it, and the system's resolver when it fails; a provider is always used, and a page it cannot look up "
        "does not load."), group);
    note->setWordWrap(true);
    form->addRow(note);
    auto update = [form, nextDNS, custom, inUse] {
        const auto& dns = Browser::shared().profile().network.dns;
        form->setRowVisible(nextDNS, dns.mode == "provider" && dns.provider == "nextdns");
        form->setRowVisible(custom, dns.mode == "custom");
        // What was wrong goes with its field.
        for (auto* field : { nextDNS, custom })
            if (!form->isRowVisible(field))
                refuse(field, {});
        auto description = summit::network::ResolveSecureDNS(dns, Browser::systemNameServers()).description;
        if (Browser::shared().profile().network.proxy.Manual())
            description += " (names a proxy reaches are looked up by the proxy)";
        inUse->setText(qt(description));
    };
    update();
    auto apply = [update] {
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
        update();
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, group, [choices, apply](int index) {
        if (index < 0 || size_t(index) >= choices->size())
            return;
        auto& dns = Browser::shared().profile().network.dns;
        dns.mode = (*choices)[index].first;
        if (!(*choices)[index].second.empty())
            dns.provider = (*choices)[index].second;
        apply();
    });
    QObject::connect(nextDNS, &QLineEdit::editingFinished, group, [nextDNS, apply] {
        std::string text = summit::Trim(nextDNS->text().toStdString());
        if (refuse(nextDNS, summit::desktop::NextDNSProblem(text)))
            return;
        Browser::shared().profile().network.dns.nextDNSId = text;
        apply();
    });
    QObject::connect(custom, &QLineEdit::editingFinished, group, [custom, apply] {
        std::string text = summit::Trim(custom->text().toStdString());
        if (refuse(custom, summit::desktop::SecureDNSProblem(text)))
            return;
        Browser::shared().profile().network.dns.customURL = text;
        apply();
    });
    return group;
}

QWidget* networkPage(QWidget* parent)
{
    auto* page = new QWidget(parent);
    auto* layout = new QVBoxLayout(page);
    auto* group = new QGroupBox(QStringLiteral("Proxy"), page);
    auto* form = new QFormLayout(group);
    const auto& proxy = Browser::shared().profile().network.proxy;
    auto* mode = new QComboBox(group);
    mode->addItems({ QStringLiteral("With the system's proxy settings"), QStringLiteral("Directly, without a proxy"),
        QStringLiteral("Through the proxy below"), QStringLiteral("With a proxy script") });
    mode->setCurrentIndex(proxy.mode == "none" ? 1 : proxy.mode == "manual" ? 2 : proxy.mode == "pac" ? 3 : 0);
    // "Pages with https go directly" (#875), under the HTTPS field while the
    // core has a proxy to offer for them.
    auto* offer = new QLabel(QString::fromUtf8(summit::network::kHttpsGoesDirectly), group);
    offer->setWordWrap(true);
    auto* take = new QPushButton(QString::fromUtf8(summit::network::kUseProxyForHttps), group);
    take->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto updateOffer = [form, offer, take](bool say) {
        const bool shown = !summit::network::ProxyToOfferForHttps(Browser::shared().profile().network.proxy).empty();
        if (shown && say && !form->isRowVisible(offer))
            announce(offer->parentWidget(), QString::fromUtf8(summit::network::kHttpsGoesDirectly));
        form->setRowVisible(offer, shown);
        form->setRowVisible(take, shown);
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, group, [updateOffer](int index) {
        static const char* values[] = { "system", "none", "manual", "pac" };
        Browser::shared().profile().network.proxy.mode = values[std::clamp(index, 0, 3)];
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
        updateOffer(true);
    });
    form->addRow(QStringLiteral("Connect:"), mode);
    // Of all windows, or in the group of the private windows' own (#952).
    auto fieldIn = [updateOffer](QGroupBox* group, QFormLayout* form, bool privateWindows, const char* label, std::string summit::network::ProxySettings::*member) {
        auto of = [privateWindows]() -> summit::network::ProxySettings& {
            auto& profile = Browser::shared().profile();
            return privateWindows ? profile.privateProxy : profile.network.proxy;
        };
        auto* edit = new QLineEdit(qt(of().*member), group);
        if (member == &summit::network::ProxySettings::exitLocation)
            edit->setPlaceholderText(QStringLiteral("NL or America/Chicago"));
        else if (member == &summit::network::ProxySettings::pacURL)
            edit->setPlaceholderText(QStringLiteral("http://proxy.example.com/proxy.pac"));
        else if (member != &summit::network::ProxySettings::bypass)
            edit->setPlaceholderText(QStringLiteral("host:port"));
        QObject::connect(edit, &QLineEdit::editingFinished, group, [edit, member, of, updateOffer] {
            std::string text = summit::Trim(edit->text().toStdString());
            if (refuse(edit, summit::desktop::ProxyProblem(member, text)))
                return;
            of().*member = text;
            Browser::shared().applySettings();
            Browser::shared().saveSoon();
            updateOffer(true);
        });
        form->addRow(QString::fromUtf8(label), edit);
        return edit;
    };
    auto field = [&](const char* label, std::string summit::network::ProxySettings::*member) { return fieldIn(group, form, false, label, member); };
    field("HTTP proxy:", &summit::network::ProxySettings::http);
    auto* https = field("HTTPS proxy:", &summit::network::ProxySettings::https);
    form->addRow(QString(), offer);
    form->addRow(QString(), take);
    updateOffer(false);
    QObject::connect(take, &QPushButton::clicked, group, [https] {
        const auto offered = summit::network::ProxyToOfferForHttps(Browser::shared().profile().network.proxy);
        if (offered.empty())
            return;
        // The field's own way in: checked, saved and applied as if typed.
        https->setText(qt(offered));
        https->setFocus();
        https->editingFinished();
    });
    field("SOCKS 5 proxy:", &summit::network::ProxySettings::socks);
    field("No proxy for:", &summit::network::ProxySettings::bypass);
    auto* location = field("Exit country or zone for Blend in:", &summit::network::ProxySettings::exitLocation);
    auto* check = new QPushButton(QStringLiteral("Check with Proton"), group);
    auto* status = new QLabel(QStringLiteral("Uses the applied HTTPS or SOCKS proxy."), group);
    status->setWordWrap(true);
    form->addRow(check, status);
    QObject::connect(check, &QPushButton::clicked, group, [location, check, status] {
        check->setEnabled(false);
        status->setText(QStringLiteral("Checking…"));
        Browser::shared().vpn().checkProxyTimeZone([location = QPointer<QLineEdit>(location), before = location->text(), check, status](const std::string& zone) {
            if (!location)
                return;
            check->setEnabled(true);
            if (zone.empty())
                status->setText(QStringLiteral("Check failed. Enter a zone above."));
            else if (location->text() == before) {
                location->setText(qt(zone));
                location->editingFinished();
                status->setText(QStringLiteral("Time zone saved."));
            } else
                status->setText(QStringLiteral("Location changed. Check again."));
        });
    });
    field("Proxy script (PAC):", &summit::network::ProxySettings::pacURL);
    auto* scriptNote = new QLabel(QString::fromUtf8(summit::desktop::kProxyScriptNote), group);
    scriptNote->setWordWrap(true);
    form->addRow(QString(), scriptNote);
    layout->addWidget(group);
    auto* note = new QLabel(QStringLiteral("An extension that sets a proxy (proxy.settings) takes precedence while it is installed."), page);
    note->setWordWrap(true);
    layout->addWidget(note);
    // Another proxy for private windows (#952).
    auto* own = new QGroupBox(QStringLiteral("Proxy of Private Windows"), page);
    auto* ownForm = new QFormLayout(own);
    auto* ownMode = new QComboBox(own);
    ownMode->addItems({ QStringLiteral("As the other windows do"), QStringLiteral("Only through this proxy") });
    ownMode->setCurrentIndex(Browser::shared().profile().OwnPrivateProxy());
    QObject::connect(ownMode, &QComboBox::currentIndexChanged, own, [](int index) {
        Browser::shared().profile().privateProxy.mode = index == 1 ? "manual" : "system";
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    ownForm->addRow(QStringLiteral("Private windows connect:"), ownMode);
    fieldIn(own, ownForm, true, "HTTP proxy for all pages:", &summit::network::ProxySettings::http);
    fieldIn(own, ownForm, true, "SOCKS 5 proxy:", &summit::network::ProxySettings::socks);
    fieldIn(own, ownForm, true, "No proxy for:", &summit::network::ProxySettings::bypass);
    fieldIn(own, ownForm, true, "Exit country or zone for Blend in:", &summit::network::ProxySettings::exitLocation);
    auto* ownNote = new QLabel(QString::fromUtf8(summit::desktop::kPrivateProxyNote), own);
    ownNote->setWordWrap(true);
    ownForm->addRow(ownNote);
    layout->addWidget(own);
    layout->addWidget(secureDNSGroup(page));
    // Proton VPN (#333, #419), as air/OS's.
    auto* vpn = new QGroupBox(QStringLiteral("VPN"), page);
    auto* vpnLayout = new QVBoxLayout(vpn);
    auto* vpnNote = new QLabel(QStringLiteral("Summit follows the VPN connections of NetworkManager, Proton VPN's among them."), vpn);
    vpnNote->setWordWrap(true);
    vpnLayout->addWidget(vpnNote);
    auto vpnCheck = [&](const char* label, bool summit::Profile::*field) {
        auto* check = new QCheckBox(QString::fromUtf8(label), vpn);
        check->setChecked(Browser::shared().profile().*field);
        QObject::connect(check, &QCheckBox::toggled, vpn, [field](bool on) {
            Browser::shared().profile().*field = on;
            Browser::shared().applySettings();
            Browser::shared().saveSoon();
        });
        vpnLayout->addWidget(check);
    };
    vpnCheck("Show the VPN button in the toolbar (when Proton VPN is installed)", &summit::Profile::showVpnButton);
    vpnCheck("Stop loading pages when Proton VPN disconnects (Tor windows go on)", &summit::Profile::vpnNetworkLock);
    layout->addWidget(vpn);
    layout->addStretch();
    return page;
}

QCheckBox* updateCheckBox(QWidget* parent)
{
    return flagBox(parent, "Check for updates", "Once a day, Summit asks GitHub whether a newer Summit for Linux is out.",
        &summit::Profile::checkForUpdates);
}

QCheckBox* crashReportBox(QWidget* parent)
{
    return flagBox(parent, "Ask to send a report after a crash", "Summit shows the report and asks, for a page at once, for itself at the next start. Nothing is sent without you.",
        &summit::Profile::askAfterCrash);
}

void showClearDataDialog(QWidget* parent)
{
    // Return in a list chooses there, and pressed Cancel too: it is for the
    // button that has the focus, at first Cancel.
    struct ClearDialog final : QDialog {
        using QDialog::QDialog;
        void keyPressEvent(QKeyEvent* event) override
        {
            if (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
                QDialog::keyPressEvent(event);
        }
    };
    auto* dialog = new ClearDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Clear History and Website Data"));
    auto* layout = new QVBoxLayout(dialog);
    auto* form = new QFormLayout;
    auto* range = new QComboBox(dialog);
    for (const auto& entry : summit::desktop::ClearRanges())
        range->addItem(QString::fromUtf8(entry.label));
    form->addRow(QStringLiteral("Clear:"), range);
    layout->addLayout(form);
    auto* note = new QLabel(QString::fromUtf8(summit::desktop::kClearRangeText), dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto check = [&](const char* label, bool on) {
        auto* box = new QCheckBox(QString::fromUtf8(label), dialog);
        box->setChecked(on);
        layout->addWidget(box);
        return box;
    };
    auto* history = check("History and form values", true);
    addFormsSyncedHint(layout, history);
    const int indent = dialog->style()->pixelMetric(QStyle::PM_IndicatorWidth) + dialog->style()->pixelMetric(QStyle::PM_CheckBoxLabelSpacing);
    // With containers that have their own (#1318).
    QComboBox* historyOf = nullptr;
    const auto which = Browser::shared().clearHistoryChoices();
    if (!which.empty()) {
        historyOf = new QComboBox(dialog);
        historyOf->setAccessibleName(QStringLiteral("Which history"));
        for (const auto& [container, name] : which)
            historyOf->addItem(qt(name));
        auto* below = new QHBoxLayout;
        below->addSpacing(indent);
        below->addWidget(historyOf);
        layout->addLayout(below);
        QObject::connect(history, &QCheckBox::toggled, historyOf, &QWidget::setEnabled);
    }
    auto* cookies = check("Cookies and website data (signs you out)", true);
    auto* usedBefore = new QCheckBox(QString::fromUtf8(summit::desktop::kClearUsedBeforeLabel), dialog);
    auto* below = new QHBoxLayout;
    below->addSpacing(indent);
    below->addWidget(usedBefore);
    layout->addLayout(below);
    // Only a time range spares them.
    auto offer = [=] {
        const auto& ranges = summit::desktop::ClearRanges();
        usedBefore->setEnabled(cookies->isChecked() && ranges[std::clamp<size_t>(range->currentIndex(), 0, ranges.size() - 1)].seconds);
    };
    QObject::connect(range, &QComboBox::currentIndexChanged, dialog, offer);
    QObject::connect(cookies, &QCheckBox::toggled, dialog, offer);
    offer();
    auto* cache = check("Cached pages and images", true);
    auto* downloads = check("The downloads list", false);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto* clear = buttons->addButton(QStringLiteral("Clear"), QDialogButtonBox::DestructiveRole);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    buttons->button(QDialogButtonBox::Cancel)->setFocus();
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(clear, &QPushButton::clicked, dialog, [=] {
        Browser::ClearChoices choices;
        choices.history = history->isChecked();
        if (historyOf && historyOf->currentIndex() >= 0)
            choices.historyOf = which[static_cast<size_t>(historyOf->currentIndex())].first;
        choices.cookies = cookies->isChecked();
        choices.cache = cache->isChecked();
        choices.usedBefore = usedBefore->isChecked();
        choices.downloads = downloads->isChecked();
        const auto& ranges = summit::desktop::ClearRanges();
        int64_t seconds = ranges[std::clamp<size_t>(range->currentIndex(), 0, ranges.size() - 1)].seconds;
        int64_t since = seconds ? static_cast<int64_t>(time(nullptr)) - seconds : 0;
        Browser::shared().clearBrowsingData(since, choices, [](const std::string& error) {
            if (!error.empty())
                g_warning("Summit: clearing website data: %s", log::Plain(error));
        });
        dialog->accept();
    });
    // Qt gives a new window two thirds of the screen at most, which cut the
    // text off with a large font.
    dialog->resize(dialog->sizeHint().boundedTo(dialog->screen()->availableGeometry().size()));
    dialog->open();
}

void RunWhenAllowed(QWidget* anchor, const std::string& what, std::function<void(bool allowed)> done)
{
    ConfirmUser(anchor, what, std::move(done));
}

} // namespace summit::kde
