// Summit for KDE: Tools › Task Manager (#640, docs/task-manager.md), as
// air/OS's Window › Task Manager: Summit's processes with their CPU and
// memory, refreshed every 2 s, with End Process, Unload and Reload. The rows
// come from common/TaskManager (the MCP tool task_manager's too).
#include "BrowserWindow.h"
#include "common/Browser.h"
#include "common/TaskManager.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWindow>

#include <string>
#include <string_view>
#include <vector>

namespace summit::kde {

namespace {

using summit::desktop::Browser;
namespace taskmanager = summit::desktop::taskmanager;
namespace energy = summit::energy;

QString Text(const std::string& text)
{
    return QString::fromStdString(text);
}

// What keeps a row selected across refreshes: its process, or an unloaded
// tab's name.
std::string RowKey(const energy::TaskRow& row)
{
    return row.pid ? std::to_string(row.pid) : (row.tabs.empty() ? std::string() : row.tabs.front());
}

class TaskManagerDialog final : public QDialog {
public:
    explicit TaskManagerDialog(QWidget* parent)
        : QDialog(parent)
    {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(QStringLiteral("Task Manager"));
        resize(720, 440);
        auto* layout = new QVBoxLayout(this);
        m_list = new QTreeWidget(this);
        m_list->setColumnCount(4);
        m_list->setHeaderLabels({ QStringLiteral("Task"), QStringLiteral("CPU"), QStringLiteral("Memory"), QStringLiteral("Process") });
        m_list->setRootIsDecorated(false);
        m_list->setUniformRowHeights(true);
        m_list->setSelectionMode(QAbstractItemView::SingleSelection);
        m_list->header()->setStretchLastSection(false);
        m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        for (int column = 1; column < 4; ++column)
            m_list->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
        layout->addWidget(m_list, 1);
        auto* bar = new QHBoxLayout;
        m_summary = new QLabel(QStringLiteral("Measuring…"), this);
        m_summary->setEnabled(false);
        bar->addWidget(m_summary, 1);
        m_reload = new QPushButton(QStringLiteral("&Reload"), this);
        m_unload = new QPushButton(QStringLiteral("&Unload"), this);
        m_end = new QPushButton(QStringLiteral("&End Process"), this);
        for (auto* button : { m_reload, m_unload, m_end }) {
            button->setAutoDefault(false);
            bar->addWidget(button);
        }
        layout->addLayout(bar);
        connect(m_reload, &QPushButton::clicked, this, [this] { act("reload"); });
        connect(m_unload, &QPushButton::clicked, this, [this] { act("unload"); });
        connect(m_end, &QPushButton::clicked, this, [this] { act("end"); });
        connect(m_list, &QTreeWidget::itemSelectionChanged, this, [this] { updateButtons(); });
        // A double click or Enter shows the row's tab.
        connect(m_list, &QTreeWidget::itemActivated, this, [this] { act("show"); });
        auto* timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] { refresh(); });
        timer->start(static_cast<int>(taskmanager::kRefreshSeconds) * 1000);
        refresh();
    }

private:
    const energy::TaskRow* selectedRow() const
    {
        auto items = m_list->selectedItems();
        if (items.isEmpty())
            return nullptr;
        const int index = items.front()->data(0, Qt::UserRole).toInt();
        return index >= 0 && size_t(index) < m_rows.size() ? &m_rows[size_t(index)] : nullptr;
    }

    void updateButtons()
    {
        const auto* row = selectedRow();
        m_end->setEnabled(row && taskmanager::CanEnd(*row));
        m_unload->setEnabled(row && taskmanager::CanUnload(*row));
        m_reload->setEnabled(row && taskmanager::CanReload(*row));
    }

    void refresh()
    {
        auto& browser = Browser::shared();
        auto now = taskmanager::Take(browser);
        const bool measured = m_last.at != 0;
        std::string selected;
        if (const auto* row = selectedRow())
            selected = RowKey(*row);
        m_rows = taskmanager::Rows(m_last, now);
        m_last = std::move(now);
        m_list->clear();
        for (size_t i = 0; i < m_rows.size(); ++i) {
            const auto& row = m_rows[i];
            auto* item = new QTreeWidgetItem(m_list);
            item->setText(0, Text(row.title));
            item->setText(1, row.pid && measured ? Text(energy::CpuText(row.cpu)) : QString());
            item->setText(2, row.pid ? Text(energy::MemoryText(row.memoryBytes)) : QString());
            item->setText(3, row.pid ? QString::number(row.pid) : QString());
            for (int column = 1; column < 4; ++column)
                item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
            item->setData(0, Qt::UserRole, int(i));
            if (!row.pages.empty()) {
                QStringList pages;
                for (const auto& page : row.pages)
                    pages << Text(page);
                item->setToolTip(0, pages.join(QLatin1Char('\n')));
            }
            if (!selected.empty() && RowKey(row) == selected)
                item->setSelected(true);
        }
        m_summary->setText(measured ? Text(taskmanager::Summary(browser, m_rows)) : QStringLiteral("Measuring…"));
        updateButtons();
    }

    void act(const char* action)
    {
        const auto* row = selectedRow();
        if (!row)
            return;
        const auto item = *row;
        const std::string error = taskmanager::Act(Browser::shared(), item, action,
            [dialog = QPointer<QWidget>(this)](const std::string& title, const std::string& message, const std::string& accept,
                std::function<void(bool)> answer) {
                if (dialog)
                    confirmOver(dialog, title, message, accept, std::move(answer));
            });
        if (!error.empty())
            QToolTip::showText(m_summary->mapToGlobal(QPoint(0, 0)), Text(error), m_summary);
        if (std::string_view(action) == "show")
            return; // Not now: the item being activated would go.
        refresh();
    }

    QTreeWidget* m_list = nullptr;
    QLabel* m_summary = nullptr;
    QPushButton* m_end = nullptr;
    QPushButton* m_unload = nullptr;
    QPushButton* m_reload = nullptr;
    taskmanager::Snapshot m_last;
    std::vector<energy::TaskRow> m_rows;
};

QPointer<TaskManagerDialog> sOpen;

} // namespace

void showTaskManager(QWidget* parent)
{
    if (!sOpen) {
        // A window of its own (not the browser window's child: it outlives it).
        sOpen = new TaskManagerDialog(nullptr);
        sOpen->setWindowFlag(Qt::Window);
    }
    // Not behind a small window that stays above others (#841).
    auto* front = qobject_cast<BrowserWindow*>(parent);
    if (front && !front->window().keepsAbove())
        front = nullptr;
    if (auto* handle = sOpen->windowHandle(); front || (handle && handle->transientParent())) {
        sOpen->hide();
        BrowserWindow::stayOver(sOpen, front);
    }
    sOpen->show();
    sOpen->raise();
    sOpen->activateWindow();
}

} // namespace summit::kde
