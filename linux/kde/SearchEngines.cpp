// Summit for KDE: search engines of the user's own in Preferences, a page's
// own engine (OpenSearch), and searching one site from the address field
// (#721, core/SiteSearch.h). The rules are the core's; the address field's
// shared part is common/AddressField.cpp.
#include "BrowserWindow.h"
#include "Announce.h"

#include "core/Address.h"
#include "core/SearchSuggest.h"
#include "core/SiteSearch.h"

#include <algorithm>
#include <QAccessible>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::kde {
namespace {

Browser& browser() { return Browser::shared(); }

QString qt(const std::string& text) { return QString::fromStdString(text); }

// ---------------------------------------------------------------- Add and Edit

void showEngineDialog(QWidget* parent, const summit::CustomEngine& engine, std::function<void()> saved)
{
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setWindowTitle(engine.id.empty() ? QStringLiteral("Add Search Engine") : QStringLiteral("Edit Search Engine"));
    auto* layout = new QVBoxLayout(dialog);
    auto* form = new QFormLayout;
    auto* name = new QLineEdit(qt(engine.name), dialog);
    auto* keyword = new QLineEdit(qt(engine.keyword), dialog);
    keyword->setPlaceholderText(QStringLiteral("Optional"));
    auto* address = new QLineEdit(qt(engine.address), dialog);
    address->setPlaceholderText(QStringLiteral("https://example.com/search?q=%s"));
    address->setMinimumWidth(360);
    form->addRow(QStringLiteral("&Name:"), name);
    form->addRow(QStringLiteral("&Keyword:"), keyword);
    form->addRow(QStringLiteral("&Address:"), address);
    layout->addLayout(form);
    auto* note = new QLabel(QStringLiteral("To search it, type its keyword in the address field and press Tab. "
        "In its address, %s stands for what you search for."), dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* problem = new QLabel(dialog);
    problem->setWordWrap(true);
    problem->setTextFormat(Qt::PlainText);
    QFont bold = problem->font();
    bold.setBold(true);
    problem->setFont(bold);
    problem->hide();
    layout->addWidget(problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
    layout->addWidget(buttons);
    for (auto* field : { name, keyword, address })
        QObject::connect(field, &QLineEdit::textEdited, problem, &QWidget::hide);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=, saved = std::move(saved)] {
        auto changed = engine;
        changed.name = name->text().toStdString();
        changed.keyword = keyword->text().toStdString();
        changed.address = address->text().toStdString();
        if (const auto wrong = browser().profile().SaveCustomEngine(changed); !wrong.empty()) {
            problem->setText(qt(wrong));
            problem->show();
            announce(problem, problem->text(), true);
            return;
        }
        browser().saveSoon();
        dialog->accept();
        if (saved)
            saved();
    });
    name->setFocus();
    dialog->show();
}

} // namespace

// ---------------------------------------------------------------- Preferences

QGroupBox* addSearchEngineRows(QWidget* dialog, QFormLayout* browsing)
{
    auto* search = new QComboBox(dialog);
    browsing->addRow(QStringLiteral("Search engine:"), search);
    // #624: private windows' own engine, never an extension's.
    auto* privateSearch = new QComboBox(dialog);
    browsing->addRow(QStringLiteral("Private windows:"), privateSearch);
    // #722: what Return does with an address that is open.
    auto* open = new QCheckBox(QStringLiteral("Return goes to an open tab first"), dialog);
    open->setToolTip(QStringLiteral("When the typed address is open in this window, Summit switches to its tab."));
    open->setChecked(browser().profile().openTabFirst);
    QObject::connect(open, &QCheckBox::toggled, dialog, [](bool on) {
        browser().profile().openTabFirst = on;
        browser().saveSoon();
    });
    browsing->addRow(QString(), open);
    // #825: off unless the person turns it on, as what is typed goes to the engine.
    auto* suggest = new QCheckBox(QStringLiteral("Show suggestions from the search engine"), dialog);
    suggest->setChecked(browser().profile().searchSuggestions);
    QObject::connect(suggest, &QCheckBox::toggled, dialog, [](bool on) {
        browser().profile().searchSuggestions = on;
        browser().saveSoon();
    });
    browsing->addRow(QString(), suggest);
    auto* suggestNote = new QLabel(dialog);
    suggestNote->setWordWrap(true);
    browsing->addRow(QString(), suggestNote);
    auto nameEngine = [suggest, suggestNote] {
        const auto note = qt(summit::SearchSuggestionsNote(summit::CurrentSearchEngine()));
        suggestNote->setText(note);
        suggest->setAccessibleDescription(note);
    };

    auto* group = new QGroupBox(QStringLiteral("Your Search Engines"), dialog);
    auto* layout = new QVBoxLayout(group);
    auto* note = new QLabel(QStringLiteral("Type a site's address or an engine's keyword in the address field and press Tab to search only there."), group);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* list = new QTreeWidget(group);
    list->setAccessibleName(QStringLiteral("Your Search Engines"));
    list->setHeaderLabels({ QStringLiteral("Name"), QStringLiteral("Keyword"), QStringLiteral("Address") });
    list->setRootIsDecorated(false);
    list->setMinimumHeight(110);
    list->header()->setStretchLastSection(true);
    layout->addWidget(list);
    auto* row = new QHBoxLayout;
    auto* add = new QPushButton(QStringLiteral("Add Search Engine…"), group);
    auto* edit = new QPushButton(QStringLiteral("Edit…"), group);
    auto* remove = new QPushButton(QStringLiteral("Remove"), group);
    for (auto* button : { add, edit, remove }) {
        button->setAutoDefault(false);
        row->addWidget(button);
    }
    row->addStretch();
    layout->addLayout(row);

    auto fill = [search, privateSearch, list, edit, remove, nameEngine] {
        const auto& profile = browser().profile();
        const QSignalBlocker quiet(search), quietPrivate(privateSearch);
        search->clear();
        privateSearch->clear();
        privateSearch->addItem(QStringLiteral("Same as above"), QString());
        list->clear();
        for (const auto& engine : summit::SearchEngines()) {
            search->addItem(qt(engine.name), qt(engine.id));
            if (!engine.id.starts_with("extension:"))
                privateSearch->addItem(qt(engine.name), qt(engine.id));
            if (const auto own = profile.customEngines.find(engine.id); own != profile.customEngines.end()) {
                auto* item = new QTreeWidgetItem(list, { qt(own->second.name), qt(own->second.keyword), qt(own->second.address) });
                item->setData(0, Qt::UserRole, qt(engine.id));
                item->setToolTip(2, qt(own->second.address));
            }
        }
        search->setCurrentIndex(std::max(0, search->findData(qt(summit::CurrentSearchEngine().id))));
        privateSearch->setCurrentIndex(std::max(0, privateSearch->findData(qt(profile.privateSearchEngine))));
        for (auto* button : { edit, remove })
            button->setEnabled(false);
        nameEngine();
    };
    fill();
    QObject::connect(search, &QComboBox::currentIndexChanged, dialog, [search, nameEngine](int index) {
        if (index < 0)
            return;
        browser().profile().ChooseSearchEngine(search->itemData(index).toString().toStdString());
        browser().saveSoon();
        nameEngine();
    });
    QObject::connect(privateSearch, &QComboBox::currentIndexChanged, dialog, [privateSearch](int index) {
        if (index < 0)
            return;
        auto& profile = browser().profile();
        profile.privateSearchEngine = privateSearch->itemData(index).toString().toStdString();
        profile.ApplySearchSettings();
        browser().saveSoon();
    });
    QObject::connect(list, &QTreeWidget::itemSelectionChanged, group, [list, edit, remove] {
        for (auto* button : { edit, remove })
            button->setEnabled(!list->selectedItems().isEmpty());
    });
    auto ask = [group, fill](const summit::CustomEngine& engine) {
        showEngineDialog(group, engine, [guard = QPointer<QGroupBox>(group), fill] {
            if (guard)
                fill();
        });
    };
    auto editChosen = [list, ask] {
        const auto& engines = browser().profile().customEngines;
        auto* item = list->currentItem();
        if (const auto found = item ? engines.find(item->data(0, Qt::UserRole).toString().toStdString()) : engines.end(); found != engines.end())
            ask(found->second);
    };
    QObject::connect(add, &QPushButton::clicked, group, [ask] { ask({}); });
    QObject::connect(edit, &QPushButton::clicked, group, editChosen);
    QObject::connect(list, &QTreeWidget::itemActivated, group, editChosen);
    QObject::connect(remove, &QPushButton::clicked, group, [list, fill] {
        auto* item = list->currentItem();
        if (item && browser().profile().RemoveCustomEngine(item->data(0, Qt::UserRole).toString().toStdString())) {
            browser().saveSoon();
            fill();
        }
    });
    return group;
}

// ---------------------------------------------------------------- a page's engine

void BrowserWindow::addSearchEngine()
{
    auto* tab = selectedTab();
    if (!browser().canAddSearchEngine(tab)) {
        showNotice(m_model->isPrivate() ? QStringLiteral("Not in private windows.") : QStringLiteral("Open a web page first."));
        return;
    }
    auto read = [guard = QPointer<BrowserWindow>(this), id = tab->id()](const summit::OpenSearchLink& link) {
        auto* tab = guard && guard->m_model ? guard->m_model->find(id) : nullptr;
        if (!tab)
            return;
        browser().readSearchEngine(*tab, link, [guard](std::optional<summit::CustomEngine> engine, std::string error) {
            if (!guard)
                return;
            if (!engine) {
                guard->showNotice(qt(error));
                return;
            }
            showEngineDialog(guard, *engine, [guard] {
                if (guard)
                    guard->showNotice(QStringLiteral("Search engine added."));
            });
        });
    };
    browser().findSearchEngines(*tab, [guard = QPointer<BrowserWindow>(this), read](std::vector<summit::OpenSearchLink> links) {
        if (!guard)
            return;
        if (links.empty()) {
            guard->showNotice(QStringLiteral("This page offers no search engine. Add one by its address in Settings."));
            return;
        }
        if (links.size() == 1) {
            read(links.front());
            return;
        }
        QStringList names;
        for (const auto& link : links)
            names << QStringLiteral("%1. %2").arg(names.size() + 1).arg(qt(link.title.empty() ? link.url : link.title));
        auto* dialog = new QInputDialog(guard);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowModality(Qt::WindowModal);
        dialog->setWindowTitle(QStringLiteral("Add Search Engine"));
        dialog->setLabelText(QStringLiteral("This page offers several:"));
        dialog->setOption(QInputDialog::UseListViewForComboBoxItems);
        dialog->setComboBoxItems(names);
        QObject::connect(dialog, &QInputDialog::textValueSelected, guard, [names, links, read](const QString& chosen) {
            if (const auto index = names.indexOf(chosen); index >= 0)
                read(links[index]);
        });
        dialog->show();
    });
}

// ---------------------------------------------------------------- one site

// The chip before the address, for the site being searched.
void BrowserWindow::showSiteSearch()
{
    const auto label = m_model ? m_model->siteSearch().Label() : std::string();
    // Highlight's colours, as they are now (the scheme can change).
    m_siteChip->setStyleSheet(QStringLiteral("QLabel { background: palette(highlight); color: palette(highlighted-text); "
        "font-weight: bold; padding: 2px 8px; border-radius: 6px; margin-right: 4px; }"));
    m_siteChip->setTextFormat(Qt::PlainText);
    // In a narrow window the end of the name, within what the field can give:
    // a toolbar that is too full drops the field, and the search with it.
    if (!m_siteChipAction->isVisible())
        m_siteChip->setText(m_siteChip->fontMetrics().elidedText(qt(label), Qt::ElideLeft,
            std::clamp(m_address->width() - std::max(m_address->minimumWidth(), m_address->minimumSizeHint().width()) - 30, 16, 220)));
    m_siteChip->setToolTip(QStringLiteral("Backspace in the empty field, or Escape, searches everywhere again."));
    m_siteChipAction->setVisible(!label.empty());
    // The field's new place, for the list under it.
    if (auto* layout = m_address->parentWidget()->layout())
        layout->activate();
    m_address->setPlaceholderText(label.empty() ? QStringLiteral("Search or enter an address") : QStringLiteral("What to search for"));
    m_address->setAccessibleName(label.empty() ? QStringLiteral("Address and search") : qt(label));
    QAccessibleEvent changed(m_address, QAccessible::NameChanged);
    QAccessible::updateAccessibility(&changed);
}

bool BrowserWindow::enterSiteSearch(const std::string& text)
{
    if (text.empty() || !m_model->enterSiteSearch(text))
        return false;
    m_editingAddress = true;
    m_settingAddress = true;
    m_address->clear();
    m_settingAddress = false;
    m_typed.clear();
    hideSuggestions();
    showSiteSearch();
    m_address->setFocus();
    return true;
}

void BrowserWindow::leaveSiteSearch()
{
    if (!m_model || !m_model->siteSearch().Active())
        return;
    m_model->siteSearch().Leave();
    showSiteSearch();
}

bool BrowserWindow::siteSearchKey(QKeyEvent* key)
{
    if (!m_model || key->modifiers() & ~Qt::KeypadModifier)
        return false;
    if (key->key() == Qt::Key_Tab)
        return enterSiteSearch(m_address->text().toStdString());
    if (key->key() != Qt::Key_Backspace || !m_model->siteSearch().Backspace(m_address->text().isEmpty()))
        return false;
    const auto typed = qt(m_model->siteSearch().Typed());
    showSiteSearch();
    m_address->setText(typed);
    m_typed = typed;
    updateSuggestions(typed, false);
    return true;
}

} // namespace summit::kde
