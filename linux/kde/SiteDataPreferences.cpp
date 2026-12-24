// Summit for KDE: Preferences › Privacy › History and Data (#952): forgetting
// sites when their last tab closes, the sites that are kept, and the sites
// with data on this computer (common/SiteForgetting).
#include "Announce.h"
#include "BrowserWindow.h"
#include "ConfirmLoss.h"
#include "EntryProblem.h"

#include "common/Browser.h"
#include "common/SiteForgetting.h"
#include "core/EntryProblems.h"

#include <QCheckBox>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <string>
#include <vector>

using summit::desktop::Browser;

namespace summit::kde {
namespace {

desktop::SiteForgetting& forgetting() { return Browser::shared().siteForgetting(); }

QLabel* wrapped(QWidget* parent, const QString& text)
{
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

class KeptDialog final : public QDialog {
public:
    explicit KeptDialog(QWidget* parent)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("Sites to Keep"));
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);
        layout->addWidget(wrapped(this, QString::fromUtf8(desktop::kKeptText)));
        m_list = new QListWidget(this);
        m_list->setAccessibleName(QStringLiteral("Sites to keep"));
        layout->addWidget(m_list, 1);
        auto* add = new QHBoxLayout;
        m_site = new QLineEdit(this);
        m_site->setPlaceholderText(QStringLiteral("example.com"));
        auto* label = new QLabel(QStringLiteral("&Site:"), this);
        label->setBuddy(m_site);
        auto* button = new QPushButton(QStringLiteral("&Add"), this);
        button->setAutoDefault(false);
        m_remove = new QPushButton(QStringLiteral("&Remove"), this);
        m_remove->setAutoDefault(false);
        add->addWidget(label);
        add->addWidget(m_site, 1);
        add->addWidget(button);
        add->addWidget(m_remove);
        auto* done = new QPushButton(QStringLiteral("Close"), this);
        done->setAutoDefault(false);
        connect(done, &QPushButton::clicked, this, [this] { close(); });
        add->addWidget(done);
        layout->addLayout(add);
        m_problem = wrapped(this, { });
        m_problem->hide();
        layout->addWidget(m_problem);
        connect(button, &QPushButton::clicked, this, [this] { keep(); });
        connect(m_site, &QLineEdit::returnPressed, this, [this] { keep(); });
        connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) { m_remove->setEnabled(row >= 0); });
        connect(m_remove, &QPushButton::clicked, this, [this] {
            if (auto* item = m_list->currentItem()) {
                forgetting().keep(item->text().toStdString(), false);
                show({ });
            }
        });
        show({ });
        resize(480, 360);
    }

private:
    void show(const std::string& select)
    {
        m_list->clear();
        for (const auto& site : forgetting().kept()) {
            auto* item = new QListWidgetItem(QString::fromStdString(site), m_list);
            if (site == select)
                m_list->setCurrentItem(item);
        }
        m_list->viewport()->update();
        m_remove->setEnabled(m_list->currentItem());
    }
    void keep()
    {
        const std::string site = summit::CrossSiteCookieSite(m_site->text().toStdString());
        if (refuse(m_site, site.empty() ? summit::desktop::kNotASite : "", m_problem))
            return;
        forgetting().keep(site, true);
        m_site->clear();
        show(site);
    }

    QListWidget* m_list;
    QLineEdit* m_site;
    QPushButton* m_remove;
    QLabel* m_problem;
};

class DataDialog final : public QDialog {
public:
    explicit DataDialog(QWidget* parent)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("Site Data"));
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);
        m_list = new QTreeWidget(this);
        m_list->setAccessibleName(QStringLiteral("Sites with data"));
        m_list->setHeaderLabels({ QStringLiteral("Site"), QStringLiteral("Data") });
        m_list->setRootIsDecorated(false);
        m_list->setUniformRowHeights(true);
        m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        m_list->header()->setStretchLastSection(false);
        layout->addWidget(m_list, 1);
        auto* row = new QHBoxLayout;
        m_total = wrapped(this, QStringLiteral("Looking…"));
        m_remove = new QPushButton(QStringLiteral("&Remove…"), this);
        m_remove->setAutoDefault(false);
        m_remove->setEnabled(false);
        auto* done = new QPushButton(QStringLiteral("Close"), this);
        done->setAutoDefault(false);
        connect(done, &QPushButton::clicked, this, [this] { close(); });
        row->addWidget(m_total, 1);
        row->addWidget(m_remove);
        row->addWidget(done);
        layout->addLayout(row);
        connect(m_list, &QTreeWidget::itemSelectionChanged, this, [this] { m_remove->setEnabled(!m_list->selectedItems().isEmpty()); });
        connect(m_remove, &QPushButton::clicked, this, [this] { remove(); });
        look();
        resize(560, 440);
    }

private:
    // The answers can come when the window is closed.
    void look()
    {
        forgetting().fetch([self = QPointer<DataDialog>(this)](std::vector<desktop::SiteData> sites) {
            if (!self)
                return;
            self->m_list->clear();
            for (const auto& data : sites)
                new QTreeWidgetItem(self->m_list, { QString::fromStdString(data.site), QString::fromStdString(desktop::Describe(data)) });
            // A row that went stays on the screen otherwise.
            self->m_list->viewport()->update();
            self->m_total->setText(QString::fromStdString(desktop::Describe(sites)));
        });
    }
    void remove()
    {
        std::vector<std::string> sites;
        for (auto* item : m_list->selectedItems())
            sites.push_back(item->text(0).toStdString());
        if (sites.empty())
            return;
        const auto what = sites.size() == 1 ? QString::fromStdString(sites.front()) : QStringLiteral("%1 sites").arg(sites.size());
        if (!ConfirmLoss(this, QStringLiteral("Remove Site Data"),
                QStringLiteral("Remove the data of %1? You are signed out there.").arg(what), QStringLiteral("Remove")))
            return;
        m_remove->setEnabled(false);
        forgetting().remove(std::move(sites), [self = QPointer<DataDialog>(this), what] {
            if (!self)
                return;
            announce(self->m_total, QStringLiteral("The data of %1 is removed").arg(what));
            self->look();
        });
    }

    QTreeWidget* m_list;
    QLabel* m_total;
    QPushButton* m_remove;
};

} // namespace

void addSiteDataRows(QFormLayout* form)
{
    auto* parent = form->parentWidget();
    auto* forget = new QCheckBox(QStringLiteral("Forget sites when their last tab closes"), parent);
    forget->setToolTip(QString::fromUtf8(desktop::kForgetText));
    forget->setChecked(Browser::shared().profile().forgetSitesOnClose);
    QObject::connect(forget, &QCheckBox::toggled, forget, [](bool on) {
        Browser::shared().profile().forgetSitesOnClose = on;
        Browser::shared().saveSoon();
        forgetting().look();
    });
    form->addRow(forget);
    auto* row = new QWidget(parent);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* kept = new QPushButton(QStringLiteral("Sites to Keep…"), row);
    auto* data = new QPushButton(QStringLiteral("Site Data…"), row);
    layout->addWidget(kept);
    layout->addWidget(data);
    layout->addStretch();
    form->addRow(row);
    QObject::connect(kept, &QPushButton::clicked, row, [row] { (new KeptDialog(row->window()))->open(); });
    QObject::connect(data, &QPushButton::clicked, row, [row] { (new DataDialog(row->window()))->open(); });
}

} // namespace summit::kde
