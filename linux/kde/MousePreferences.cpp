// Summit for KDE: Preferences › Browsing › Mouse: gestures drawn with the
// right button and what the extra buttons do (#717, core's MouseGestures.h).
#include "BrowserWindow.h"

#include "core/Commands.h"
#include "core/MouseGestures.h"
#include "core/Shortcuts.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

using summit::desktop::Browser;
namespace mouse = summit::mouse;

namespace summit::kde {

namespace {

void AddCommand(QFormLayout* form, const QString& title, const std::string& now, std::function<void(const std::string&)> set, QWidget* parent)
{
    auto* choice = new QComboBox(parent);
    choice->addItem(QStringLiteral("Nothing"), QString());
    for (const auto* command : summit::shortcuts::Editable()) {
        if (!hasShortcutRow(command->id))
            continue;
        choice->addItem(QString::fromUtf8(command->label.data(), qsizetype(command->label.size())),
            QString::fromUtf8(command->id.data(), qsizetype(command->id.size())));
    }
    choice->setCurrentIndex(std::max(0, choice->findData(QString::fromStdString(now))));
    QObject::connect(choice, &QComboBox::currentIndexChanged, choice, [choice, set = std::move(set)] {
        set(choice->currentData().toString().toStdString());
        Browser::shared().saveSoon();
    });
    form->addRow(title, choice);
}

void ShowGestures(QWidget* parent)
{
    const auto& settings = Browser::shared().profile().mouse;
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Gestures and Buttons"));
    auto* layout = new QVBoxLayout(dialog);
    auto* scroll = new QScrollArea(dialog);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* page = new QWidget(scroll);
    auto* column = new QVBoxLayout(page);
    auto* gestures = new QGroupBox(QStringLiteral("Hold the right mouse button over a page and draw"), page);
    auto* form = new QFormLayout(gestures);
    for (const auto& strokes : mouse::AllStrokes())
        AddCommand(form, QString::fromStdString(mouse::StrokeArrows(strokes) + "  " + mouse::StrokeWords(strokes)) + QLatin1Char(':'),
            mouse::CommandForStrokes(settings, strokes),
            [strokes](const std::string& id) { mouse::SetStrokes(Browser::shared().profile().mouse, strokes, id); }, gestures);
    column->addWidget(gestures);
    auto* buttons = new QGroupBox(QStringLiteral("Extra Buttons"), page);
    form = new QFormLayout(buttons);
    for (int button = 4; button <= mouse::kLastButton; ++button)
        AddCommand(form, QStringLiteral("Button %1%2:").arg(button).arg(button == 4 ? QStringLiteral(" (back)") : button == 5 ? QStringLiteral(" (forward)") : QString()),
            mouse::CommandForButton(settings, button),
            [button](const std::string& id) { mouse::SetButton(Browser::shared().profile().mouse, button, id); }, buttons);
    column->addWidget(buttons);
    scroll->setWidget(page);
    scroll->setMinimumWidth(page->minimumSizeHint().width() + scroll->verticalScrollBar()->sizeHint().width());
    layout->addWidget(scroll);
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    // Return in a list chooses there: it does not close all of this as well.
    close->button(QDialogButtonBox::Close)->setAutoDefault(false);
    QObject::connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(close);
    dialog->resize(dialog->minimumSizeHint().width(), 560);
    dialog->show();
}

} // namespace

QGroupBox* mouseGroup(QWidget* parent)
{
    auto* group = new QGroupBox(QStringLiteral("Mouse"), parent);
    auto* form = new QFormLayout(group);
    auto* gestures = new QCheckBox(QStringLiteral("Mouse gestures"), group);
    gestures->setToolTip(QStringLiteral("Drawn with the right button held: left goes back, right forward, up and down scroll"));
    gestures->setChecked(Browser::shared().profile().mouse.gestures);
    QObject::connect(gestures, &QCheckBox::toggled, gestures, [](bool on) {
        Browser::shared().profile().mouse.gestures = on;
        Browser::shared().saveSoon();
    });
    form->addRow(gestures);
    auto* swipe = new QCheckBox(QStringLiteral("Swipe with two fingers to go back or forward"), group);
    swipe->setChecked(Browser::shared().profile().mouse.historySwipe);
    QObject::connect(swipe, &QCheckBox::toggled, swipe, [](bool on) {
        Browser::shared().profile().mouse.historySwipe = on;
        Browser::shared().saveSoon();
    });
    form->addRow(swipe);
    auto* zoom = new QCheckBox(QStringLiteral("Zoom with Ctrl and the wheel"), group);
    zoom->setChecked(Browser::shared().profile().mouse.wheelZoom);
    QObject::connect(zoom, &QCheckBox::toggled, zoom, [](bool on) {
        Browser::shared().profile().mouse.wheelZoom = on;
        Browser::shared().saveSoon();
    });
    form->addRow(zoom);
    // The engine's own (#718); without it the box could do nothing.
    auto* scroll = new QCheckBox(QStringLiteral("Scroll by pressing the middle button on a page"), group);
    scroll->setToolTip(QStringLiteral("Follows the pointer until the next click. Links still open in a new tab, and in a text field the button pastes selected text."));
    scroll->setChecked(Browser::shared().autoscrolls());
    scroll->setEnabled(Browser::canAutoscroll());
    QObject::connect(scroll, &QCheckBox::toggled, scroll, [](bool on) {
        Browser::shared().profile().mouse.autoscroll = on ? "on" : "off";
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    });
    form->addRow(scroll);
    auto* more = new QPushButton(QStringLiteral("Gestures and buttons…"), group);
    QObject::connect(more, &QPushButton::clicked, group, [group] { ShowGestures(group->window()); });
    form->addRow(more);
    form->setAlignment(more, Qt::AlignLeft);
    return group;
}

} // namespace summit::kde
