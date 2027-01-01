// Summit for KDE: Preferences › Shortcuts (#642, core/Shortcuts.h,
// docs/browser-ui.md "Keyboard shortcuts"): the registry's commands with
// their keys; a command chosen takes new keys from a QKeySequenceEdit. The
// windows put them on their actions (BrowserWindow::applyShortcuts). "Mod"
// is Ctrl here, Option Alt, and Ctrl (air/OS's Control key) Meta.
//
// When a page uses the same keys: a few commands leave them to the page
// (common/PageKeys.h, BrowserWindow::offerKey), as chosen here for each. The
// others always have theirs: the window's shortcuts come before the page.
#include "BrowserWindow.h"
#include "common/PageKeys.h"
#include "core/Commands.h"
#include "core/Shortcuts.h"

#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <string>

using summit::desktop::Browser;
namespace shortcuts = summit::shortcuts;

namespace summit::kde {

namespace {

QString qt(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

struct NamedKey {
    const char* registry;
    Qt::Key key;
};
const NamedKey kNamedKeys[] = {
    { "Tab", Qt::Key_Tab }, { "Space", Qt::Key_Space }, { "Up", Qt::Key_Up }, { "Down", Qt::Key_Down }, { "Left", Qt::Key_Left },
    { "Right", Qt::Key_Right }, { "Home", Qt::Key_Home }, { "End", Qt::Key_End }, { "PageUp", Qt::Key_PageUp },
    { "PageDown", Qt::Key_PageDown }, { "Delete", Qt::Key_Delete }, { "F1", Qt::Key_F1 }, { "F2", Qt::Key_F2 }, { "F3", Qt::Key_F3 },
    { "F4", Qt::Key_F4 }, { "F5", Qt::Key_F5 }, { "F6", Qt::Key_F6 }, { "F7", Qt::Key_F7 }, { "F8", Qt::Key_F8 }, { "F9", Qt::Key_F9 },
    { "F10", Qt::Key_F10 }, { "F11", Qt::Key_F11 }, { "F12", Qt::Key_F12 },
};

std::string Label(std::string_view id)
{
    const auto* command = summit::commands::Find(id);
    return command ? std::string(command->label) : std::string(id);
}

std::string KeysLabel(const std::string& keys)
{
    const auto sequence = ShortcutSequence(keys);
    return sequence.isEmpty() ? std::string("None") : sequence.toString(QKeySequence::NativeText).toStdString();
}

} // namespace

QKeySequence ShortcutSequence(std::string_view shortcut)
{
    const auto keys = shortcuts::Parse(shortcut);
    if (!keys)
        return {};
    int key = 0;
    for (const auto& named : kNamedKeys)
        if (keys->key == named.registry)
            key = named.key;
    // Letters are Qt::Key_A..., and the other characters their own codes.
    if (!key)
        key = static_cast<unsigned char>(keys->key[0]);
    Qt::KeyboardModifiers modifiers = Qt::ControlModifier;
    if (keys->shift)
        modifiers |= Qt::ShiftModifier;
    if (keys->option)
        modifiers |= Qt::AltModifier;
    if (keys->control)
        modifiers |= Qt::MetaModifier;
    return QKeySequence(QKeyCombination(modifiers, static_cast<Qt::Key>(key)));
}

std::string SequenceShortcut(const QKeySequence& sequence)
{
    if (sequence.isEmpty())
        return {};
    const QKeyCombination combination = sequence[0];
    const auto modifiers = combination.keyboardModifiers();
    if (!(modifiers & Qt::ControlModifier))
        return {};
    int key = combination.key();
    if (key == Qt::Key_Backtab)
        key = Qt::Key_Tab;
    shortcuts::Keys keys;
    for (const auto& named : kNamedKeys)
        if (named.key == key)
            keys.key = named.registry;
    if (keys.key.empty()) {
        if (key <= ' ' || key > '~')
            return {};
        keys.key = std::string(1, static_cast<char>(key >= 'a' && key <= 'z' ? key - 32 : key));
    }
    keys.shift = modifiers & Qt::ShiftModifier;
    keys.option = modifiers & Qt::AltModifier;
    keys.control = modifiers & Qt::MetaModifier;
    return shortcuts::Format(keys);
}

namespace {
BrowserWindow* anyWindow()
{
    for (auto* widget : QApplication::topLevelWidgets())
        if (auto* window = qobject_cast<BrowserWindow*>(widget))
            return window;
    return nullptr;
}
} // namespace

bool hasShortcutRow(std::string_view id)
{
    auto* window = anyWindow();
    return !window || window->hasShortcutCommand(id);
}

void showShortcutRow(QWidget* pages, std::string_view id)
{
    auto* tree = pages->findChild<QTreeWidget*>(QStringLiteral("shortcut-commands"));
    if (!tree)
        return;
    // An older search on the page could hide it.
    if (auto* search = pages->findChild<QLineEdit*>(QStringLiteral("shortcut-search")))
        search->clear();
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        auto* item = tree->topLevelItem(i);
        if (item->data(0, Qt::UserRole).toString().toStdString() != id)
            continue;
        tree->setCurrentItem(item);
        tree->scrollToItem(item, QAbstractItemView::PositionAtCenter);
        tree->setFocus(Qt::OtherFocusReason);
        return;
    }
}

// "Use Arc's shortcuts" (#1373): what would change, before anything does.
static bool useArcKeys(QWidget* parent)
{
    auto& settings = Browser::shared().profile().shortcuts;
    const auto plan = shortcuts::PlanArcPreset(settings, hasShortcutRow);
    if (plan.changes.empty() && plan.left.empty()) {
        QMessageBox::information(parent, QStringLiteral("Use Arc’s Shortcuts"), QStringLiteral("Summit has Arc’s keys for every command that can have them."));
        return false;
    }
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("Use Arc’s Shortcuts"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* about = new QLabel(plan.changes.empty() ? QStringLiteral("Nothing would change. These are left as they are:")
                                                  : QStringLiteral("These keys change. Reset All gives every command its own keys back."), &dialog);
    about->setWordWrap(true);
    layout->addWidget(about);
    auto* list = new QTreeWidget(&dialog);
    list->setRootIsDecorated(false);
    list->setHeaderLabels({ QStringLiteral("Command"), QStringLiteral("Now"), QStringLiteral("Then") });
    list->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    list->setAccessibleName(QStringLiteral("Keys that change"));
    for (const auto& change : plan.changes)
        new QTreeWidgetItem(list, { qt(Label(change.id)), qt(KeysLabel(change.from)), qt(KeysLabel(change.to)) });
    // Why a key is left out, in full below the list: each reason once.
    std::vector<std::pair<std::string, QStringList>> reasons;
    for (const auto& left : plan.left) {
        new QTreeWidgetItem(list, { qt(Label(left.id)), qt(KeysLabel(shortcuts::ShortcutFor(settings, left.id))), QStringLiteral("Left as it is") });
        auto found = std::find_if(reasons.begin(), reasons.end(), [&](const auto& reason) { return reason.first == left.why; });
        if (found == reasons.end())
            found = reasons.insert(reasons.end(), { left.why, {} });
        found->second << qt(KeysLabel(left.keys));
    }
    layout->addWidget(list, 1);
    for (const auto& [why, keys] : reasons) {
        auto* label = new QLabel(QStringLiteral("Left out: %1. %2").arg(keys.join(QStringLiteral(", ")), qt(why)), &dialog);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        layout->addWidget(label);
    }
    auto* buttons = new QDialogButtonBox(plan.changes.empty() ? QDialogButtonBox::Close : QDialogButtonBox::Cancel, &dialog);
    if (!plan.changes.empty())
        buttons->addButton(QStringLiteral("&Use Them"), QDialogButtonBox::AcceptRole)->setDefault(true);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(dialog.fontMetrics().averageCharWidth() * 90, dialog.fontMetrics().lineSpacing() * 26);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    settings = plan.settings;
    return true;
}

QWidget* shortcutsPage(QWidget* parent)
{
    auto* page = new QWidget(parent);
    auto* layout = new QVBoxLayout(page);
    auto* about = new QLabel(QStringLiteral("The keys of Summit's commands, in its menus and everywhere in its windows. Copy, Paste, "
                                            "Quit and switching tabs keep theirs. Summit's commands have their keys even where a "
                                            "page uses the same ones, except for Find, Reload, zoom, Save and Print, where you choose.\n\n"
                                            "In the address field, Alt+Enter opens in a new tab, and "
                                            "Ctrl+Enter puts www. and .com around a word."), page);
    about->setWordWrap(true);
    layout->addWidget(about);
    auto* search = new QLineEdit(page);
    search->setObjectName(QStringLiteral("shortcut-search"));
    search->setPlaceholderText(QStringLiteral("Search commands or keys"));
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    auto* tree = new QTreeWidget(page);
    tree->setObjectName(QStringLiteral("shortcut-commands"));
    tree->setColumnCount(2);
    tree->setHeaderLabels({ QStringLiteral("Command"), QStringLiteral("Keys") });
    tree->setRootIsDecorated(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addWidget(tree, 1);
    // The keys for the chosen command.
    auto* row = new QHBoxLayout;
    auto* keysLabel = new QLabel(QStringLiteral("New keys:"), page);
    auto* edit = new QKeySequenceEdit(page);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    edit->setMaximumSequenceLength(1);
#endif
    edit->setToolTip(QStringLiteral("Press the keys, with Ctrl."));
    auto* set = new QPushButton(QStringLiteral("Set"), page);
    auto* clear = new QPushButton(QStringLiteral("No Keys"), page);
    auto* reset = new QPushButton(QStringLiteral("Reset"), page);
    auto* resetAll = new QPushButton(QStringLiteral("Reset All…"), page);
    row->addWidget(keysLabel);
    row->addWidget(edit, 1);
    row->addWidget(set);
    row->addWidget(clear);
    row->addWidget(reset);
    row->addStretch();
    auto* arc = new QPushButton(QStringLiteral("Use &Arc’s Shortcuts…"), page);
    row->addWidget(arc);
    row->addWidget(resetAll);
    layout->addLayout(row);
    auto* pageRow = new QHBoxLayout;
    auto* pageLabel = new QLabel(QStringLiteral("When a page uses the same &keys:"), page);
    auto* policy = new QComboBox(page);
    for (const auto& [text, choice] : { std::pair { "The page's", shortcuts::Policy::Page },
             { "Press again for Summit's", shortcuts::Policy::Ask }, { "Summit's command", shortcuts::Policy::Browser } })
        policy->addItem(QString::fromUtf8(text), qt(std::string(shortcuts::PolicyName(choice))));
    pageLabel->setBuddy(policy);
    policy->setToolTip(QStringLiteral("For Find, Reload, zoom, Save and Print. Summit's commands stay in the menus, and F3 and F5 are always Summit's."));
    pageRow->addWidget(pageLabel);
    pageRow->addWidget(policy);
    pageRow->addStretch();
    layout->addLayout(pageRow);
    auto* status = new QLabel(page);
    status->setWordWrap(true);
    // Room for two lines, so the row above does not move as it changes.
    status->setMinimumHeight(status->fontMetrics().lineSpacing() * 2);
    layout->addWidget(status);
    auto* extensions = new QPushButton(QStringLiteral("Extension Shortcuts…"), page);
    layout->addWidget(extensions, 0, Qt::AlignLeft);
    QObject::connect(extensions, &QPushButton::clicked, page, [page] { openExtensionKeys(page); });

    // The commands this interface has.
    for (const auto* command : shortcuts::Editable()) {
        if (!hasShortcutRow(command->id))
            continue;
        auto* item = new QTreeWidgetItem(tree, { qt(std::string(command->label)), QString() });
        item->setData(0, Qt::UserRole, qt(std::string(command->id)));
        item->setData(0, Qt::UserRole + 1, qt(std::string(command->synonyms)));
    }
    auto selectedId = [tree]() -> std::string {
        auto* item = tree->currentItem();
        return item ? item->data(0, Qt::UserRole).toString().toStdString() : std::string();
    };
    auto refresh = [tree, search, set, clear, reset, resetAll, edit, policy, pageLabel, selectedId] {
        const auto& settings = Browser::shared().profile().shortcuts;
        const QString filter = search->text().trimmed();
        bool anyCustom = false;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            auto* item = tree->topLevelItem(i);
            const auto id = item->data(0, Qt::UserRole).toString().toStdString();
            const bool custom = shortcuts::Customized(settings, id);
            anyCustom = anyCustom || custom;
            item->setText(1, qt(KeysLabel(shortcuts::ShortcutFor(settings, id)) + (custom ? " (changed)" : "")));
            const QString haystack = item->text(0) + QLatin1Char(' ') + item->text(1) + QLatin1Char(' ') + item->data(0, Qt::UserRole + 1).toString();
            item->setHidden(!filter.isEmpty() && !haystack.contains(filter, Qt::CaseInsensitive));
        }
        const auto id = selectedId();
        set->setEnabled(!id.empty() && !edit->keySequence().isEmpty());
        clear->setEnabled(!id.empty() && !shortcuts::ShortcutFor(settings, id).empty());
        reset->setEnabled(!id.empty() && shortcuts::Customized(settings, id));
        const auto ids = summit::desktop::PageKeyCommands();
        const bool choice = std::find(ids.begin(), ids.end(), id) != ids.end();
        policy->setCurrentIndex(policy->findData(qt(std::string(shortcuts::PolicyName(choice ? shortcuts::PolicyFor(settings, id) : shortcuts::Policy::Browser)))));
        policy->setEnabled(choice);
        pageLabel->setEnabled(choice);
        resetAll->setEnabled(anyCustom || std::any_of(ids.begin(), ids.end(), [&](auto each) { return settings.policies.contains(std::string(each)); }));
    };
    auto saved = [refresh, status](const std::string& text) {
        Browser::shared().saveSoon();
        Browser::shared().shortcutsChanged();
        status->setText(qt(text));
        refresh();
    };
    QObject::connect(search, &QLineEdit::textChanged, page, refresh);
    QObject::connect(tree, &QTreeWidget::currentItemChanged, page, [edit, refresh, status] {
        edit->clear();
        status->clear();
        refresh();
    });
    // What the keys would do, as they are pressed.
    QObject::connect(edit, &QKeySequenceEdit::keySequenceChanged, page, [edit, status, set, selectedId](const QKeySequence& sequence) {
        const auto id = selectedId();
        if (sequence.isEmpty() || id.empty()) {
            set->setEnabled(false);
            return;
        }
        // One combination: the last pressed (the edit would collect four).
        if (sequence.count() > 1) {
            edit->setKeySequence(QKeySequence(sequence[sequence.count() - 1]));
            return;
        }
        const auto shortcut = SequenceShortcut(sequence);
        std::string text;
        bool usable = false;
        if (shortcut.empty())
            text = "Use Ctrl with a letter, a digit or another key, and Shift or Alt if you like.";
        else if (const auto kept = shortcuts::Protected(shortcut); !kept.empty())
            text = KeysLabel(shortcut) + " is kept for " + std::string(kept) + ".";
        else {
            text = KeysLabel(shortcut);
            if (const auto conflict = shortcuts::ConflictText(Browser::shared().profile().shortcuts, id, shortcut); !conflict.empty())
                text += ": " + conflict;
            usable = true;
        }
        status->setText(qt(text));
        set->setEnabled(usable);
    });
    QObject::connect(set, &QPushButton::clicked, page, [edit, status, saved, selectedId] {
        const auto id = selectedId();
        const auto shortcut = SequenceShortcut(edit->keySequence());
        if (id.empty() || shortcut.empty())
            return;
        const auto result = shortcuts::Assign(Browser::shared().profile().shortcuts, id, shortcut);
        if (!result.ok) {
            status->setText(qt(result.error));
            return;
        }
        std::string text = Label(id) + ": " + KeysLabel(shortcut) + ".";
        if (!result.takenFrom.empty())
            text += " " + Label(result.takenFrom) + " has no keys now.";
        edit->clear();
        saved(text);
    });
    QObject::connect(clear, &QPushButton::clicked, page, [saved, selectedId] {
        const auto id = selectedId();
        shortcuts::Assign(Browser::shared().profile().shortcuts, id, "");
        saved(Label(id) + " has no keys now.");
    });
    QObject::connect(policy, &QComboBox::activated, page, [policy, saved, selectedId](int) {
        const auto id = selectedId();
        const auto choice = shortcuts::ParsePolicy(policy->currentData().toString().toStdString());
        if (id.empty() || !choice)
            return;
        shortcuts::SetPolicy(Browser::shared().profile().shortcuts, id, *choice);
        saved({});
    });
    QObject::connect(reset, &QPushButton::clicked, page, [saved, selectedId] {
        const auto id = selectedId();
        shortcuts::Reset(Browser::shared().profile().shortcuts, id);
        saved(Label(id) + " has its own keys again.");
    });
    QObject::connect(arc, &QPushButton::clicked, page, [page, saved] {
        if (useArcKeys(page))
            saved("Summit uses Arc’s shortcuts now.");
    });
    QObject::connect(resetAll, &QPushButton::clicked, page, [page, saved] {
        if (QMessageBox::question(page, QStringLiteral("Reset All Shortcuts?"), QStringLiteral("Every command gets its own keys back."),
                QMessageBox::Reset | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Reset)
            return;
        shortcuts::ResetAll(Browser::shared().profile().shortcuts);
        saved("Every command has its own keys again.");
    });
    refresh();
    return page;
}

} // namespace summit::kde
