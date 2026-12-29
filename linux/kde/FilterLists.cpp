// Summit for KDE: Preferences › Privacy › Filter Lists (#939): the switches
// for notices and widgets, and the lists the blocker works with, each with its
// rules and date, its check box, Update and, for an added one, Remove. What
// they say is core/FilterListText's.
#include "Announce.h"
#include "BrowserWindow.h"
#include "ConfirmLoss.h"
#include "EntryProblem.h"

#include "common/Browser.h"
#include "core/Address.h"
#include "core/ContentBlockerService.h"
#include "core/FilterListText.h"

#include <QCheckBox>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

using summit::desktop::Browser;

namespace summit::kde {
namespace {

using filterlists::ListState;

ContentBlockerService& service() { return ContentBlockerService::Shared(); }

// A list's own words (title, version, the server's error) for one line.
QString shown(const std::string& text, size_t most = 600) { return QString::fromStdString(DisplayText(text, most)); }

// The lists of the window. Click to load is one of them too, with a check box
// of its own in Preferences.
std::vector<ListState> shownLists()
{
    auto lists = filterlists::ByGroup(service().Lists());
    std::erase_if(lists, [](const auto& state) { return state.list.name == contentblocker::kEmbedsList; });
    return lists;
}

class ListsDialog final : public QDialog {
public:
    explicit ListsDialog(QWidget* parent)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("Filter Lists"));
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);
        auto* hint = new QLabel(QStringLiteral("Each list says what to block. The check box turns it on and off."), this);
        hint->setWordWrap(true);
        layout->addWidget(hint);
        m_list = new QTreeWidget(this);
        m_list->setAccessibleName(QStringLiteral("Lists"));
        m_list->setHeaderLabels({ QStringLiteral("List"), QStringLiteral("Kind"), QStringLiteral("Rules"), QStringLiteral("Updated") });
        m_list->setRootIsDecorated(false);
        m_list->setUniformRowHeights(true);
        m_list->setAlternatingRowColors(true);
        m_list->header()->setStretchLastSection(false);
        m_list->header()->setSectionResizeMode(Name, QHeaderView::Stretch);
        for (int column : { int(Kind), int(Rules), int(Updated) })
            m_list->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
        m_list->header()->setMaximumSectionSize(320);
        layout->addWidget(m_list, 1);
        auto line = [this, layout] {
            auto* label = new QLabel(this);
            label->setTextFormat(Qt::PlainText);
            label->setWordWrap(true);
            label->setTextInteractionFlags(Qt::TextSelectableByMouse);
            layout->addWidget(label);
            return label;
        };
        m_about = line();
        m_origin = line();
        auto button = [this](QHBoxLayout* row, const QString& label, std::function<void()> run) {
            auto* made = new QPushButton(label, this);
            // Return belongs to the address.
            made->setAutoDefault(false);
            connect(made, &QPushButton::clicked, this, [run = std::move(run)] { run(); });
            row->addWidget(made);
            return made;
        };
        auto* buttons = new QHBoxLayout;
        m_update = button(buttons, QStringLiteral("&Update"), [this] {
            if (const auto* state = chosen())
                update(state->list.name);
        });
        m_remove = button(buttons, QStringLiteral("&Remove…"), [this] { remove(); });
        button(buttons, QStringLiteral("Update A&ll Now"), [this] { update({}); });
        buttons->addStretch();
        layout->addLayout(buttons);
        auto* add = new QHBoxLayout;
        m_address = new QLineEdit(this);
        m_address->setPlaceholderText(QStringLiteral("https://example.com/list.txt"));
        m_address->setMaxLength(2048);
        auto* label = new QLabel(QStringLiteral("&Address of another list:"), this);
        label->setBuddy(m_address);
        add->addWidget(label);
        add->addWidget(m_address, 1);
        button(add, QStringLiteral("A&dd"), [this] { addAddress(); });
        button(add, QStringLiteral("Add from a &File…"), [this] { addFile(); });
        layout->addLayout(add);
        m_problem = new QLabel(this);
        m_problem->setTextFormat(Qt::PlainText);
        m_problem->setWordWrap(true);
        m_problem->hide();
        layout->addWidget(m_problem);
        auto* last = new QHBoxLayout;
        m_status = new QLabel(this);
        m_status->setTextFormat(Qt::PlainText);
        m_status->setWordWrap(true);
        last->addWidget(m_status, 1);
        button(last, QStringLiteral("Close"), [this] { close(); });
        layout->addLayout(last);

        connect(m_address, &QLineEdit::returnPressed, this, [this] { addAddress(); });
        connect(m_list, &QTreeWidget::currentItemChanged, this, [this] {
            if (!m_filling)
                about();
        });
        connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
            const int at = m_list->indexOfTopLevelItem(item);
            if (m_filling || column != Name || at < 0 || at >= int(m_shown.size()))
                return;
            service().SetListEnabled(m_shown[size_t(at)].list.name, item->checkState(Name) == Qt::Checked);
            look();
        });
        look();
        m_list->setCurrentItem(m_list->topLevelItem(0));
        m_list->setFocus();
        // The service answers from its own thread, whenever a list arrived or
        // was compiled: the window looks at it.
        auto* timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] { look(); });
        timer->start(1000);
        resize(820, 560);
    }

private:
    enum Column { Name, Kind, Rules, Updated };

    const ListState* chosen() const
    {
        const int at = m_list->indexOfTopLevelItem(m_list->currentItem());
        return at >= 0 && at < int(m_shown.size()) ? &m_shown[size_t(at)] : nullptr;
    }

    // What the service has now, into the rows; they are made again when a list
    // came or went. select: the list to choose then.
    void look(const std::string& select = {})
    {
        auto now = shownLists();
        const bool same = std::equal(now.begin(), now.end(), m_shown.begin(), m_shown.end(),
            [](const auto& a, const auto& b) { return a.list.name == b.list.name; });
        const auto keep = !select.empty() ? select : chosen() ? chosen()->list.name : std::string();
        const int before = std::max(0, m_list->indexOfTopLevelItem(m_list->currentItem()));
        {
            const QScopedValueRollback<bool> filling(m_filling, true);
            if (!same)
                m_list->clear();
            m_shown = std::move(now);
            for (int row = 0; row < int(m_shown.size()); ++row) {
                const auto& state = m_shown[size_t(row)];
                auto* item = same ? m_list->topLevelItem(row) : new QTreeWidgetItem(m_list);
                put(item, Name, shown(filterlists::Title(state), 120));
                put(item, Kind, QString::fromUtf8(filterlists::GroupTitle(state.list.category)));
                put(item, Rules, QString::fromStdString(filterlists::RulesText(state)));
                put(item, Updated, shown(filterlists::UpdatedText(state), 200));
                if (!same) {
                    item->setTextAlignment(Rules, int(Qt::AlignRight | Qt::AlignVCenter));
                    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemNeverHasChildren);
                }
                const auto check = state.enabled ? Qt::Checked : Qt::Unchecked;
                if (!same || item->checkState(Name) != check)
                    item->setCheckState(Name, check);
            }
            if (!same || !select.empty()) {
                int at = std::min(before, int(m_shown.size()) - 1);
                for (int row = 0; row < int(m_shown.size()); ++row)
                    if (m_shown[size_t(row)].list.name == keep)
                        at = row;
                if (auto* item = m_list->topLevelItem(at)) {
                    m_list->setCurrentItem(item);
                    m_list->scrollToItem(item);
                }
            }
            // A row that went stays on the screen otherwise.
            if (!same)
                m_list->viewport()->update();
        }
        about();
        const auto status = service().CurrentStatus();
        const auto text = QString::fromStdString(filterlists::StatusText(status));
        put(m_status, text);
        // What came of a press of Update is said once it is known.
        if (m_asked && !status.activity.empty())
            m_busy = true;
        else if (m_asked && (m_busy || status.lastCheck >= m_asked)) {
            m_asked = 0;
            m_busy = false;
            announce(m_status, text);
        }
    }

    static void put(QTreeWidgetItem* item, int column, const QString& text)
    {
        if (item->text(column) != text)
            item->setText(column, text);
    }
    static void put(QLabel* label, const QString& text)
    {
        if (label->text() != text)
            label->setText(text);
    }

    void about()
    {
        const auto* state = chosen();
        put(m_about, state ? shown(filterlists::Details(*state)) : QString());
        put(m_origin, state ? shown(filterlists::Origin(*state)) : QString());
        m_update->setEnabled(state && filterlists::CanUpdate(*state));
        m_remove->setEnabled(state && filterlists::CanRemove(*state));
    }

    // One list, or all of them.
    void update(const std::string& name)
    {
        m_asked = std::time(nullptr);
        service().UpdateNow(name);
        look();
    }

    void added(const std::string& name)
    {
        refuse(m_address, {}, m_problem);
        m_asked = std::time(nullptr);
        look(name);
        m_list->setFocus();
    }

    void addAddress()
    {
        const auto address = m_address->text().trimmed().toStdString();
        if (address.empty())
            return;
        std::string error;
        const auto name = service().AddList(address, error);
        if (refuse(m_address, name.empty() && error.empty() ? "Summit cannot fetch a list from that address." : error, m_problem)) {
            m_address->setFocus();
            return;
        }
        m_address->clear();
        added(name);
    }

    void addFile()
    {
        const auto path = QFileDialog::getOpenFileName(this, QStringLiteral("Add a Filter List or Hosts File"), QString(),
            QStringLiteral("Text (*.txt hosts);;All files (*)"));
        if (path.isEmpty())
            return;
        std::string error;
        const auto name = service().AddListFile(QFile::encodeName(path).toStdString(), error);
        if (!name.empty())
            return added(name);
        m_problem->setText(error.empty() ? QStringLiteral("The file is not a filter list or hosts file.") : QString::fromStdString(error));
        m_problem->show();
        announce(m_problem, m_problem->text(), true);
    }

    void remove()
    {
        const auto* state = chosen();
        if (!state || !filterlists::CanRemove(*state))
            return;
        // The rows are filled again while the question is open.
        const auto name = state->list.name;
        if (!ConfirmLoss(this, QStringLiteral("Remove List"),
                QStringLiteral("Remove “%1”? Its rules no longer apply.").arg(shown(filterlists::Title(*state), 80)), QStringLiteral("Remove")))
            return;
        service().RemoveList(name);
        look();
        m_list->setFocus();
    }

    std::vector<ListState> m_shown;
    QTreeWidget* m_list;
    QLabel* m_about;
    QLabel* m_origin;
    QPushButton* m_update;
    QPushButton* m_remove;
    QLineEdit* m_address;
    QLabel* m_problem;
    QLabel* m_status;
    // When the person asked for an update, until its end was said.
    int64_t m_asked = 0;
    bool m_busy = false, m_filling = false;
};

} // namespace

void addFilterListRows(QFormLayout* form)
{
    auto* parent = form->parentWidget();
    // Without the blocker the service has no folder to keep a choice in.
    const bool available = Browser::shared().protections().blockerAvailable();
    std::vector<QCheckBox*> boxes;
    for (const auto& entry : filterlists::HidingSwitches()) {
        auto* box = new QCheckBox(QString::fromUtf8(entry.label), parent);
        box->setToolTip(QString::fromUtf8(entry.text));
        box->setEnabled(available);
        QObject::connect(box, &QCheckBox::toggled, parent, [name = entry.name](bool on) { service().SetSwitch(name, on); });
        form->addRow(box);
        boxes.push_back(box);
    }
    auto* row = new QWidget(parent);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* summary = new QLabel(row);
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    auto* open = new QPushButton(QStringLiteral("Filter Lists…"), row);
    open->setEnabled(available);
    layout->addWidget(summary, 1);
    layout->addWidget(open);
    form->addRow(row);
    // The window changes what the check boxes stand for.
    auto refresh = [boxes, summary] {
        for (size_t i = 0; i < boxes.size(); ++i) {
            const QSignalBlocker blocked(boxes[i]);
            boxes[i]->setChecked(service().SwitchOn(filterlists::HidingSwitches()[i].name));
        }
        const auto text = QString::fromStdString(filterlists::Summary(shownLists()));
        if (summary->text() != text)
            summary->setText(text);
    };
    refresh();
    auto* timer = new QTimer(row);
    QObject::connect(timer, &QTimer::timeout, row, [row, refresh] {
        if (row->isVisible())
            refresh();
    });
    timer->start(2000);
    QObject::connect(open, &QPushButton::clicked, row, [row, refresh] {
        auto* dialog = new ListsDialog(row->window());
        QObject::connect(dialog, &QObject::destroyed, row, refresh);
        dialog->open();
    });
}

} // namespace summit::kde
