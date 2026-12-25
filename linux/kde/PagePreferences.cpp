// Preferences › Browsing › Pages: the tools of common/PageTools.cpp (#719,
// #720, #732, #739), and the video codecs (common/VideoCodecs.h). docs/linux.md.
#include "BrowserWindow.h"
#include "common/SpellingLanguages.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

using summit::desktop::Browser;

namespace summit::kde {

// What this computer plays, with the button that installs what is missing.
static void addVideoCodecRow(QWidget* parent, QFormLayout* form)
{
    auto* row = new QWidget(parent);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* status = new QLabel(row);
    status->setWordWrap(true);
    auto* install = new QPushButton(QStringLiteral("Install…"), row);
    auto* help = new QPushButton(QStringLiteral("Help"), row);
    help->setToolTip(QStringLiteral("Video codecs on Linux, at summitbrowser.works"));
    layout->addWidget(status, 1);
    layout->addWidget(install);
    layout->addWidget(help);
    QObject::connect(install, &QPushButton::clicked, row, [] { Browser::shared().videoCodecs().install(); });
    QObject::connect(help, &QPushButton::clicked, row, [row] {
        // The page opens in the window under Preferences.
        if (auto* dialog = qobject_cast<QDialog*>(row->window()))
            dialog->close();
        Browser::shared().videoCodecs().openHelp();
    });
    auto show = [status, install] {
        const auto& codecs = Browser::shared().videoCodecs();
        status->setText(QString::fromStdString(codecs.status()));
        install->setVisible(codecs.canInstall());
    };
    form->addRow(QStringLiteral("Video codecs:"), row);
    show();
    const int watch = Browser::shared().videoCodecs().watch(show);
    QObject::connect(row, &QObject::destroyed, [watch] { Browser::shared().videoCodecs().unwatch(watch); });
    Browser::shared().videoCodecs().check();
}

static void addRow(QWidget* parent, QFormLayout* form, const QString& title, const QString& more, bool& (*setting)(summit::Profile&))
{
    auto* box = new QCheckBox(title, parent);
    box->setToolTip(more);
    box->setChecked(setting(Browser::shared().profile()));
    QObject::connect(box, &QCheckBox::toggled, box, [setting](bool on) {
        setting(Browser::shared().profile()) = on;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    form->addRow(box);
}

void addPageToolRows(QWidget* parent, QFormLayout* form)
{
    using Profile = summit::Profile;
    addRow(parent, form, QStringLiteral("Move playing videos to Picture in Picture when leaving their tab"),
        QStringLiteral("Videos with sound and video calls. Exceptions: View › This Site › Automatic Picture in Picture on This Site."),
        [](Profile& profile) -> bool& { return profile.autoPictureInPicture.enabled; });
    addRow(parent, form, QStringLiteral("Show a Search button at selected text"), {},
        [](Profile& profile) -> bool& { return profile.selectionSearchButton; });
    addRow(parent, form, QStringLiteral("Show help on videos that cannot be played"), QStringLiteral("When this computer has no codec for them."),
        [](Profile& profile) -> bool& { return profile.videoHelp; });
    addVideoCodecRow(parent, form);
}

void addLookRows(QWidget* parent, QFormLayout* form)
{
    using Profile = summit::Profile;
    addRow(parent, form, QStringLiteral("Hide the toolbar while scrolling down"),
        QStringLiteral("It comes back when you scroll up or point at the window's top edge."),
        [](Profile& profile) -> bool& { return profile.hideToolbarWhileScrolling; });
    addRow(parent, form, QStringLiteral("Dark pages"),
        QStringLiteral("With dark colours, sites without a dark version of their own are shown dark. Exceptions: View › This Site › Dark Page on This Site."),
        [](Profile& profile) -> bool& { return profile.darkPages.enabled; });
}

void addSpellingLanguageRow(QFormLayout* form, QCheckBox* spelling)
{
    const auto& chosen = Browser::shared().profile().spellingLanguage;
    auto* languages = new QComboBox(spelling->parentWidget());
    for (const auto& [id, name] : desktop::SpellingChoices(chosen)) {
        languages->addItem(QString::fromStdString(name), QString::fromStdString(id));
        if (id == chosen)
            languages->setCurrentIndex(languages->count() - 1);
    }
    if (languages->count() == 1)
        languages->setToolTip(QStringLiteral("No dictionary is installed. Your system’s software has them, as Hunspell dictionaries."));
    languages->setEnabled(spelling->isChecked());
    QObject::connect(spelling, &QCheckBox::toggled, languages, &QWidget::setEnabled);
    QObject::connect(languages, &QComboBox::currentIndexChanged, languages, [languages] {
        Browser::shared().profile().spellingLanguage = languages->currentData().toString().toStdString();
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Spelling language:"), languages);
}

} // namespace summit::kde
