// Summit for KDE: "Notify Me When This Page Changes…" (#1376) and the watched
// pages in Preferences. common/PageWatches.h does the work.
#include "BrowserWindow.h"
#include "common/Browser.h"
#include "common/PageWatches.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace watches = summit::pagewatch;
using summit::desktop::Browser;
using summit::desktop::PageWatches;
using summit::desktop::Tab;

namespace summit::kde {

namespace {
QString qt(const std::string& text) { return QString::fromStdString(text); }
}

void BrowserWindow::askPageWatch(Tab& tab)
{
    const auto watch = Browser::shared().pageWatches().watched(tab);
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Notify Me When This Page Changes"));
    auto* form = new QFormLayout(dialog);
    auto* about = new QLabel(QStringLiteral("Summit loads the page out of sight while it runs, signed in as this tab is, and compares it. "
                                            "Only fingerprints of its text are kept, on this computer."), dialog);
    about->setWordWrap(true);
    form->addRow(about);
    auto* hours = new QComboBox(dialog);
    for (const int each : watches::kHours) {
        hours->addItem(qt(watches::HoursLabel(each)), each);
        if (watch ? watch->hours == each : each == 24)
            hours->setCurrentIndex(hours->count() - 1);
    }
    form->addRow(QStringLiteral("&Look:"), hours);
    auto* kind = new QComboBox(dialog);
    kind->addItems({ QStringLiteral("Any change"), QStringLiteral("A text that appears"), QStringLiteral("A text that disappears"), QStringLiteral("A price below") });
    if (watch)
        kind->setCurrentIndex(static_cast<int>(watch->condition.kind));
    form->addRow(QStringLiteral("&Tell me of:"), kind);
    auto* words = new QLineEdit(dialog);
    if (watch)
        words->setText(watch->condition.kind == watches::Kind::Below ? QLocale().toString(watch->condition.amount, 'f', 2) : qt(watch->condition.words));
    auto* wordsLabel = new QLabel(dialog);
    wordsLabel->setBuddy(words);
    form->addRow(wordsLabel, words);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto* accept = buttons->addButton(watch ? QStringLiteral("&Change") : QStringLiteral("&Notify Me"), QDialogButtonBox::AcceptRole);
    accept->setDefault(true);
    form->addRow(buttons);
    const auto condition = [kind, words]() -> std::optional<watches::Condition> {
        watches::Condition condition { static_cast<watches::Kind>(kind->currentIndex()) };
        const std::string typed = words->text().trimmed().toStdString();
        if (condition.kind == watches::Kind::Below) {
            const auto amount = watches::ParseAmount(typed);
            if (!amount || *amount <= 0)
                return std::nullopt;
            condition.amount = *amount;
        } else if (condition.kind != watches::Kind::Change) {
            if (typed.empty())
                return std::nullopt;
            condition.words = typed;
        }
        return condition;
    };
    const auto update = [dialog, about, form, words, wordsLabel, kind, accept, condition] {
        wordsLabel->setText(kind->currentIndex() == 3 ? QStringLiteral("&Amount:") : QStringLiteral("Te&xt:"));
        form->setRowVisible(words, kind->currentIndex() != 0);
        // The wrapped text above would give up a line for the new row.
        about->setMinimumHeight(about->heightForWidth(about->width()));
        if (dialog->isVisible())
            QTimer::singleShot(0, dialog, [dialog] { dialog->resize(dialog->width(), std::max(dialog->height(), dialog->minimumSizeHint().height())); });
        accept->setEnabled(condition().has_value());
    };
    connect(kind, &QComboBox::currentIndexChanged, dialog, update);
    connect(words, &QLineEdit::textChanged, dialog, update);
    update();
    if (watch) {
        auto* stop = buttons->addButton(QStringLiteral("&Stop"), QDialogButtonBox::DestructiveRole);
        connect(stop, &QPushButton::clicked, dialog, [dialog, key = watch->key] {
            Browser::shared().pageWatches().stop(key);
            dialog->reject();
        });
    }
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this, dialog, condition, hours, id = tab.id()] {
        const auto chosen = condition();
        if (Tab* tab = m_model ? m_model->find(id) : nullptr; tab && chosen)
            Browser::shared().pageWatches().start(*tab, hours->currentData().toInt(), *chosen);
        dialog->accept();
    });
    dialog->open();
}

QGroupBox* watchedPagesGroup(QWidget* parent)
{
    auto* group = new QGroupBox(QStringLiteral("Pages you hear about when they change"), parent);
    auto* layout = new QVBoxLayout(group);
    auto* about = new QLabel(QStringLiteral("Right-click a page and choose Notify Me When This Page Changes. They are loaded out of sight while Summit runs, "
                                            "not on a metered connection or while Energy Saver saves."), group);
    about->setWordWrap(true);
    layout->addWidget(about);
    auto* list = new QTreeWidget(group);
    list->setHeaderHidden(true);
    list->setRootIsDecorated(false);
    list->setColumnCount(1);
    list->setMaximumHeight(140);
    list->setAccessibleName(QStringLiteral("Watched pages"));
    layout->addWidget(list);
    auto* stop = new QPushButton(QStringLiteral("Stop"), group);
    layout->addWidget(stop, 0, Qt::AlignRight);
    const auto fill = [list, stop] {
        list->clear();
        for (const auto& watch : Browser::shared().pageWatches().list()) {
            auto* item = new QTreeWidgetItem(list, { qt(PageWatches::title(watch)) + QLatin1Char('\n') + qt(PageWatches::detail(watch)) });
            item->setData(0, Qt::UserRole, qt(watch.key));
            item->setToolTip(0, qt(PageWatches::title(watch)));
        }
        stop->setEnabled(list->currentItem());
    };
    fill();
    QObject::connect(list, &QTreeWidget::currentItemChanged, stop, [list, stop] { stop->setEnabled(list->currentItem()); });
    QObject::connect(stop, &QPushButton::clicked, group, [list] {
        if (auto* item = list->currentItem())
            Browser::shared().pageWatches().stop(item->data(0, Qt::UserRole).toString().toStdString());
    });
    auto alive = std::make_shared<bool>(true);
    Browser::shared().pageWatches().onChange(alive, fill);
    QObject::connect(group, &QObject::destroyed, [alive] { });
    return group;
}

} // namespace summit::kde
