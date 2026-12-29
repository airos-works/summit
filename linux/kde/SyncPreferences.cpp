#include "BrowserWindow.h"
#include "common/Browser.h"
#include "core/SyncPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>

namespace summit::kde {
namespace {
class SyncPage final : public QScrollArea {
public:
    explicit SyncPage(QWidget* parent)
        : QScrollArea(parent), fService(desktop::Browser::shared().syncService()), fPanel(fService)
    {
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        refresh();
        auto* pulse = new QTimer(this);
        connect(pulse, &QTimer::timeout, this, [this] { if (isVisible()) refresh(); });
        pulse->start(300);
    }

private:
    sync::Service* const fService;
    sync::Panel fPanel;
    std::map<std::string, QWidget*> fFields;
    unsigned fPage = 0;

    std::string read(const std::string& id) const
    {
        const auto found = fFields.find(id);
        if (found == fFields.end()) return {};
        if (auto* choice = qobject_cast<QCheckBox*>(found->second)) return choice->isChecked() ? "1" : "0";
        if (auto* picker = qobject_cast<QComboBox*>(found->second)) return picker->currentData().toString().toStdString();
        return static_cast<QLineEdit*>(found->second)->text().toStdString();
    }

    void press(const std::string& action)
    {
        if (desktop::Browser::shared().syncService() != fService) return;
        auto done = [guard = QPointer<SyncPage>(this), action, page = fPage](bool allowed) {
            if (!allowed || !guard || guard->fPage != page || desktop::Browser::shared().syncService() != guard->fService) return;
            guard->fPanel.Press(action, [&](const auto& id) { return guard->read(id); });
            if (action == "connect" || action == "authorize") {
                desktop::Browser::shared().syncSignInReady = [guard] {
                    if (guard && guard->isVisible()) guard->window()->close();
                };
            }
            guard->refresh();
        };
        if (fPanel.NeedsVerification(action, [&](const auto& id) { return read(id); }))
            RunWhenAllowed(this, "sync saved sign-ins", std::move(done));
        else done(true);
    }

    void refresh()
    {
        if (desktop::Browser::shared().syncService() != fService || !fPanel.Refresh()) return;
        ++fPage;
        for (const auto& [id, control] : fFields)
            if (auto* text = qobject_cast<QLineEdit*>(control)) text->clear();
        fFields.clear();
        if (auto* old = takeWidget()) old->deleteLater();
        auto* content = new QWidget(this);
        auto* form = new QFormLayout(content);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        using K = sync::RowKind;
        QHBoxLayout* buttons = nullptr; // of the rows that follow each other
        bool kept = false;
        for (const auto& row : fPanel.Rows()) {
            const auto label = QString::fromStdString(row.label);
            QWidget* input = nullptr;
            // (Those that choose a password are apart from sync's own.)
            const bool keeps = row.id.starts_with("keep-");
            if ((row.kind != K::Primary && row.kind != K::Button) || keeps != kept)
                buttons = nullptr;
            kept = keeps;
            if (row.kind == K::Heading || row.kind == K::Note || row.kind == K::Problem) {
                auto* description = new QLabel(content);
                description->setTextFormat(Qt::PlainText);
                description->setText(label);
                description->setWordWrap(true);
                if (row.kind != K::Note) {
                    auto font = description->font();
                    font.setBold(true);
                    description->setFont(font);
                }
                form->addRow(description);
            } else if (!row.options.empty()) {
                auto* picker = new QComboBox(content);
                for (const auto& option : row.options)
                    picker->addItem(QString::fromStdString(option.label), QString::fromStdString(option.id));
                picker->setCurrentIndex(picker->findData(QString::fromStdString(row.value)));
                if (row.kind == K::Provider)
                    connect(picker, &QComboBox::activated, this, [this] { press("provider"); });
                form->addRow(label, picker);
                input = picker;
            } else if (row.kind == K::Choice) {
                auto* check = new QCheckBox(label, content);
                check->setChecked(row.value == "1");
                form->addRow(check);
                input = check;
            } else if (row.kind == K::Text || row.kind == K::Password) {
                auto* edit = new QLineEdit(content);
                edit->setMaxLength(4096);
                if (row.kind == K::Text) edit->setText(QString::fromStdString(row.value));
                if (row.kind == K::Password) edit->setEchoMode(QLineEdit::Password);
                form->addRow(label, edit);
                input = edit;
            } else {
                auto* button = new QPushButton(label, content);
                button->setAutoDefault(false);
                button->setObjectName(QString::fromStdString("sync-" + row.id));
                connect(button, &QPushButton::clicked, this, [this, id = row.id] { press(id); });
                if (!buttons) {
                    form->addRow(buttons = new QHBoxLayout);
                    buttons->addStretch();
                }
                // The main one first, each as wide as its words.
                buttons->insertWidget(row.kind == K::Primary ? 0 : buttons->count() - 1, button);
            }
            if (input) {
                input->setObjectName(QString::fromStdString("sync-" + row.id));
                fFields[row.id] = input;
            }
        }
        setWidget(content);
        verticalScrollBar()->setValue(0);
        if (isVisible() && fFields.contains("username")) fFields.at("username")->setFocus();
    }
};
}

QWidget* syncPage(QWidget* parent)
{
    return new SyncPage(parent);
}
} // namespace summit::kde
