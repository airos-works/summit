// Summit for KDE: Tabs from Other Devices and Send to Device (#725). What
// they show and when is common/DeviceTabs.cpp's and core/SyncTabs.h's.
#include "BrowserWindow.h"

#include "core/Suggest.h"
#include "core/SyncTabs.h"

#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

using summit::desktop::Browser;

namespace summit::kde {
namespace {

Browser& browser() { return Browser::shared(); }

QString qt(const std::string& text) { return QString::fromStdString(text); }

constexpr int kURL = Qt::UserRole, kDevice = Qt::UserRole + 1;

} // namespace

void BrowserWindow::showDeviceTabs()
{
    if (m_model->isPrivate()) {
        showNotice(QStringLiteral("Not in private windows."));
        return;
    }
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Tabs from Other Devices — Summit"));
    dialog->resize(560, 480);
    auto* layout = new QVBoxLayout(dialog);
    auto* search = new QLineEdit(dialog);
    search->setPlaceholderText(QStringLiteral("Search tabs"));
    search->setAccessibleName(QStringLiteral("Search tabs"));
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    auto* stack = new QStackedWidget(dialog);
    layout->addWidget(stack, 1);
    auto* tree = new QTreeWidget(stack);
    tree->setAccessibleName(QStringLiteral("Tabs from other devices"));
    tree->setHeaderLabels({ QStringLiteral("Page"), QStringLiteral("Address") });
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    tree->header()->setStretchLastSection(false);
    tree->setColumnWidth(1, 200);
    tree->setUniformRowHeights(true);
    stack->addWidget(tree);
    auto* note = new QLabel(stack);
    note->setWordWrap(true);
    note->setAlignment(Qt::AlignCenter);
    note->setTextFormat(Qt::PlainText);
    stack->addWidget(note);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto* open = buttons->addButton(QStringLiteral("&Open"), QDialogButtonBox::ActionRole);
    open->setDefault(true);
    auto* remove = buttons->addButton(QStringLiteral("&Remove from List"), QDialogButtonBox::ActionRole);
    remove->setToolTip(QStringLiteral("Takes the selected device off the list. It comes back when it syncs again."));
    auto* settings = buttons->addButton(QStringLiteral("Sync &Settings…"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

    auto selection = [tree, open, remove] {
        auto* item = tree->currentItem();
        open->setEnabled(item && item->parent() && !item->data(0, kURL).toString().isEmpty());
        remove->setEnabled(item != nullptr);
    };
    auto fill = [=, this] {
        tree->clear();
        const auto devices = browser().deviceTabs();
        const QString wanted = search->text().trimmed();
        for (const auto& device : devices) {
            auto* top = new QTreeWidgetItem({ qt(device.name), qt(Browser::deviceDetail(device)) });
            top->setIcon(0, QIcon::fromTheme(device.platform == "android" ? QStringLiteral("smartphone") : QStringLiteral("computer")));
            top->setData(0, kDevice, qt(device.id));
            for (const auto& tab : device.tabs) {
                const QString title = qt(tab.title.empty() ? summit::ShortAddress(tab.url) : tab.title).simplified();
                if (!wanted.isEmpty() && !title.contains(wanted, Qt::CaseInsensitive) && !qt(tab.url).contains(wanted, Qt::CaseInsensitive))
                    continue;
                auto* item = new QTreeWidgetItem(top, { title, qt(summit::ShortAddress(tab.url)) });
                item->setData(0, kURL, qt(tab.url));
                item->setData(0, kDevice, qt(device.id));
                item->setToolTip(0, qt(tab.url).toHtmlEscaped());
                item->setToolTip(1, qt(tab.url).toHtmlEscaped());
            }
            if (!wanted.isEmpty() && !top->childCount()) {
                delete top;
                continue;
            }
            tree->addTopLevelItem(top);
            top->setExpanded(true);
        }
        const bool on = browser().syncsTabs();
        search->setEnabled(!devices.empty());
        const bool locked = browser().syncLocked();
        settings->setVisible(!on);
        settings->setText(locked ? QStringLiteral("&Unlock Sync…") : QStringLiteral("Sync &Settings…"));
        open->setVisible(on);
        remove->setVisible(on);
        note->setText(locked ? QStringLiteral("Summit Sync is locked. Unlock it to see the tabs of your other devices and send tabs to them.")
            : !on ? QStringLiteral("Set up Summit Sync and turn on “Open tabs” to see the tabs of your other devices and send tabs to them.")
            : devices.empty() ? QStringLiteral("No other devices yet. Turn on “Open tabs” in Summit Sync on your other devices. Their tabs show here after both have synced.")
                              : QStringLiteral("No tabs found."));
        stack->setCurrentWidget(tree->topLevelItemCount() ? static_cast<QWidget*>(tree) : note);
        if (auto* first = tree->topLevelItem(0))
            tree->setCurrentItem(first->childCount() ? first->child(0) : first);
        selection();
    };
    auto choose = [this, dialog, tree] {
        auto* item = tree->currentItem();
        const QString url = item ? item->data(0, kURL).toString() : QString();
        if (url.isEmpty())
            return;
        dialog->accept();
        m_model->newTab(url.toStdString(), true, nullptr);
    };
    connect(search, &QLineEdit::textChanged, dialog, fill);
    connect(tree, &QTreeWidget::currentItemChanged, dialog, selection);
    connect(tree, &QTreeWidget::itemActivated, dialog, choose);
    connect(open, &QPushButton::clicked, dialog, choose);
    connect(remove, &QPushButton::clicked, dialog, [tree, fill] {
        if (auto* item = tree->currentItem())
            if (auto* sync = browser().syncService())
                sync->ForgetDevice(item->data(0, kDevice).toString().toStdString());
        fill();
    });
    connect(settings, &QPushButton::clicked, dialog, [this, dialog] {
        dialog->reject();
        showPreferences(this, "sync");
    });
    fill();
    dialog->show();
}

void BrowserWindow::addSendToDevice(QMenu& menu, const std::string& url, const std::string& title)
{
    if (!m_model->isPrivate() && summit::sync::CanSendTab(url))
        for (const auto& device : browser().deviceTabs())
            menu.addAction(qt(device.name).replace(QLatin1Char('&'), QStringLiteral("&&")), this,
                [this, id = device.id, url, title] { showNotice(qt(browser().sendTab(id, url, title))); });
    menu.menuAction()->setVisible(!menu.isEmpty());
}

} // namespace summit::kde
