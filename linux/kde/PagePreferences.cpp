// Preferences › General › Browsing: the tools of common/PageTools.cpp (#719,
// #720, #732, #739). docs/linux.md.
#include "BrowserWindow.h"

#include <QCheckBox>
#include <QFormLayout>

using summit::desktop::Browser;

namespace summit::kde {

void addPageToolRows(QWidget* parent, QFormLayout* form)
{
    using Profile = summit::Profile;
    auto add = [&](const QString& title, const QString& more, bool& (*setting)(Profile&)) {
        auto* box = new QCheckBox(title, parent);
        box->setToolTip(more);
        box->setChecked(setting(Browser::shared().profile()));
        QObject::connect(box, &QCheckBox::toggled, box, [setting](bool on) {
            setting(Browser::shared().profile()) = on;
            Browser::shared().applySettings();
            Browser::shared().saveSoon();
        });
        form->addRow(box);
    };
    add(QStringLiteral("Move playing videos to Picture in Picture when leaving their tab"),
        QStringLiteral("Videos with sound and video calls. View > Automatic Picture in Picture on This Site has exceptions."),
        [](Profile& profile) -> bool& { return profile.autoPictureInPicture.enabled; });
    add(QStringLiteral("Show a Search button at selected text"), {}, [](Profile& profile) -> bool& { return profile.selectionSearchButton; });
    add(QStringLiteral("Hide the toolbar while scrolling down"), QStringLiteral("It comes back when you scroll up or point at the window's top edge."),
        [](Profile& profile) -> bool& { return profile.hideToolbarWhileScrolling; });
    add(QStringLiteral("Dark pages"),
        QStringLiteral("With dark colours, sites without a dark version of their own are shown dark. View > Dark Page on This Site has exceptions."),
        [](Profile& profile) -> bool& { return profile.darkPages.enabled; });
}

} // namespace summit::kde
