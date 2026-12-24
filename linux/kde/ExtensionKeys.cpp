// Summit for KDE: Preferences › Shortcuts › Extension Shortcuts (#952): the keys
// of the running extensions' commands, to set, to take away and to give back
// (common/ExtensionKeys.cpp, core/ExtensionShortcut.h).
#include "Announce.h"
#include "BrowserWindow.h"

#include "common/Browser.h"
#include "common/Extensions.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <optional>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Extensions;

namespace summit::kde {
namespace {

using Binding = summit::ExtensionCommandBinding;

Extensions& running() { return Browser::shared().extensions(); }
QString qt(const std::string& text) { return QString::fromStdString(text); }

// Qt's field drops Shift where the key types another character with it
// (Ctrl+Shift+8 becomes "Ctrl+*"): the press itself tells the keys.
class KeysEdit final : public QKeySequenceEdit {
public:
    using QKeySequenceEdit::QKeySequenceEdit;
    std::optional<summit::ExtensionShortcutKeys> keys;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        const int key = event->key();
        if (key != Qt::Key_Control && key != Qt::Key_Shift && key != Qt::Key_Alt && key != Qt::Key_Meta && key != Qt::Key_AltGr)
            keys = ExtensionKeys(*event);
        QKeySequenceEdit::keyPressEvent(event);
    }
};

class KeysDialog final : public QDialog {
public:
    explicit KeysDialog(QWidget* parent)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("Extension Shortcuts"));
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);
        auto* about = new QLabel(QStringLiteral("Summit's own shortcuts come first: keys they use do nothing for an extension."), this);
        about->setWordWrap(true);
        layout->addWidget(about);
        m_list = new QTreeWidget(this);
        m_list->setAccessibleName(QStringLiteral("Extensions' commands"));
        m_list->setHeaderLabels({ QStringLiteral("Extension"), QStringLiteral("Command"), QStringLiteral("Keys"), QStringLiteral("Note") });
        m_list->setRootIsDecorated(false);
        m_list->setUniformRowHeights(true);
        m_list->header()->setSectionResizeMode(1, QHeaderView::Stretch);
        m_list->header()->setStretchLastSection(false);
        layout->addWidget(m_list, 1);
        auto* row = new QHBoxLayout;
        auto* label = new QLabel(QStringLiteral("&New keys:"), this);
        m_edit = new KeysEdit(this);
        label->setBuddy(m_edit);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        m_edit->setMaximumSequenceLength(1);
#endif
        m_edit->setToolTip(QStringLiteral("Press the keys, with Ctrl or Alt."));
        row->addWidget(label);
        row->addWidget(m_edit, 1);
        auto button = [&](const QString& text) {
            auto* made = new QPushButton(text, this);
            made->setAutoDefault(false);
            row->addWidget(made);
            return made;
        };
        m_set = button(QStringLiteral("&Set"));
        m_clear = button(QStringLiteral("No &Keys"));
        m_reset = button(QStringLiteral("&Reset"));
        connect(button(QStringLiteral("Close")), &QPushButton::clicked, this, [this] { close(); });
        layout->addLayout(row);
        m_status = new QLabel(this);
        m_status->setTextFormat(Qt::PlainText);
        m_status->setWordWrap(true);
        m_status->setMinimumHeight(m_status->fontMetrics().lineSpacing() * 2);
        layout->addWidget(m_status);
        // An older engine only lists them.
        const bool can = running().canSetCommandKeys();
        for (QWidget* one : std::initializer_list<QWidget*> { label, m_edit, m_set, m_clear, m_reset })
            one->setVisible(can);
        connect(m_list, &QTreeWidget::currentItemChanged, this, [this] {
            if (m_filling)
                return;
            m_edit->clear();
            m_status->clear();
            buttons();
        });
        connect(m_edit, &QKeySequenceEdit::keySequenceChanged, this, [this](const QKeySequence& sequence) { pressed(sequence); });
        connect(m_set, &QPushButton::clicked, this, [this] { save(m_keys); });
        connect(m_clear, &QPushButton::clicked, this, [this] { save(std::string()); });
        connect(m_reset, &QPushButton::clicked, this, [this] { save(std::nullopt); });
        show();
        if (m_bindings.empty())
            m_status->setText(QStringLiteral("No running extension has commands."));
        resize(700, 420);
    }

private:
    const Binding* chosen() const
    {
        const int row = m_list->indexOfTopLevelItem(m_list->currentItem());
        return row >= 0 && size_t(row) < m_bindings.size() ? &m_bindings[size_t(row)] : nullptr;
    }
    void show()
    {
        const int at = std::max(0, m_list->indexOfTopLevelItem(m_list->currentItem()));
        m_filling = true;
        m_list->clear();
        m_bindings = running().commands();
        for (const auto& binding : m_bindings)
            new QTreeWidgetItem(m_list, { qt(ExtensionDisplayText(binding.extensionName)), qt(ExtensionCommandLabel(binding)),
                binding.keys ? qt(Extensions::keysLabel(*binding.keys)) : QStringLiteral("None"), qt(ExtensionKeysNote(binding, Extensions::keysLabel)) });
        m_list->setCurrentItem(m_list->topLevelItem(at));
        for (int column : { 0, 2, 3 })
            m_list->resizeColumnToContents(column);
        m_filling = false;
        buttons();
    }
    void buttons()
    {
        const auto* binding = running().canSetCommandKeys() ? chosen() : nullptr;
        m_edit->setEnabled(binding);
        m_set->setEnabled(binding && !m_keys.empty());
        m_clear->setEnabled(binding && !binding->shortcut.empty());
        m_reset->setEnabled(binding && binding->shortcut != binding->suggested);
    }
    void pressed(const QKeySequence& sequence)
    {
        m_keys.clear();
        const auto* binding = chosen();
        if (binding && !sequence.isEmpty()) {
            const auto keys = m_edit->keys;
            const auto text = keys ? summit::ExtensionShortcutText(*keys) : std::string();
            const auto problem = text.empty()
                ? std::string("Use Ctrl or Alt, and Shift if you like, with a letter, a digit, an arrow, comma, period or space, or a function key.")
                : ExtensionKeysProblem(m_bindings, *binding, *keys, [](const auto& keys) { return running().keysUsedBy(keys); }, Extensions::keysLabel);
            if (problem.empty())
                m_keys = text;
            m_status->setText(qt(problem.empty() ? text : problem));
            if (keys && keys->key < 0x80) { // the field, too, says Ctrl+Shift+8
                const QSignalBlocker quiet(m_edit);
                Qt::KeyboardModifiers held;
                held.setFlag(Qt::ShiftModifier, keys->modifiers & summit::ExtensionShortcutKeys::Shift);
                held.setFlag(Qt::ControlModifier, keys->modifiers & summit::ExtensionShortcutKeys::Command);
                held.setFlag(Qt::AltModifier, keys->modifiers & summit::ExtensionShortcutKeys::Control);
                const int key = keys->key >= 'a' && keys->key <= 'z' ? keys->key - 32 : keys->key;
                m_edit->setKeySequence(QKeySequence(QKeyCombination(held, Qt::Key(key))));
            }
        }
        buttons();
    }
    void save(const std::optional<std::string>& shortcut)
    {
        const auto* binding = chosen();
        if (!binding)
            return;
        const auto label = ExtensionCommandLabel(*binding);
        running().setCommandKeys(binding->extension, binding->command, shortcut,
            [self = QPointer<KeysDialog>(this), label, shortcut](const std::string& error) {
                if (!self)
                    return;
                self->m_edit->clear();
                self->show();
                const auto said = qt(!error.empty() ? error : !shortcut ? label + " has its own keys again."
                        : shortcut->empty() ? label + " has no keys now." : label + ": " + *shortcut + ".");
                self->m_status->setText(said);
                announce(self->m_status, said);
            });
    }

    QTreeWidget* m_list;
    KeysEdit* m_edit;
    QPushButton *m_set, *m_clear, *m_reset;
    QLabel* m_status;
    std::vector<Binding> m_bindings;
    std::string m_keys;
    bool m_filling = false;
};

} // namespace

void openExtensionKeys(QWidget* parent) { (new KeysDialog(parent->window()))->open(); }

} // namespace summit::kde
