// Summit for KDE: Preferences › Browsing › Translation (#952): the rules of
// what is translated without asking or never offered, and the languages'
// files, downloaded ahead of time or removed (common/Translation,
// core/TranslationModels).
#include "Announce.h"
#include "BrowserWindow.h"
#include "EntryProblem.h"

#include "common/Browser.h"
#include "common/Translation.h"
#include "core/EntryProblems.h"

#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Translation;
using Kind = summit::TranslationRule::Kind;

namespace summit::kde {
namespace {

Translation& translator() { return Browser::shared().translation(); }
QString qt(const std::string& text) { return QString::fromStdString(text); }

QPushButton* button(QDialog* parent, QBoxLayout* layout, const QString& text)
{
    auto* made = new QPushButton(text, parent);
    made->setAutoDefault(false);
    layout->addWidget(made);
    return made;
}

class RulesDialog final : public QDialog {
public:
    explicit RulesDialog(QWidget* parent)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("Translation Rules"));
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);
        m_list = new QListWidget(this);
        m_list->setAccessibleName(QStringLiteral("Translation rules"));
        layout->addWidget(m_list, 1);
        auto* buttons = new QHBoxLayout;
        m_remove = button(this, buttons, QStringLiteral("&Remove"));
        buttons->addStretch();
        connect(button(this, buttons, QStringLiteral("Close")), &QPushButton::clicked, this, [this] { close(); });
        layout->addLayout(buttons);
        auto* form = new QFormLayout;
        form->addRow(QStringLiteral("&Always translate:"), languages(Kind::Always));
        form->addRow(QStringLiteral("&Never translate:"), languages(Kind::Never));
        auto* site = new QHBoxLayout;
        m_site = new QLineEdit(this);
        m_site->setPlaceholderText(QStringLiteral("example.com"));
        site->addWidget(m_site, 1);
        auto* add = button(this, site, QStringLiteral("A&dd"));
        auto* label = new QLabel(QStringLiteral("Never translate pages of a &site:"), this);
        label->setBuddy(m_site);
        form->addRow(label, site);
        layout->addLayout(form);
        m_problem = new QLabel(this);
        m_problem->setTextFormat(Qt::PlainText);
        m_problem->setWordWrap(true);
        m_problem->hide();
        layout->addWidget(m_problem);
        connect(add, &QPushButton::clicked, this, [this] { addSite(); });
        connect(m_site, &QLineEdit::returnPressed, this, [this] { addSite(); });
        connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) { m_remove->setEnabled(row >= 0); });
        connect(m_remove, &QPushButton::clicked, this, [this] {
            const int row = m_list->currentRow();
            if (row >= 0 && size_t(row) < m_rules.size())
                change(TranslationRule(m_rules[row]), false);
        });
        show(nullptr);
        resize(520, 440);
    }

private:
    // A language chosen becomes a rule; the box goes back.
    QComboBox* languages(Kind kind)
    {
        auto* box = new QComboBox(this);
        box->addItem(QStringLiteral("Add a Language"), QString());
        for (const auto& code : Translation::languages())
            box->addItem(qt(Translation::languageName(code)), qt(code));
        connect(box, &QComboBox::activated, this, [this, box, kind](int index) {
            const TranslationRule rule { kind, box->itemData(index).toString().toStdString() };
            box->setCurrentIndex(0);
            if (rule.value.empty())
                return;
            change(rule, true);
            announce(box, qt(TranslationRuleText(rule)));
        });
        return box;
    }
    void change(const TranslationRule& rule, bool on)
    {
        auto& preferences = Browser::shared().profile().translation;
        if (on ? AddTranslationRule(preferences, rule) : RemoveTranslationRule(preferences, rule))
            Browser::shared().saveSoon();
        show(on ? &rule : nullptr);
    }
    void addSite()
    {
        const std::string site = summit::CrossSiteCookieSite(m_site->text().toStdString());
        if (refuse(m_site, site.empty() ? summit::desktop::kNotASite : "", m_problem))
            return;
        m_site->clear();
        change({ Kind::NeverSite, site }, true);
    }
    void show(const TranslationRule* select)
    {
        m_list->clear();
        m_rules = TranslationRules(Browser::shared().profile().translation);
        for (const auto& rule : m_rules) {
            auto* item = new QListWidgetItem(qt(TranslationRuleText(rule)), m_list);
            if (select && rule == *select)
                m_list->setCurrentItem(item);
        }
        m_list->viewport()->update();
        m_remove->setEnabled(m_list->currentItem());
    }

    QListWidget* m_list;
    QPushButton* m_remove;
    QLineEdit* m_site;
    QLabel* m_problem;
    std::vector<TranslationRule> m_rules;
};

class PacksDialog final : public QDialog {
public:
    explicit PacksDialog(QWidget* parent)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("Language Packs"));
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);
        m_list = new QTreeWidget(this);
        m_list->setAccessibleName(QStringLiteral("Language packs"));
        m_list->setHeaderLabels({ QStringLiteral("Language"), QStringLiteral("Files") });
        m_list->setRootIsDecorated(false);
        m_list->setUniformRowHeights(true);
        m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        m_list->header()->setStretchLastSection(false);
        for (const auto& pack : translator().packs())
            (new QTreeWidgetItem(m_list, { qt(Translation::languageName(pack.code)) }))->setData(0, Qt::UserRole, qt(pack.code));
        layout->addWidget(m_list, 1);
        m_status = new QLabel(this);
        m_status->setTextFormat(Qt::PlainText);
        m_status->setWordWrap(true);
        layout->addWidget(m_status);
        auto* buttons = new QHBoxLayout;
        m_get = button(this, buttons, QStringLiteral("&Download"));
        m_stop = button(this, buttons, QStringLiteral("&Stop"));
        m_remove = button(this, buttons, QStringLiteral("&Remove"));
        buttons->addStretch();
        connect(button(this, buttons, QStringLiteral("Close")), &QPushButton::clicked, this, [this] { close(); });
        layout->addLayout(buttons);
        connect(m_get, &QPushButton::clicked, this, [this] {
            m_note.clear();
            translator().downloadPack(chosen());
            show();
            m_timer.start(400);
        });
        connect(m_stop, &QPushButton::clicked, this, [this] {
            translator().cancelPack();
            show();
        });
        connect(m_remove, &QPushButton::clicked, this, [this] {
            m_note = translator().removePack(chosen());
            show();
            announce(m_status, qt(m_note));
        });
        connect(m_list, &QTreeWidget::currentItemChanged, this, [this] { show(); });
        connect(&m_timer, &QTimer::timeout, this, [this] {
            if (translator().packDownload().code.empty())
                m_timer.stop();
            show();
        });
        show();
        if (!m_downloading.empty())
            m_timer.start(400);
        resize(520, 440);
    }

private:
    std::string chosen() const
    {
        auto* item = m_list->currentItem();
        return item ? item->data(0, Qt::UserRole).toString().toStdString() : std::string();
    }
    void show()
    {
        const auto packs = translator().packs();
        const auto& download = translator().packDownload();
        const auto ended = std::exchange(m_downloading, download.code);
        bool downloaded = false;
        for (size_t i = 0; i < packs.size(); ++i) {
            const auto& pack = packs[i];
            const auto text = pack.code == download.code ? "Downloading: " + std::to_string(download.bytes / 1000000) + " of "
                    + std::to_string((download.total + 999999) / 1000000) + " MB" : LanguagePackText(pack);
            if (auto* item = m_list->topLevelItem(int(i)); item && item->text(1) != qt(text))
                item->setText(1, qt(text));
            if (pack.code == chosen())
                downloaded = pack.downloaded;
            if (ended != download.code && pack.code == ended && pack.downloaded)
                announce(m_status, qt(Translation::languageName(ended) + " is downloaded"));
        }
        m_status->setText(qt(!download.error.empty() ? download.error : !m_note.empty() ? m_note : LanguagePacksText(packs)));
        const bool idle = download.code.empty() && !chosen().empty();
        m_get->setEnabled(idle && !downloaded);
        m_stop->setEnabled(!download.code.empty());
        m_remove->setEnabled(idle && downloaded);
    }

    QTreeWidget* m_list;
    QLabel* m_status;
    QPushButton *m_get, *m_stop, *m_remove;
    QTimer m_timer { this };
    std::string m_note, m_downloading;
};

} // namespace

void addTranslationRows(QFormLayout* form)
{
    auto* row = new QWidget(form->parentWidget());
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* rules = new QPushButton(QStringLiteral("Translation Rules…"), row);
    auto* packs = new QPushButton(QStringLiteral("Language Packs…"), row);
    layout->addWidget(rules);
    layout->addWidget(packs);
    layout->addStretch();
    form->addRow(row);
    QObject::connect(rules, &QPushButton::clicked, row, [row] { (new RulesDialog(row->window()))->open(); });
    QObject::connect(packs, &QPushButton::clicked, row, [row] { (new PacksDialog(row->window()))->open(); });
}

} // namespace summit::kde
