// Summit for KDE: Preferences › Containers (#634, #635), as air/OS's
// (src/ui/ContainerPreferences.cpp): the container new tabs open in; the
// containers, temporary ones marked, with their colour, sites and website
// data; the chosen one's name, colour (Firefox's nine) and icon (Firefox's
// 13), the sites that always open in it, Clear Website Data and Delete. The
// changes go through the engine (Browser::createContainer and the rest,
// common/Containers.cpp).
#include "BrowserWindow.h"
#include "EntryProblem.h"
#include "core/EntryProblems.h"

#include "core/ContainerRules.h"
#include "core/Profile.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include "ConfirmLoss.h"
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <vector>

using summit::desktop::Browser;

namespace summit::kde {

namespace {

constexpr const char* kColors[] = { "blue", "turquoise", "green", "yellow", "orange", "red", "pink", "purple", "toolbar" };
constexpr const char* kColorLabels[] = { "Blue", "Turquoise", "Green", "Yellow", "Orange", "Red", "Pink", "Purple", "Gray" };
constexpr const char* kIcons[] = { "fingerprint", "briefcase", "dollar", "cart", "circle", "gift", "vacation", "food", "fruit",
    "pet", "tree", "chill", "fence" };
constexpr const char* kIconLabels[] = { "Fingerprint", "Briefcase", "Dollar", "Cart", "Circle", "Gift", "Vacation", "Food", "Fruit",
    "Pet", "Tree", "Chill", "Fence" };

QString qt(const std::string& text)
{
    return QString::fromStdString(text);
}

QString SizeText(uint64_t bytes)
{
    char text[32];
    if (bytes < 1024 * 1024)
        std::snprintf(text, sizeof(text), "%llu KB", static_cast<unsigned long long>((bytes + 1023) / 1024));
    else
        std::snprintf(text, sizeof(text), "%.1f MB", bytes / (1024.0 * 1024.0));
    return QString::fromLatin1(text);
}

QIcon Swatch(const std::string& color, bool temporary)
{
    QPixmap pixmap(14, 14);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor code(qt(Browser::containerColorCode(color)));
    if (temporary) {
        painter.setPen(QPen(code, 2));
        painter.drawEllipse(QRectF(2, 2, 10, 10));
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(code);
        painter.drawEllipse(QRectF(1, 1, 12, 12));
    }
    return QIcon(pixmap);
}

struct ContainersPage {
    QWidget* widget = nullptr;
    QComboBox* newTabs = nullptr;
    QTreeWidget* list = nullptr;
    QLineEdit* name = nullptr;
    QComboBox* colors = nullptr;
    QComboBox* icons = nullptr;
    QCheckBox* history = nullptr;
    QLabel* historyHint = nullptr;
    QPushButton* save = nullptr;
    QPushButton* remove = nullptr;
    QPushButton* clear = nullptr;
    QLabel* data = nullptr;
    QListWidget* sites = nullptr;
    QLineEdit* site = nullptr;
    QPushButton* addSite = nullptr;
    QPushButton* removeSite = nullptr;
    QLabel* waiting = nullptr;
    std::map<uint32_t, uint64_t> sizes;
    bool sizesKnown = false;
    bool filling = false;

    uint32_t selected() const
    {
        auto* item = list->currentItem();
        return item ? item->data(0, Qt::UserRole).toUInt() : 0;
    }

    QString sizeOf(uint32_t id) const
    {
        auto size = sizes.find(id);
        return !sizesKnown ? QStringLiteral("…") : size == sizes.end() || !size->second ? QStringLiteral("None") : SizeText(size->second);
    }

    void fill()
    {
        auto& browser = Browser::shared();
        filling = true;
        const uint32_t keep = selected();
        // New tabs open in: none, a new temporary container, a lasting one.
        newTabs->clear();
        newTabs->addItem(QStringLiteral("No container"), QVariant::fromValue<qlonglong>(summit::kNewTabsNoContainer));
        newTabs->addItem(QStringLiteral("A new temporary container"), QVariant::fromValue<qlonglong>(summit::kNewTabsTemporary));
        for (const auto& container : browser.containers())
            if (!browser.isTemporaryContainer(container.id))
                newTabs->addItem(Swatch(container.color, false), qt(container.name), QVariant::fromValue<qlonglong>(container.id));
        const int current = newTabs->findData(QVariant::fromValue<qlonglong>(browser.profile().newTabContainer));
        newTabs->setCurrentIndex(current < 0 ? 0 : current);

        list->clear();
        QTreeWidgetItem* chosen = nullptr;
        for (const auto& container : browser.containers()) {
            const bool temporary = browser.isTemporaryContainer(container.id);
            const auto hosts = summit::ContainerRuleHosts(browser.profile().containerRules, container.id);
            auto* item = new QTreeWidgetItem(list);
            item->setIcon(0, Swatch(container.color, temporary));
            item->setText(0, qt(container.name) + (temporary ? QStringLiteral(" (temporary)") : QString()));
            item->setText(1, QString::fromLatin1(kColorLabels[indexOf(kColors, container.color, 0)]));
            item->setText(2, temporary ? QString() : QString::number(hosts.size()));
            item->setText(3, sizeOf(container.id));
            item->setData(0, Qt::UserRole, container.id);
            if (container.id == keep)
                chosen = item;
        }
        if (!chosen && list->topLevelItemCount())
            chosen = list->topLevelItem(0);
        list->setCurrentItem(chosen);
        // Rules from another device for a container this one does not have (#683).
        QStringList lines;
        for (const auto& [name, hosts] : summit::WaitingContainerRules(browser.profile().containerRules)) {
            QStringList names;
            for (const auto& host : hosts)
                names << qt(host);
            lines << QStringLiteral("Synced rules wait for a container named “%1”: %2").arg(qt(name), names.join(QStringLiteral(", ")));
        }
        waiting->setText(lines.join(QLatin1Char('\n')));
        waiting->setVisible(!lines.isEmpty());
        filling = false;
        showSelected();
    }

    template<size_t N> static int indexOf(const char* const (&values)[N], const std::string& value, int fallback)
    {
        for (size_t i = 0; i < N; ++i)
            if (value == values[i])
                return static_cast<int>(i);
        return fallback;
    }

    void showSelected()
    {
        auto& browser = Browser::shared();
        const auto* container = browser.findContainer(selected());
        const bool temporary = container && browser.isTemporaryContainer(container->id);
        for (QWidget* control : std::initializer_list<QWidget*> { save, remove, clear, name, colors, icons })
            control->setEnabled(container != nullptr);
        // A temporary container's rule would not last.
        for (QWidget* control : std::initializer_list<QWidget*> { sites, site, addSite, removeSite, history })
            control->setEnabled(container && !temporary);
        sites->clear();
        history->setChecked(container && browser.hasOwnHistory(container->id));
        historyHint->setText(container && !temporary ? qt(browser.ownHistoryText(container->id)) : QString());
        if (!container) {
            name->clear();
            data->clear();
            return;
        }
        name->setText(qt(container->name));
        colors->setCurrentIndex(indexOf(kColors, container->color, 0));
        icons->setCurrentIndex(indexOf(kIcons, container->icon, indexOf(kIcons, "circle", 0)));
        for (const auto& host : summit::ContainerRuleHosts(browser.profile().containerRules, container->id))
            sites->addItem(qt(host));
        data->setText(!sizesKnown ? QString() : QStringLiteral("Website data: ") + sizeOf(container->id));
    }

    void measure()
    {
        sizesKnown = false;
        QPointer<QWidget> guard = widget;
        Browser::shared().containerDataSizes([this, guard](std::map<uint32_t, uint64_t> measured) {
            if (!guard)
                return;
            sizes = std::move(measured);
            sizesKnown = true;
            for (int i = 0; i < list->topLevelItemCount(); ++i) {
                auto* item = list->topLevelItem(i);
                item->setText(3, sizeOf(item->data(0, Qt::UserRole).toUInt()));
            }
            showSelected();
        });
    }
};

} // namespace

QWidget* containersPage(QWidget* parent)
{
    auto* widget = new QWidget(parent);
    auto page = std::make_shared<ContainersPage>();
    page->widget = widget;
    auto* layout = new QVBoxLayout(widget);
    auto* hint = new QLabel(QStringLiteral("Each container keeps its own cookies and site data. Temporary ones are deleted when their last tab closes."), widget);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* form = new QFormLayout;
    page->newTabs = new QComboBox(widget);
    page->newTabs->setToolTip(QStringLiteral("New Tab, Ctrl+T and the New Tab button; not links, nor private windows."));
    form->addRow(QStringLiteral("New tabs open in:"), page->newTabs);
    layout->addLayout(form);

    page->list = new QTreeWidget(widget);
    page->list->setColumnCount(4);
    page->list->setHeaderLabels({ QStringLiteral("Container"), QStringLiteral("Color"), QStringLiteral("Sites"), QStringLiteral("Website data") });
    page->list->setRootIsDecorated(false);
    page->list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    page->list->setMinimumHeight(110);
    layout->addWidget(page->list, 1);

    auto* editor = new QFormLayout;
    page->name = new QLineEdit(widget);
    editor->addRow(QStringLiteral("Name:"), page->name);
    page->colors = new QComboBox(widget);
    for (size_t i = 0; i < std::size(kColors); ++i)
        page->colors->addItem(Swatch(kColors[i], false), QString::fromLatin1(kColorLabels[i]));
    editor->addRow(QStringLiteral("Color:"), page->colors);
    page->icons = new QComboBox(widget);
    for (const char* icon : kIconLabels)
        page->icons->addItem(QString::fromLatin1(icon));
    editor->addRow(QStringLiteral("Icon:"), page->icons);
    page->history = new QCheckBox(QStringLiteral("Own history"), widget);
    editor->addRow(QStringLiteral("History:"), page->history);
    page->historyHint = new QLabel(widget);
    page->historyHint->setTextFormat(Qt::PlainText);
    page->historyHint->setWordWrap(true);
    page->historyHint->setAlignment(Qt::AlignLeading | Qt::AlignTop);
    editor->addRow(QString(), page->historyHint);
    layout->addLayout(editor);

    auto* buttons = new QHBoxLayout;
    auto* create = new QPushButton(QStringLiteral("New Container"), widget);
    page->save = new QPushButton(QStringLiteral("Save"), widget);
    page->clear = new QPushButton(QStringLiteral("Clear Website Data"), widget);
    page->remove = new QPushButton(QStringLiteral("Delete…"), widget);
    buttons->addWidget(create);
    buttons->addWidget(page->save);
    buttons->addStretch();
    buttons->addWidget(page->clear);
    buttons->addWidget(page->remove);
    layout->addLayout(buttons);
    page->data = new QLabel(widget);
    layout->addWidget(page->data);

    auto* sitesTitle = new QLabel(QStringLiteral("Always opens here:"), widget);
    layout->addWidget(sitesTitle);
    page->sites = new QListWidget(widget);
    page->sites->setMaximumHeight(110);
    page->sites->setMinimumHeight(48);
    layout->addWidget(page->sites);
    auto* siteRow = new QHBoxLayout;
    page->site = new QLineEdit(widget);
    page->site->setPlaceholderText(QStringLiteral("example.com"));
    page->addSite = new QPushButton(QStringLiteral("Add Site"), widget);
    page->removeSite = new QPushButton(QStringLiteral("Remove"), widget);
    siteRow->addWidget(page->site, 1);
    siteRow->addWidget(page->addSite);
    siteRow->addWidget(page->removeSite);
    layout->addLayout(siteRow);
    auto* siteProblem = new QLabel(widget);
    siteProblem->hide();
    layout->addWidget(siteProblem);
    auto* sitesHint = new QLabel(QStringLiteral("A site listed here (with its subdomains) always opens in this container, also from links in other containers."), widget);
    sitesHint->setWordWrap(true);
    layout->addWidget(sitesHint);
    page->waiting = new QLabel(widget);
    page->waiting->setTextFormat(Qt::PlainText);
    page->waiting->setWordWrap(true);
    page->waiting->hide();
    layout->addWidget(page->waiting);

    QObject::connect(page->newTabs, &QComboBox::currentIndexChanged, widget, [page](int) {
        if (!page->filling)
            Browser::shared().setNewTabContainer(page->newTabs->currentData().toLongLong());
    });
    QObject::connect(page->list, &QTreeWidget::currentItemChanged, widget, [page] {
        if (!page->filling)
            page->showSelected();
    });
    QObject::connect(create, &QPushButton::clicked, widget, [page] {
        auto& browser = Browser::shared();
        // The editor's name, else "Container N" when the editor is empty
        // or still shows the selected container's name.
        std::string name = page->name->text().trimmed().toStdString();
        const auto* shown = browser.findContainer(page->selected());
        if (name.empty() || (shown && name == shown->name))
            name = "Container " + std::to_string(browser.containers().size() + 1);
        std::string error;
        const uint32_t made = browser.createContainer(name, kColors[std::max(0, page->colors->currentIndex())],
            kIcons[std::max(0, page->icons->currentIndex())], &error);
        if (!made)
            QMessageBox::warning(page->widget, QStringLiteral("Containers"), QStringLiteral("Summit could not make the container: %1").arg(qt(error)));
        page->fill();
        for (int i = 0; i < page->list->topLevelItemCount(); ++i)
            if (page->list->topLevelItem(i)->data(0, Qt::UserRole).toUInt() == made)
                page->list->setCurrentItem(page->list->topLevelItem(i));
        page->measure();
    });
    QObject::connect(page->save, &QPushButton::clicked, widget, [page] {
        const uint32_t id = page->selected();
        const std::string name = page->name->text().trimmed().toStdString();
        if (!id || name.empty())
            return;
        std::string error;
        if (!Browser::shared().updateContainer(id, name, kColors[std::max(0, page->colors->currentIndex())], kIcons[std::max(0, page->icons->currentIndex())], &error) && !error.empty())
            QMessageBox::warning(page->widget, QStringLiteral("Containers"), QStringLiteral("Summit could not change the container: %1").arg(qt(error)));
        page->fill();
    });
    QObject::connect(page->remove, &QPushButton::clicked, widget, [page] {
        const uint32_t id = page->selected();
        const auto* container = Browser::shared().findContainer(id);
        if (!container)
            return;
        if (!ConfirmLoss(page->widget, QStringLiteral("Delete Container"),
            QStringLiteral("Delete the container “%1”? %2").arg(qt(container->name), qt(Browser::shared().deleteContainerText(id))),
            QStringLiteral("Delete Container")))
            return;
        std::string error;
        if (!Browser::shared().removeContainer(id, &error) && !error.empty())
            QMessageBox::warning(page->widget, QStringLiteral("Containers"), QStringLiteral("Summit could not delete the container: %1").arg(qt(error)));
        page->fill();
        page->measure();
    });
    // Own history (#1318). Switching it off asks what becomes of its pages.
    QObject::connect(page->history, &QCheckBox::clicked, widget, [page](bool on) {
        auto& browser = Browser::shared();
        const uint32_t id = page->selected();
        const auto* container = browser.findContainer(id);
        if (!container)
            return;
        std::string error;
        if (on)
            error = browser.giveOwnHistory(id);
        else {
            bool merge = false;
            if (const auto text = browser.endOwnHistoryText(id); !text.empty()) {
                QMessageBox box(QMessageBox::Question, QStringLiteral("Turn Off Own History"),
                    QStringLiteral("Turn off own history for “%1”?").arg(qt(container->name)), QMessageBox::NoButton, page->widget);
                box.setInformativeText(qt(text));
                box.setTextFormat(Qt::PlainText);
                auto* add = box.addButton(QStringLiteral("Add to Shared History"), QMessageBox::AcceptRole);
                auto* drop = box.addButton(QStringLiteral("Delete History"), QMessageBox::DestructiveRole);
                auto* cancel = box.addButton(QMessageBox::Cancel);
                box.setDefaultButton(cancel);
                box.setEscapeButton(cancel);
                box.exec();
                merge = box.clickedButton() == add;
                if (!merge && box.clickedButton() != drop) {
                    page->showSelected();
                    return;
                }
            }
            error = browser.endOwnHistory(id, merge);
        }
        if (!error.empty())
            QMessageBox::warning(page->widget, QStringLiteral("Containers"), QStringLiteral("Summit could not change the container's history: %1").arg(qt(error)));
        page->showSelected();
    });
    QObject::connect(page->clear, &QPushButton::clicked, widget, [page] {
        const uint32_t id = page->selected();
        const auto* container = Browser::shared().findContainer(id);
        if (!id || !container)
            return;
        if (!ConfirmLoss(page->widget, QStringLiteral("Clear Website Data"),
                QStringLiteral("Clear the cookies and website data of the container “%1”? It signs you out of its sites.").arg(qt(container->name)),
                QStringLiteral("Clear Website Data")))
            return;
        page->sizesKnown = false;
        page->showSelected();
        QPointer<QWidget> guard = page->widget;
        Browser::shared().clearContainerData(id, [page, guard] {
            if (guard)
                page->measure();
        });
    });
    auto addSite = [page, siteProblem] {
        const uint32_t id = page->selected();
        const std::string host = page->site->text().trimmed().toStdString();
        if (!id || refuse(page->site, summit::desktop::ContainerSiteProblem(host), siteProblem))
            return;
        Browser::shared().setContainerRule(host, id);
        page->site->clear();
        page->fill();
    };
    QObject::connect(page->addSite, &QPushButton::clicked, widget, addSite);
    QObject::connect(page->site, &QLineEdit::returnPressed, widget, addSite);
    QObject::connect(page->removeSite, &QPushButton::clicked, widget, [page] {
        auto* item = page->sites->currentItem();
        if (!item)
            return;
        Browser::shared().setContainerRule(item->text().toStdString(), 0);
        page->fill();
    });

    // The page's state lives as long as its controls' connections.
    page->fill();
    page->measure();
    return widget;
}

} // namespace summit::kde
