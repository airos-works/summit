// Summit for KDE: search in Preferences (#727). core/SettingsIndex knows every
// setting and other words for it; what matches is listed in place of the
// pages, and choosing a row goes to the setting and highlights it. The
// commands that match follow, and lead to their rows in Shortcuts (#1275).
#include "Announce.h"
#include "BrowserWindow.h"
#include "SettingsPages.h"

#include "common/Browser.h"
#include "core/Commands.h"
#include "core/SettingsIndex.h"
#include "core/Shortcuts.h"

#include <QAbstractButton>
#include <QAccessible>
#include <QComboBox>
#include <QDialog>
#include <QGroupBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace settings = summit::settings;

namespace summit::kde {
namespace {

QString text(std::string_view from) { return QString::fromUtf8(from.data(), static_cast<qsizetype>(from.size())); }

// A frame around the setting that was chosen, for two seconds.
class Highlight final : public QWidget {
public:
    explicit Highlight(QWidget* over)
        : QWidget(over->parentWidget())
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(over->geometry().adjusted(-4, -4, 4, 4).intersected(parentWidget()->rect()));
        show();
        raise();
        QTimer::singleShot(2000, this, &QWidget::deleteLater);
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto color = palette().color(QPalette::Highlight);
        painter.setPen(QPen(color, 2));
        color.setAlpha(50);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 5, 5);
    }
};

// The widget on a page whose text is the wanted one: a check box or button, a
// form row's label or a group's title.
QWidget* findRow(QWidget* page, std::string_view wanted)
{
    QWidget* best = nullptr;
    int quality = 0;
    for (auto* widget : page->findChildren<QWidget*>()) {
        QString shown;
        if (auto* button = qobject_cast<QAbstractButton*>(widget)) shown = button->text();
        else if (auto* label = qobject_cast<QLabel*>(widget)) shown = label->text();
        else if (auto* group = qobject_cast<QGroupBox*>(widget)) shown = group->title();
        if (shown.isEmpty() || !widget->isVisibleTo(page)) continue;
        if (const int match = settings::RowMatch(shown.toStdString(), wanted); match > quality) {
            best = widget;
            quality = match;
            if (match == 2) break;
        }
    }
    return best;
}

void goTo(SettingsPages* pages, const settings::Setting& setting)
{
    pages->show(desktop::preferencesPage(settings::SectionOn(setting, settings::kKDE)));
    auto* page = pages->current();
    // After the page has its layout: it may never have been shown.
    QTimer::singleShot(0, page, [page, &setting] {
        auto* row = findRow(page, settings::RowOn(setting, settings::kKDE));
        if (!row) return;
        // A form row's label stands for its field.
        auto* label = qobject_cast<QLabel*>(row);
        QWidget* field = label && label->buddy() ? label->buddy() : row;
        for (auto* parent = row->parentWidget(); parent; parent = parent->parentWidget())
            if (auto* scroll = qobject_cast<QScrollArea*>(parent)) {
                scroll->ensureWidgetVisible(row, 20, 60);
                break;
            }
        if (field->focusPolicy() == Qt::NoFocus)
            for (auto* child : field->findChildren<QWidget*>())
                if (child->focusPolicy() != Qt::NoFocus && child->isEnabled() && child->isVisibleTo(field)) {
                    field = child;
                    break;
                }
        field->setFocus(Qt::OtherFocusReason);
        new Highlight(row);
    });
}

class Search final : public QLineEdit {
public:
    Search(SettingsPages* pages, QStackedWidget* stack, QListWidget* results, QLabel* none)
        : QLineEdit(stack->parentWidget()), fPages(pages), fStack(stack), fResults(results), fNone(none)
    {
        setPlaceholderText(QStringLiteral("Search settings and commands"));
        setAccessibleName(QStringLiteral("Search settings and commands"));
        setClearButtonEnabled(true);
        setMaxLength(256);
        connect(this, &QLineEdit::textChanged, this, [this] { list(); });
        connect(results, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) { choose(item); });
        connect(results, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { choose(item); });
    }

private:
    void list()
    {
        fResults->clear();
        const auto typed = text().trimmed();
        const auto found = settings::Search(typed.toStdString(), settings::kKDE, 20,
            [](const settings::Setting& setting) { return !desktop::Browser::shared().settingHidden(setting.id); });
        for (const auto& result : found) {
            auto* item = new QListWidgetItem(kde::text(result.setting->label) + QLatin1Char('\n')
                + kde::text(settings::SectionName(desktop::preferencesPage(settings::SectionOn(*result.setting, settings::kKDE)))), fResults);
            item->setData(Qt::UserRole, QVariant::fromValue(static_cast<void*>(const_cast<settings::Setting*>(result.setting))));
        }
        const auto commands = settings::SearchCommands(typed.toStdString(), 10, hasShortcutRow);
        if (!commands.empty()) {
            // A heading, which the arrow keys pass over.
            auto* title = new QListWidgetItem(QStringLiteral("Commands"), fResults);
            title->setFlags(Qt::NoItemFlags);
            auto font = title->font();
            font.setBold(true);
            title->setFont(font);
            title->setForeground(palette().color(QPalette::Active, QPalette::Text));
        }
        for (const auto& result : commands) {
            const auto keys = ShortcutSequence(summit::shortcuts::ShortcutFor(desktop::Browser::shared().profile().shortcuts, result.command->id));
            auto* item = new QListWidgetItem(kde::text(result.command->label) + QLatin1Char('\n')
                + (keys.isEmpty() ? QStringLiteral("No keys") : keys.toString(QKeySequence::NativeText)), fResults);
            item->setData(Qt::UserRole + 1, QByteArray(result.command->id.data(), static_cast<qsizetype>(result.command->id.size())));
        }
        const bool nothing = found.empty() && commands.empty();
        // The first that is no heading.
        if (!nothing) fResults->setCurrentRow(found.empty() ? 1 : 0);
        fStack->setCurrentWidget(typed.isEmpty() ? static_cast<QWidget*>(fPages) : nothing ? static_cast<QWidget*>(fNone) : fResults);
        if (typed.isEmpty()) return;
        setAccessibleDescription(QString::fromStdString(settings::FoundText(found.size(), commands.size())));
        QAccessibleEvent changed(this, QAccessible::DescriptionChanged);
        QAccessible::updateAccessibility(&changed);
    }

    void choose(QListWidgetItem* item)
    {
        if (!item) return;
        // clear() empties the list, and the item with it.
        const auto* setting = static_cast<const settings::Setting*>(item->data(Qt::UserRole).value<void*>());
        const auto command = item->data(Qt::UserRole + 1).toByteArray().toStdString();
        if (!setting && command.empty()) return;
        clear();
        if (setting) return goTo(fPages, *setting);
        fPages->show("shortcuts");
        // After the page has its layout: it may never have been shown.
        QTimer::singleShot(0, fPages, [pages = fPages, command] { showShortcutRow(pages, command); });
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        const int key = event->key();
        const bool listed = fStack->currentWidget() == fResults;
        if (key == Qt::Key_Escape && !text().isEmpty()) return clear();
        // Never the dialog's default button.
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            if (listed) choose(fResults->currentItem());
            return;
        }
        if (listed && (key == Qt::Key_Down || key == Qt::Key_Up || key == Qt::Key_PageDown || key == Qt::Key_PageUp)) {
            QCoreApplication::sendEvent(fResults, event);
            // The focus stays in this field.
            if (auto* item = fResults->currentItem()) announce(this, item->text().replace(QLatin1Char('\n'), item->data(Qt::UserRole + 1).isValid() ? QStringLiteral(", command, ") : QStringLiteral(", ")), true);
            return;
        }
        QLineEdit::keyPressEvent(event);
    }

    SettingsPages* const fPages;
    QStackedWidget* const fStack;
    QListWidget* const fResults;
    QLabel* const fNone;
};

} // namespace

void showSetting(SettingsPages* pages, const std::string& id)
{
    if (const auto* setting = settings::Find(id))
        goTo(pages, *setting);
}

QWidget* addPreferencesSearch(QDialog* dialog, QVBoxLayout* layout, SettingsPages* pages)
{
    auto* stack = new QStackedWidget(dialog);
    auto* results = new QListWidget(stack);
    results->setAccessibleName(QStringLiteral("Settings and commands found"));
    results->setUniformItemSizes(true);
    results->setSpacing(2);
    auto* none = new QLabel(QStringLiteral("Nothing found"), stack);
    none->setAlignment(Qt::AlignCenter);
    stack->addWidget(pages);
    stack->addWidget(results);
    stack->addWidget(none);
    auto* search = new Search(pages, stack, results, none);
    layout->addWidget(search);
    layout->addWidget(stack);
    QWidget::setTabOrder(search, results);
    auto* find = new QShortcut(QKeySequence::Find, dialog);
    QObject::connect(find, &QShortcut::activated, search, [search] {
        search->setFocus(Qt::ShortcutFocusReason);
        search->selectAll();
    });
    search->setFocus();
    return results;
}

} // namespace summit::kde
