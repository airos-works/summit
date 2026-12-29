// Summit for KDE: Preferences' controls for starting (#728), the questions
// before closing (#729), the defaults for every site (#730) and Memory
// Saver (#735).
#include "BrowserWindow.h"
#include "Announce.h"
#include "EntryProblem.h"

#include "common/DefaultBrowser.h"
#include "core/EntryProblems.h"
#include "core/MemorySaver.h"

#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>

using summit::desktop::Browser;
using summit::desktop::StartChoice;

namespace summit::kde {

namespace {

QCheckBox* Toggle(const QString& title, bool on, void (*set)(bool), QWidget* parent)
{
    auto* box = new QCheckBox(title, parent);
    box->setChecked(on);
    QObject::connect(box, &QCheckBox::toggled, box, [set](bool on) {
        set(on);
        Browser::shared().saveSoon();
    });
    return box;
}

void FillMutedSites(QListWidget* list)
{
    list->clear();
    for (const auto& site : Browser::shared().profile().mutedSites)
        list->addItem(QString::fromStdString(site));
}

// Whether the wheel over this control changes it where it could scroll.
bool InTheWay(QObject* object)
{
    if (!qobject_cast<QComboBox*>(object) && !qobject_cast<QAbstractSpinBox*>(object) && !qobject_cast<QSlider*>(object))
        return false;
    auto* control = static_cast<QWidget*>(object);
    for (auto* parent = control->isWindow() ? nullptr : control->parentWidget(); parent; parent = parent->isWindow() ? nullptr : parent->parentWidget())
        if (qobject_cast<QAbstractScrollArea*>(parent))
            return true;
    return false;
}

class WheelGuard final : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::Polish && InTheWay(object)) {
            // The wheel gave it the focus as well.
            if (auto* control = static_cast<QWidget*>(object); control->focusPolicy() == Qt::WheelFocus)
                control->setFocusPolicy(Qt::StrongFocus);
        } else if (event->type() == QEvent::Wheel && InTheWay(object) && !static_cast<QWidget*>(object)->hasFocus()) {
            event->ignore(); // the scroll area's
            return true;
        }
        return false;
    }
};

} // namespace

void keepControlsFromWheel()
{
    qApp->installEventFilter(new WheelGuard(qApp));
}

void addStartRows(QFormLayout* form, QWidget* parent)
{
    auto& browser = Browser::shared();
    auto* start = new QComboBox(parent);
    start->addItems({ QStringLiteral("Reopen windows and tabs from last time"),
        QStringLiteral("Reopen them, but load no tab until it is selected"), QStringLiteral("Open one new window") });
    start->setCurrentIndex(static_cast<int>(browser.startChoice()));
    start->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    start->setMinimumContentsLength(24);
    QObject::connect(start, &QComboBox::currentIndexChanged, start, [](int index) {
        if (index >= 0 && index <= static_cast<int>(StartChoice::Fresh))
            Browser::shared().setStartChoice(static_cast<StartChoice>(index));
    });
    form->addRow(QStringLiteral("When Summit starts:"), start);

    auto* pages = new QLineEdit(QString::fromStdString(browser.startPagesText()), parent);
    pages->setPlaceholderText(QStringLiteral("example.com news.example.org"));
    auto* problem = new QLabel(parent);
    problem->setVisible(false);
    QObject::connect(pages, &QLineEdit::editingFinished, pages, [pages, problem] {
        const bool good = Browser::shared().setStartPages(pages->text().toStdString());
        if (!refuse(pages, good ? "" : summit::desktop::kStartPagesProblem, problem))
            pages->setText(QString::fromStdString(Browser::shared().startPagesText()));
    });
    form->addRow(QStringLiteral("Pages to open at every start:"), pages);
    form->addRow(QString(), problem);

    auto* login = new QCheckBox(QStringLiteral("Open Summit at login"), parent);
    login->setChecked(summit::desktop::OpensAtLogin());
    auto* loginProblem = new QLabel(parent);
    loginProblem->setWordWrap(true);
    loginProblem->setVisible(false);
    QObject::connect(login, &QCheckBox::toggled, login, [login, loginProblem](bool on) {
        const auto error = summit::desktop::SetOpenAtLogin(on);
        loginProblem->setText(QString::fromStdString(error));
        loginProblem->setVisible(!error.empty());
        if (!error.empty())
            announce(login, loginProblem->text(), true);
        const QSignalBlocker quiet(login);
        login->setChecked(summit::desktop::OpensAtLogin());
    });
    form->addRow(login);
    form->addRow(loginProblem);
}

QGroupBox* downloadsGroup(QWidget* parent)
{
    auto* group = new QGroupBox(QStringLiteral("Downloads"), parent);
    auto* form = new QFormLayout(group);
    auto* folder = new QLabel(group);
    folder->setTextFormat(Qt::PlainText);
    folder->setWordWrap(true);
    folder->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    folder->setAccessibleName(QStringLiteral("Folder for downloads"));
    auto* choose = new QPushButton(QStringLiteral("Choose…"), group);
    choose->setAccessibleName(QStringLiteral("Choose a folder for downloads"));
    auto* usual = new QPushButton(QStringLiteral("Use Downloads"), group);
    usual->setAccessibleName(QStringLiteral("Use the Downloads folder again"));
    const auto show = [folder, usual](const std::string& problem = { }) {
        auto& browser = Browser::shared();
        const auto& chosen = browser.profile().downloadFolder;
        std::string text = problem;
        if (text.empty()) {
            text = chosen.empty() ? browser.usualDownloadDirectory() : chosen;
            if (!chosen.empty()) {
                if (const auto now = summit::downloads::FolderProblem(chosen); !now.empty())
                    text += " (" + now + "; files go to " + browser.usualDownloadDirectory() + ")";
            }
        }
        folder->setText(QString::fromStdString(text));
        folder->setAccessibleDescription(folder->text());
        usual->setVisible(!chosen.empty());
        if (!problem.empty())
            announce(folder, folder->text(), true);
    };
    QObject::connect(choose, &QPushButton::clicked, group, [group, show] {
        const auto path = QFileDialog::getExistingDirectory(group->window(), QStringLiteral("Folder for Downloads"),
            QString::fromStdString(Browser::shared().downloadDirectory()));
        if (!path.isEmpty())
            show(Browser::shared().setDownloadFolder(path.toStdString()));
    });
    QObject::connect(usual, &QPushButton::clicked, group, [show] {
        Browser::shared().setDownloadFolder({ });
        show();
    });
    show();
    auto* row = new QHBoxLayout;
    row->addWidget(folder, 1);
    row->addWidget(usual);
    row->addWidget(choose);
    form->addRow(QStringLiteral("Folder for downloads:"), row);
    form->addRow(Toggle(QStringLiteral("Ask where to save each file"), Browser::shared().profile().askDownloadPlace,
        [](bool on) { Browser::shared().profile().askDownloadPlace = on; }, group));
    return group;
}

QGroupBox* closingGroup(QWidget* parent)
{
    const auto& ask = Browser::shared().profile().closeWarnings;
    auto* group = new QGroupBox(QStringLiteral("Ask Before"), parent);
    auto* form = new QFormLayout(group);
    form->addRow(Toggle(QStringLiteral("Closing a window with several tabs"), ask.window,
        [](bool on) { Browser::shared().profile().closeWarnings.window = on; }, group));
    form->addRow(Toggle(QStringLiteral("Closing a tab group"), ask.group,
        [](bool on) { Browser::shared().profile().closeWarnings.group = on; }, group));
    form->addRow(Toggle(QStringLiteral("Quitting while files download"), ask.downloads,
        [](bool on) { Browser::shared().profile().closeWarnings.downloads = on; }, group));
    return group;
}

QGroupBox* siteDefaultsGroup(QWidget* parent)
{
    const auto& profile = Browser::shared().profile();
    auto* group = new QGroupBox(QStringLiteral("All Sites"), parent);
    auto* form = new QFormLayout(group);
    auto* notifications = Toggle(QStringLiteral("Block requests to send notifications"), profile.blockNotificationRequests,
        [](bool on) { Browser::shared().profile().blockNotificationRequests = on; }, group);
    notifications->setToolTip(QStringLiteral("Sites you allowed keep sending them."));
    form->addRow(notifications);
    auto* autoplay = new QComboBox(group);
    autoplay->addItems({ QStringLiteral("Allow"), QStringLiteral("Only without sound"), QStringLiteral("Block") });
    autoplay->setCurrentIndex(profile.autoplay == "allow" ? 0 : profile.autoplay == "block" ? 2 : 1);
    QObject::connect(autoplay, &QComboBox::currentIndexChanged, autoplay, [](int index) {
        static const char* values[] = { "allow", "block-audio", "block" };
        Browser::shared().profile().autoplay = values[std::clamp(index, 0, 2)];
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Media that play by themselves:"), autoplay);
    auto* sites = new QListWidget(group);
    sites->setToolTip(QStringLiteral("Mute Site in a tab's menu turns a site's sound off in every tab."));
    sites->setAccessibleName(QStringLiteral("Muted sites"));
    sites->setSelectionMode(QAbstractItemView::ExtendedSelection);
    sites->setMaximumHeight(90);
    FillMutedSites(sites);
    auto* remove = new QPushButton(QStringLiteral("Unmute"), group);
    remove->setEnabled(false);
    QObject::connect(sites, &QListWidget::itemSelectionChanged, remove, [sites, remove] { remove->setEnabled(!sites->selectedItems().isEmpty()); });
    QObject::connect(remove, &QPushButton::clicked, sites, [sites] {
        for (auto* item : sites->selectedItems())
            Browser::shared().setSiteMuted("https://" + item->text().toStdString(), false);
        FillMutedSites(sites);
    });
    auto* row = new QHBoxLayout;
    row->addWidget(sites, 1);
    row->addWidget(remove, 0, Qt::AlignTop);
    form->addRow(QStringLiteral("Muted sites:"), row);
    return group;
}

void addMemorySaverRow(QFormLayout* form, QWidget* parent)
{
    using summit::memory::Mode;
    auto* mode = new QComboBox(parent);
    for (Mode choice : { Mode::Off, Mode::Moderate, Mode::Balanced, Mode::Maximum }) {
        mode->addItem(QString::fromUtf8(summit::memory::ModeLabel(choice)), QString::fromUtf8(summit::memory::ModeName(choice)));
        if (choice == summit::memory::ParseMode(Browser::shared().profile().memorySaver))
            mode->setCurrentIndex(mode->count() - 1);
    }
    mode->setToolTip(QStringLiteral("Keeps as many tabs loaded as the computer's memory allows, and unloads the heaviest unused ones first."));
    QObject::connect(mode, &QComboBox::currentIndexChanged, mode, [mode] {
        Browser::shared().profile().memorySaver = mode->currentData().toString().toStdString();
        Browser::shared().memorySettingsChanged();
    });
    form->addRow(QStringLiteral("Memory Saver:"), mode);
}

} // namespace summit::kde
