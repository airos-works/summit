// Summit for KDE: live folders under the vertical tabs (#737,
// docs/live-folders.md). The lists and when they are asked for are
// common/LiveFolders.cpp's.
#include "BrowserWindow.h"
#include "Announce.h"

#include "common/LiveFolders.h"

#include <QAccessible>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using summit::desktop::Browser;
namespace live = summit::live;

namespace summit::kde {
namespace {

constexpr int kFolder = Qt::UserRole, kURL = Qt::UserRole + 1, kNote = Qt::UserRole + 2;

Browser& browser() { return Browser::shared(); }
desktop::LiveFolders& folders() { return Browser::shared().liveFolders(); }
QString qt(const std::string& text) { return QString::fromStdString(text); }

const live::Folder* Find(const std::string& id)
{
    for (const auto& folder : folders().folders())
        if (folder.id == id)
            return &folder;
    return nullptr;
}

// Its state's mark: a filled dot, a ring for a draft, so not by colour alone.
QIcon Mark(live::Row::State state, const QPalette& palette)
{
    const bool dark = palette.color(QPalette::Window).lightness() < 128;
    const QColor color = state == live::Row::State::Open ? QColor(dark ? 0x57ab5a : 0x1a7f37)
        : state == live::Row::State::Merged ? QColor(dark ? 0xa78bfa : 0x8250df)
        : state == live::Row::State::Closed ? QColor(dark ? 0xe5534b : 0xcf222e) : palette.color(QPalette::PlaceholderText);
    QPixmap image(32, 32);
    image.setDevicePixelRatio(2);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 2));
    if (state != live::Row::State::Draft)
        painter.setBrush(color);
    painter.drawEllipse(QRectF(4, 4, 8, 8));
    return QIcon(image);
}

class Tree final : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
    std::function<void(QTreeWidgetItem*, bool background)> chosen;
    std::function<void(QTreeWidgetItem*, const QPoint& global)> menu;

    // As tall as its rows: the sidebar scrolls, not the tree.
    // A message wraps, a title does not.
    void fit()
    {
        int height = 0;
        for (QTreeWidgetItemIterator each(this); *each; ++each) {
            auto* item = *each;
            int own = fontMetrics().height() + 10;
            if (item->data(0, kNote).toBool())
                own = fontMetrics().boundingRect(QRect(0, 0, std::max(60, viewport()->width() - 2 * indentation() - 8), 1000),
                    Qt::TextWordWrap, item->text(0)).height() + 8;
            if (item->sizeHint(0).height() != own)
                item->setSizeHint(0, QSize(0, own));
            if (!item->parent() || item->parent()->isExpanded())
                height += own;
        }
        setFixedHeight(height + 4);
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QTreeWidget::resizeEvent(event);
        if (event->size().width() != event->oldSize().width())
            QMetaObject::invokeMethod(this, [this] { fit(); }, Qt::QueuedConnection);
    }
    // The mark is the keyboard's place, not a second selected tab.
    void focusInEvent(QFocusEvent* event) override
    {
        QTreeWidget::focusInEvent(event);
        if (currentItem())
            currentItem()->setSelected(true);
    }
    void focusOutEvent(QFocusEvent* event) override
    {
        QTreeWidget::focusOutEvent(event);
        clearSelection();
    }
    // By key it is the current row's.
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        if (event->reason() == QContextMenuEvent::Keyboard)
            menuByKey();
        else if (auto* item = itemAt(viewport()->mapFromGlobal(event->globalPos())))
            menu(item, event->globalPos());
    }
    void menuByKey()
    {
        if (auto* item = currentItem())
            menu(item, viewport()->mapToGlobal(visualItemRect(item).bottomLeft()));
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        QTreeWidget::mouseReleaseEvent(event);
        auto* item = itemAt(event->position().toPoint());
        if (item && item->parent() && (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton))
            chosen(item, event->button() == Qt::MiddleButton || (event->modifiers() & Qt::ControlModifier));
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && currentItem()) {
            if (currentItem()->parent())
                chosen(currentItem(), event->modifiers() & Qt::ControlModifier);
            else
                currentItem()->setExpanded(!currentItem()->isExpanded());
            return;
        }
        if (event->key() == Qt::Key_F10 && (event->modifiers() & Qt::ShiftModifier))
            return menuByKey();
        QTreeWidget::keyPressEvent(event);
    }
};

} // namespace

void BrowserWindow::editLiveFolder(const std::string& id)
{
    if (m_model->isPrivate() || !m_model->webApp().empty()) {
        showNotice(QStringLiteral("Live folders are in ordinary windows."));
        return;
    }
    live::Folder folder;
    if (const auto* existing = Find(id))
        folder = *existing;
    else if (!id.empty())
        return;
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setWindowTitle(id.empty() ? QStringLiteral("New Live Folder") : QStringLiteral("Edit Live Folder"));
    auto* layout = new QVBoxLayout(dialog);
    auto* note = new QLabel(QStringLiteral("Lists pull requests or issues, asked from the site with the sign-in Summit has there. "
        "It is refreshed every five minutes while it shows. Or lists the newest posts of a feed Summit follows."), dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto choice = [&](const QStringList& names, int selected) {
        auto* box = new QComboBox(dialog);
        box->addItems(names);
        box->setCurrentIndex(selected);
        return box;
    };
    auto* service = choice({ QStringLiteral("GitHub"), QStringLiteral("GitLab"), QStringLiteral("A feed") }, static_cast<int>(folder.service));
    const bool ofFeed = folder.service == live::Service::Feed;
    auto* host = new QLineEdit(qt(folder.host), dialog);
    host->setPlaceholderText(QStringLiteral("gitlab.com"));
    auto* kind = choice({ QStringLiteral("Pull or merge requests"), QStringLiteral("Issues") }, folder.kind == live::Kind::Issues);
    auto* list = choice({ QStringLiteral("Mine"), QStringLiteral("Reviews for me"), QStringLiteral("Assigned to me"), QStringLiteral("A search or project") },
        ofFeed ? 0 : static_cast<int>(folder.list));
    auto* query = new QLineEdit(ofFeed ? QString() : qt(folder.query), dialog);
    auto* feed = new QComboBox(dialog);
    for (const auto& [id, title] : folders().feeds())
        feed->addItem(qt(title), qt(id));
    feed->setCurrentIndex(ofFeed ? feed->findData(qt(folder.query)) : feed->count() ? 0 : -1);
    auto* drafts = new QCheckBox(QStringLiteral("Hide &drafts"), dialog);
    drafts->setChecked(folder.hideDrafts);
    query->setMinimumWidth(280);
    auto* name = new QLineEdit(qt(folder.name), dialog);
    name->setPlaceholderText(QStringLiteral("Optional"));
    // The space it has, also when another one shows now.
    const std::string here = folder.space.empty() ? m_model->activeSpace().id : folder.space;
    auto* space = choice({ QStringLiteral("Every space"), folder.space.empty() ? QStringLiteral("This space") : QStringLiteral("One space") }, !folder.space.empty());
    form->addRow(QStringLiteral("S&ervice:"), service);
    form->addRow(QStringLiteral("Ser&ver:"), host);
    form->addRow(QStringLiteral("&List:"), kind);
    form->addRow(QStringLiteral("&Which:"), list);
    form->addRow(QStringLiteral("&Search:"), query);
    form->addRow(QStringLiteral("&Feed:"), feed);
    form->addRow(QString(), drafts);
    form->addRow(QStringLiteral("&Name:"), name);
    form->addRow(QStringLiteral("Show &in:"), space);
    form->setRowVisible(space, browser().spaces().size() > 1);
    auto* problem = new QLabel(dialog);
    problem->setWordWrap(true);
    problem->setTextFormat(Qt::PlainText);
    QFont bold = problem->font();
    bold.setBold(true);
    problem->setFont(bold);
    problem->hide();
    layout->addWidget(problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    buttons->addButton(id.empty() ? QStringLiteral("&Add") : QStringLiteral("&Save"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    auto update = [=] {
        const bool lab = service->currentIndex() == 1;
        form->setRowVisible(host, lab);
        const bool site = service->currentIndex() != 2;
        form->setRowVisible(kind, site);
        form->setRowVisible(list, site);
        form->setRowVisible(drafts, site && kind->currentIndex() == 0);
        form->setRowVisible(feed, !site);
        form->setRowVisible(query, site && list->currentIndex() == 3);
        query->setPlaceholderText(lab ? QStringLiteral("Project, such as group/name") : QStringLiteral("repo:owner/name label:bug"));
        problem->hide();
    };
    for (auto* box : { service, kind, list })
        connect(box, &QComboBox::currentIndexChanged, dialog, update);
    update();
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [=, this] {
        auto changed = folder;
        changed.name = name->text().toStdString();
        changed.service = static_cast<live::Service>(service->currentIndex());
        changed.host = host->text().toStdString();
        changed.kind = kind->currentIndex() ? live::Kind::Issues : live::Kind::Pulls;
        changed.list = static_cast<live::List>(list->currentIndex());
        changed.query = query->text().toStdString();
        changed.hideDrafts = drafts->isChecked();
        const bool posts = changed.service == live::Service::Feed;
        if (posts) {
            changed.query = feed->currentData().toString().toStdString();
            changed.list = live::List::Query;
        }
        changed.space = space->currentIndex() ? here : "";
        if (const auto wrong = posts && !feed->count() ? std::string("Summit follows no feed yet. The button for a page's feed, in the address field, adds one.")
                : folders().save(changed); !wrong.empty()) {
            problem->setText(qt(wrong));
            problem->show();
            announce(problem, problem->text(), true);
            return;
        }
        dialog->accept();
        const auto& profile = browser().profile();
        if (folder.id.empty() && (!profile.verticalTabs || profile.verticalTabsCollapsed))
            actionNotice("Live folders show in the vertical tabs.", { { "Show Vertical Tabs", [] {
                browser().setVerticalTabs(true);
                browser().setVerticalTabsCollapsed(false);
            } } });
    });
    dialog->show();
}

QWidget* BrowserWindow::buildLiveFolders(QWidget* parent)
{
    auto* tree = new Tree(parent);
    m_liveFolders = tree;
    tree->setAccessibleName(QStringLiteral("Live folders"));
    tree->setHeaderHidden(true);
    tree->setHeaderLabel(QStringLiteral("Live Folders")); // a screen reader reads it all the same
    tree->setFrameShape(QFrame::NoFrame);
    tree->setIndentation(14);
    tree->setExpandsOnDoubleClick(false);
    tree->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setTextElideMode(Qt::ElideRight);
    tree->setWordWrap(true);
    tree->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    tree->viewport()->setAutoFillBackground(false);
    QPalette palette = tree->palette();
    palette.setColor(QPalette::Base, Qt::transparent);
    tree->setPalette(palette);
    tree->hide();
    tree->chosen = [this](QTreeWidgetItem* item, bool background) {
        if (const auto url = item->data(0, kURL).toString(); !url.isEmpty())
            folders().open(*m_model, url.toStdString(), background);
    };
    connect(tree, &QTreeWidget::itemClicked, this, [](QTreeWidgetItem* item) {
        if (!item->parent())
            item->setExpanded(!item->isExpanded());
    });
    // Later: the list is made again, the item with it.
    auto collapsed = [this, tree](QTreeWidgetItem* item, bool now) {
        if (m_fillingLiveFolders)
            return;
        tree->fit();
        const auto id = item->data(0, kFolder).toString().toStdString();
        QMetaObject::invokeMethod(this, [id, now] { folders().setCollapsed(id, now); }, Qt::QueuedConnection);
    };
    connect(tree, &QTreeWidget::itemExpanded, this, [collapsed](QTreeWidgetItem* item) { collapsed(item, false); });
    connect(tree, &QTreeWidget::itemCollapsed, this, [collapsed](QTreeWidgetItem* item) { collapsed(item, true); });
    tree->menu = [this](QTreeWidgetItem* item, const QPoint& where) {
        const auto* folder = Find(item->data(0, kFolder).toString().toStdString());
        if (!folder)
            return;
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const std::string id = folder->id, page = live::PageURL(*folder), url = item->data(0, kURL).toString().toStdString();
        if (item->parent() && !url.empty()) {
            menu->addAction(QStringLiteral("Open"), this, [this, url] { folders().open(*m_model, url); });
            menu->addAction(QStringLiteral("Open in New Tab"), this, [this, url] { folders().open(*m_model, url, true); });
            menu->addSeparator();
        }
        menu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), QStringLiteral("&Refresh"), this, [id] { folders().refresh(id); });
        menu->addAction(folder->service == live::Service::Feed ? QStringLiteral("Open &Feeds") : folder->service == live::Service::GitLab ? QStringLiteral("Open the &List on GitLab") : QStringLiteral("Open the &List on GitHub"), this,
            [this, page] { folders().open(*m_model, page); });
        menu->addAction(QStringLiteral("&Edit…"), this, [this, id] { editLiveFolder(id); });
        menu->addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), QStringLiteral("Re&move"), this, [id] { folders().remove(id); });
        menu->popup(where);
    };
    return tree;
}

void BrowserWindow::liveFoldersChanged()
{
    if (!m_model || !m_liveFolders)
        return;
    auto* tree = static_cast<Tree*>(m_liveFolders);
    const auto& profile = browser().profile();
    const auto shown = profile.verticalTabs && !profile.verticalTabsCollapsed ? folders().foldersFor(*m_model) : std::vector<live::Folder>();
    m_fillingLiveFolders = true;
    // The keyboard's place is kept.
    QString place;
    if (auto* current = tree->currentItem())
        place = current->data(0, kFolder).toString() + QLatin1Char(' ') + current->data(0, kURL).toString();
    tree->clear();
    auto add = [&](QTreeWidgetItem* parent, const live::Folder& folder, const std::string& text, const std::string& url) {
        auto* item = new QTreeWidgetItem(parent, { qt(text).simplified() });
        item->setData(0, kFolder, qt(folder.id));
        item->setData(0, kURL, qt(url));
        if (!url.empty() && place == qt(folder.id) + QLatin1Char(' ') + qt(url))
            tree->setCurrentItem(item);
        return item;
    };
    for (const auto& folder : shown) {
        const auto& state = folders().state(folder.id);
        const std::string name = folders().name(folder);
        const size_t count = state.rows.size() + state.more;
        auto* top = new QTreeWidgetItem(tree, { qt(name) + (count ? QStringLiteral(" (%1)").arg(count) : QString()) });
        top->setData(0, kFolder, qt(folder.id));
        top->setToolTip(0, qt(name).toHtmlEscaped());
        QFont bold = tree->font();
        bold.setBold(true);
        top->setFont(0, bold);
        if (place == qt(folder.id) + QLatin1Char(' '))
            tree->setCurrentItem(top);
        for (const auto& row : state.rows) {
            auto* item = add(top, folder, row.title, row.url);
            const bool post = row.state == live::Row::State::Post;
            QString detail;
            if (!post) {
                item->setIcon(0, Mark(row.state, tree->palette()));
                detail = qt(row.place) + QStringLiteral(" · ") + QLatin1String(live::StateName(row.state));
                item->setData(0, Qt::AccessibleTextRole, qt(row.title) + QStringLiteral(", ") + detail);
            }
            if (!row.author.empty())
                detail += QStringLiteral("\nBy ") + qt(row.author);
            if (row.comments > 0)
                detail += QStringLiteral(" · ") + (row.comments == 1 ? QStringLiteral("1 comment") : QStringLiteral("%1 comments").arg(row.comments));
            item->setToolTip(0, (qt(row.title) + QLatin1Char('\n') + detail).toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
        }
        if (state.more)
            add(top, folder, std::to_string(state.more) + " more…", live::PageURL(folder));
        if (const auto text = browser().nameSettings(folders().message(folder)); !text.empty()) {
            auto* item = add(top, folder, text, "");
            item->setData(0, kNote, true);
            item->setForeground(0, tree->palette().color(QPalette::PlaceholderText));
            if (state.status == live::State::Status::SignedOut)
                add(top, folder, "Open the Sign-in Page", live::PageURL(folder))->setForeground(0, tree->palette().color(QPalette::Link));
        }
        top->setExpanded(!folder.collapsed);
    }
    if (!tree->hasFocus())
        tree->clearSelection();
    tree->setVisible(!shown.empty());
    tree->fit();
    m_fillingLiveFolders = false;
}

} // namespace summit::kde
