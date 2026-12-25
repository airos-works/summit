// Summit for KDE: the downloads panel of a browser window
// (linux/common/Downloads.h), a pop-up under its toolbar button, as Firefox
// has it.
#include "BrowserWindow.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QApplication>
#include <QDrag>
#include <QDropEvent>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using summit::desktop::Browser;
using summit::desktop::Downloads;

namespace summit::kde {

namespace {

constexpr const char* kPanel = "downloadsPanel";
constexpr const char* kDragSource = "downloadDrag";

Browser& browser()
{
    return Browser::shared();
}

QString qt(const std::string& text)
{
    return QString::fromStdString(text);
}

using State = summit::DownloadStatus::State;

// What the rows are made for: the downloads and their states.
std::string Shape(const Downloads& downloads)
{
    std::string shape;
    for (auto& item : downloads.items())
        shape += std::to_string(item->id) + ':' + std::to_string(static_cast<int>(item->record.state)) + (downloads.canPause(*item) ? 'p' : downloads.canResume(*item) ? 'r' : '-') + item->record.filename + '\n';
    return shape;
}

// A long reason must not push the row's buttons out of the list.
void SetStatus(QLabel* label, const QString& text)
{
    const QString shown = label->fontMetrics().elidedText(text, Qt::ElideRight, 300);
    label->setText(shown);
    label->setToolTip(shown == text ? QString() : text);
}

void SetProgress(QProgressBar* progress, double fraction)
{
    if (fraction >= 0) {
        progress->setRange(0, 1000);
        progress->setValue(static_cast<int>(fraction * 1000));
    } else
        progress->setRange(0, 0); // busy
}

// The list: an item view, for its keys, the desktop's single or double click
// and its drags. Each row's texts and buttons are a widget over its item.
class DownloadsList final : public QListWidget {
public:
    // Gives a finished download's file to a drag.
    std::function<void(uint64_t)> dragged;

    explicit DownloadsList(QWidget* parent)
        : QListWidget(parent)
    {
        describeRows();
        setAccessibleName(QStringLiteral("Downloads"));
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setDragDropMode(QAbstractItemView::DragOnly);
        setMouseTracking(true);
        connect(this, &QListWidget::itemSelectionChanged, this, [this] { colorRows(); });
    }

    int rowsHeight() const
    {
        int height = 2 * frameWidth();
        for (int row = 0; row < count(); ++row)
            height += sizeHintForRow(row);
        return height;
    }

    // The texts of the selected row, on its highlight, which is another one
    // while the list doesn't have the focus.
    void colorRows()
    {
        auto colors = palette();
        colors.setColor(QPalette::Active, QPalette::HighlightedText, colors.color(QPalette::Inactive, QPalette::HighlightedText));
        for (int row = 0; row < count(); ++row) {
            const bool selected = item(row)->isSelected();
            auto* widget = itemWidget(item(row));
            if (!widget)
                continue;
            for (auto* label : widget->findChildren<QLabel*>()) {
                label->setPalette(selected && !hasFocus() ? colors : QPalette());
                label->setForegroundRole(selected ? QPalette::HighlightedText : label->objectName() == QLatin1String("status") ? QPalette::PlaceholderText : QPalette::Text);
            }
        }
    }

protected:
    void startDrag(Qt::DropActions) override
    {
        if (auto* current = currentItem(); current && dragged)
            dragged(current->data(Qt::UserRole).toULongLong());
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QListWidget::resizeEvent(event);
        scheduleDelayedItemsLayout();
    }

    void focusInEvent(QFocusEvent* event) override
    {
        QListWidget::focusInEvent(event);
        colorRows();
    }

    void focusOutEvent(QFocusEvent* event) override
    {
        QListWidget::focusOutEvent(event);
        colorRows();
    }

private:
    void describeRows();
};

// The widget over a download's item.
class DownloadRow final : public QWidget {
public:
    explicit DownloadRow(DownloadsList* list)
        : m_list(list)
    {
    }

    DownloadsList* list() const { return m_list; }

    // None once the rows are made again.
    QListWidgetItem* item() const
    {
        for (int row = 0; row < m_list->count(); ++row)
            if (m_list->itemWidget(m_list->item(row)) == this)
                return m_list->item(row);
        return nullptr;
    }

private:
    DownloadsList* m_list;
};

// What screen readers get. Qt tells them of a list's items only, not of the
// widgets over them, so no button of a download would be there for them.
class RowAccessible final : public QAccessibleWidget {
public:
    explicit RowAccessible(DownloadRow* row)
        : QAccessibleWidget(row, QAccessible::ListItem)
        , m_row(row)
    {
    }

    QAccessibleInterface* parent() const override { return QAccessible::queryAccessibleInterface(m_row->list()); }

    QString text(QAccessible::Text kind) const override
    {
        const auto* item = kind == QAccessible::Name ? m_row->item() : nullptr;
        return item ? item->data(Qt::AccessibleTextRole).toString() : QAccessibleWidget::text(kind);
    }

    QAccessible::State state() const override
    {
        auto state = QAccessibleWidget::state();
        if (const auto* item = m_row->item()) {
            state.selectable = true;
            state.selected = item->isSelected();
            state.focusable = true;
            state.focused = m_row->list()->hasFocus() && m_row->list()->currentItem() == item;
        }
        return state;
    }

private:
    DownloadRow* m_row;
};

// Its children go by the items' rows, as in the events that Qt sends for them.
class ListAccessible final : public QAccessibleWidget {
public:
    explicit ListAccessible(DownloadsList* list)
        : QAccessibleWidget(list, QAccessible::List)
        , m_list(list)
    {
    }

    int childCount() const override { return m_list->count(); }

    QAccessibleInterface* child(int row) const override
    {
        auto* item = m_list->item(row);
        auto* widget = item ? m_list->itemWidget(item) : nullptr;
        return widget ? QAccessible::queryAccessibleInterface(widget) : nullptr;
    }

    int indexOfChild(const QAccessibleInterface* child) const override
    {
        for (int row = 0; child && row < m_list->count(); ++row)
            if (m_list->itemWidget(m_list->item(row)) == child->object())
                return row;
        return -1;
    }

    QAccessibleInterface* focusChild() const override
    {
        if (m_list->hasFocus() && m_list->currentItem())
            return child(m_list->currentRow());
        return QAccessibleWidget::focusChild();
    }

private:
    DownloadsList* m_list;
};

QAccessibleInterface* DescribeDownloads(const QString&, QObject* object)
{
    if (auto* row = dynamic_cast<DownloadRow*>(object))
        return new RowAccessible(row);
    if (auto* list = dynamic_cast<DownloadsList*>(object))
        return new ListAccessible(list);
    return nullptr;
}

void DownloadsList::describeRows()
{
    [[maybe_unused]] static const bool installed = [] {
        QAccessible::installFactory(DescribeDownloads);
        return true;
    }();
    // With a screen reader running, Qt has described the list already, while
    // it was not yet this class.
    if (!QAccessible::isActive())
        return;
    if (auto* before = QAccessible::queryAccessibleInterface(this))
        QAccessible::deleteAccessibleInterface(QAccessible::uniqueId(before));
}

// The panel. A click on the button that opened it only closes it (the
// press is not given to the button again, which would open it again). One that
// opens by itself is a part of the window: a pop-up takes every key, from the
// page the person is typing in and from the shortcuts.
class DownloadsPanel final : public QFrame {
public:
    DownloadsPanel(QWidget* opener, QWidget* parent, bool byItself)
        : QFrame(parent, byItself ? Qt::Widget : Qt::Popup)
        , m_opener(opener)
    {
        setObjectName(QLatin1String(kPanel));
        setAutoFillBackground(true);
        if (!byItself)
            return;
        // For a moment, longer while the pointer is on it.
        auto* away = new QTimer(this);
        connect(away, &QTimer::timeout, this, [this] {
            if (!underMouse())
                close();
        });
        away->start(5000);
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (m_opener && QRect(m_opener->mapToGlobal(QPoint()), m_opener->size()).contains(event->globalPosition().toPoint()))
            setAttribute(Qt::WA_NoMouseReplay);
        QFrame::mousePressEvent(event);
    }

private:
    QPointer<QWidget> m_opener;
};

// What a row's button does runs after its click: it can change the list,
// which makes the rows, and so the button, again.
// standard: its picture where the icon theme has none (a desktop without one).
QToolButton* RowButton(const char* icon, QStyle::StandardPixmap standard, const QString& tooltip, QWidget* parent, std::function<void()> run)
{
    auto* button = new QToolButton(parent);
    button->setIcon(QIcon::fromTheme(QLatin1String(icon), button->style()->standardIcon(standard)));
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    button->setAutoRaise(true);
    QObject::connect(button, &QToolButton::clicked, qApp, [run = std::move(run)] {
        QMetaObject::invokeMethod(qApp, [run] { run(); }, Qt::QueuedConnection);
    });
    return button;
}

} // namespace

void BrowserWindow::showDownloads(bool byItself)
{
    m_downloadsAction->setVisible(true);
    if (m_downloadsPanel && (byItself || m_downloadsPanel->isWindow())) {
        m_downloadsPanel->raise();
        return;
    }
    // Asked for: with the keyboard.
    delete m_downloadsPanel;
    // Under its button, which Compact Mode may have hidden (#686).
    if (m_model->chromeHides() && !m_model->chromeShown().top) {
        withChrome([this, byItself] { showDownloads(byItself); });
        return;
    }
    auto* panel = new DownloadsPanel(m_downloadsButton, this, byItself);
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setFrameShape(QFrame::StyledPanel);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* list = new DownloadsList(panel);
    m_downloadsList = list;
    // The desktop's click, or Return: a finished download's file opens.
    connect(list, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) { openDownload(item->data(Qt::UserRole).toULongLong()); });
    // Outside the list's own event: it can go while the drag lasts.
    list->dragged = [this](uint64_t id) {
        QMetaObject::invokeMethod(this, [this, id] { dragDownload(id); }, Qt::QueuedConnection);
    };
    layout->addWidget(list, 1);

    auto* footer = new QHBoxLayout;
    auto* clear = new QPushButton(QStringLiteral("&Clear List"), panel);
    connect(clear, &QPushButton::clicked, this, [] {
        QMetaObject::invokeMethod(qApp, [] { browser().downloads().clear(); }, Qt::QueuedConnection);
    });
    auto* folder = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-downloads")), QStringLiteral("Open Downloads &Folder"), panel);
    connect(folder, &QPushButton::clicked, this, [panel] {
        browser().downloads().show(0);
        panel->close();
    });
    footer->addWidget(clear);
    footer->addStretch();
    footer->addWidget(folder);
    layout->addLayout(footer);

    m_downloadsPanel = panel;
    m_downloadsShape.clear();
    connect(panel, &QObject::destroyed, this, [this] {
        m_downloadsShape.clear();
    });
    fillDownloads();
    panel->resize(420, std::clamp(list->rowsHeight() + footer->sizeHint().height() + 30, 120, 480));
    // Under the button, right edges aligned (the button may have just been
    // shown: the toolbar places it first).
    if (auto* toolbarLayout = m_downloadsButton->parentWidget()->layout())
        toolbarLayout->activate();
    const QPoint below(m_downloadsButton->width(), m_downloadsButton->height());
    const QPoint corner = byItself ? m_downloadsButton->mapTo(this, below) : m_downloadsButton->mapToGlobal(below);
    panel->move(byItself ? std::max(0, corner.x() - panel->width()) : std::max(mapToGlobal(QPoint()).x(), corner.x() - panel->width()), corner.y());
    panel->show();
    panel->raise();
    if (!byItself)
        list->setFocus(Qt::PopupFocusReason);
}

void BrowserWindow::openDownload(uint64_t id)
{
    const auto* item = browser().downloads().find(id);
    if (!item || item->record.state != State::Succeeded)
        return;
    // It can ask first, in the window.
    if (m_downloadsPanel)
        m_downloadsPanel->close();
    browser().downloads().open(id);
}

// A finished download's file, to another program or a page: always a copy.
// One whose file is gone doesn't drag.
void BrowserWindow::dragDownload(uint64_t id)
{
    const std::string path = browser().downloads().fileToDrag(id);
    if (path.empty() || !(QApplication::mouseButtons() & Qt::LeftButton))
        return;
    auto* source = new QObject(this);
    source->setObjectName(QLatin1String(kDragSource));
    auto* drag = new QDrag(source);
    auto* data = new QMimeData;
    // The name's own bytes: one that is not UTF-8 is a file too.
    data->setUrls({ QUrl::fromEncoded("file://" + QByteArray::fromStdString(path).toPercentEncoding("/")) });
    drag->setMimeData(data);
    const auto type = QMimeDatabase().mimeTypeForFile(QFile::decodeName(path.c_str()), QMimeDatabase::MatchExtension);
    drag->setPixmap(QIcon::fromTheme(type.iconName(), QIcon::fromTheme(type.genericIconName(), style()->standardIcon(QStyle::SP_FileIcon))).pixmap(QSize(32, 32), devicePixelRatioF()));
    // The page under the list may be where it goes. The drag starts from the
    // list, so that goes once the drag is on its way.
    QTimer::singleShot(0, source, [panel = m_downloadsPanel] {
        if (panel)
            panel->close();
    });
    QPointer<BrowserWindow> self(this);
    drag->exec(Qt::CopyAction);
    browser().downloads().draggedAway(id);
    if (self)
        source->deleteLater();
}

bool BrowserWindow::dragsDownload(const QDropEvent* event)
{
    return event->source() && event->source()->objectName() == QLatin1String(kDragSource);
}

void BrowserWindow::downloadStarted()
{
    if (isActiveWindow())
        showDownloads(true);
}

void BrowserWindow::downloadsChanged()
{
    auto& downloads = browser().downloads();
    m_downloadsAction->setVisible(!downloads.items().empty());
    size_t running = std::count_if(downloads.items().begin(), downloads.items().end(),
        [](auto& item) { return item->record.state == State::Active; });
    m_downloadsButton->setToolTip(running ? QStringLiteral("Downloads (%1 in progress)").arg(running) : QStringLiteral("Downloads"));
    m_downloadsButton->setAccessibleName(m_downloadsButton->toolTip());
    if (m_downloadsPanel)
        fillDownloads();
}

void BrowserWindow::fillDownloads()
{
    auto* list = static_cast<DownloadsList*>(m_downloadsList.data());
    if (!list)
        return;
    auto& downloads = browser().downloads();
    const auto describe = [&](QListWidgetItem* row, const Downloads::Item& item) {
        const std::string& name = item.record.filename.empty() ? item.record.url : item.record.filename;
        row->setData(Qt::AccessibleTextRole, qt(name + ", " + downloads.statusText(item)));
    };
    // The same downloads in the same states: the rows change in place (a
    // click on one of their buttons is not lost to rows made again).
    std::string shape = Shape(downloads);
    if (shape == m_downloadsShape && !shape.empty()) {
        for (int index = 0; index < list->count(); ++index) {
            auto* row = list->item(index);
            auto* item = downloads.find(row->data(Qt::UserRole).toULongLong());
            auto* widget = list->itemWidget(row);
            if (!item || !widget)
                continue;
            describe(row, *item);
            if (auto* status = widget->findChild<QLabel*>(QStringLiteral("status")))
                SetStatus(status, qt(downloads.statusText(*item)));
            if (auto* progress = widget->findChild<QProgressBar*>(QStringLiteral("progress")))
                SetProgress(progress, downloads.fraction(*item));
        }
        return;
    }
    m_downloadsShape = shape;
    // The same download stays the current one.
    const auto current = list->currentItem() ? list->currentItem()->data(Qt::UserRole) : QVariant();
    const bool selected = list->currentItem() && list->currentItem()->isSelected();
    const int scrolled = list->verticalScrollBar()->value();
    list->clear();
    if (downloads.items().empty()) {
        auto* empty = new QListWidgetItem(list);
        empty->setFlags(Qt::NoItemFlags);
        empty->setSizeHint(QSize(0, 48));
        auto* label = new QLabel(QStringLiteral("No downloads"));
        label->setAlignment(Qt::AlignCenter);
        label->setEnabled(false);
        list->setItemWidget(empty, label);
        return;
    }
    for (auto& owned : downloads.items()) {
        auto& item = *owned;
        uint64_t id = item.id;
        auto* entry = new QListWidgetItem(list);
        entry->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
        entry->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | (item.record.state == State::Succeeded ? Qt::ItemIsDragEnabled : Qt::NoItemFlags));
        describe(entry, item);
        auto* row = new DownloadRow(list);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(6, 4, 4, 4);
        auto* text = new QVBoxLayout;
        text->setSpacing(2);
        auto* title = new QLabel(row);
        QString name = qt(item.record.filename.empty() ? item.record.url : item.record.filename);
        title->setText(title->fontMetrics().elidedText(name, Qt::ElideMiddle, 300));
        title->setToolTip(qt(item.record.path.empty() ? item.record.url : item.record.path));
        text->addWidget(title);
        if (item.record.state == State::Active || item.record.state == State::Paused) {
            auto* progress = new QProgressBar(row);
            progress->setObjectName(QStringLiteral("progress"));
            progress->setTextVisible(false);
            progress->setMaximumHeight(6);
            SetProgress(progress, downloads.fraction(item));
            text->addWidget(progress);
        }
        auto* status = new QLabel(row);
        status->setObjectName(QStringLiteral("status"));
        QFont small = status->font();
        small.setPointSizeF(small.pointSizeF() * 0.9);
        status->setFont(small);
        SetStatus(status, qt(downloads.statusText(item)));
        status->setForegroundRole(QPalette::PlaceholderText);
        text->addWidget(status);
        line->addLayout(text, 1);
        switch (item.record.state) {
        case State::Active:
            if (downloads.canPause(item))
                line->addWidget(RowButton("media-playback-pause", QStyle::SP_MediaPause, QStringLiteral("Pause"), row, [id] { browser().downloads().pause(id); }));
            line->addWidget(RowButton("dialog-cancel", QStyle::SP_DialogCancelButton, QStringLiteral("Cancel"), row, [id] { browser().downloads().cancel(id); }));
            break;
        case State::Succeeded:
            line->addWidget(RowButton("document-open", QStyle::SP_FileIcon, QStringLiteral("Open"), row, [self = QPointer(this), id] {
                if (self)
                    self->openDownload(id);
            }));
            line->addWidget(RowButton("document-open-folder", QStyle::SP_DirOpenIcon, QStringLiteral("Show in Folder"), row, [id] { browser().downloads().show(id); }));
            break;
        case State::Paused:
            line->addWidget(RowButton("media-playback-start", QStyle::SP_MediaPlay, QStringLiteral("Resume"), row, [id] { browser().downloads().resume(id); }));
            line->addWidget(RowButton("dialog-cancel", QStyle::SP_DialogCancelButton, QStringLiteral("Cancel"), row, [id] { browser().downloads().cancel(id); }));
            break;
        default:
            if (downloads.canResume(item))
                line->addWidget(RowButton("media-playback-start", QStyle::SP_MediaPlay, QStringLiteral("Resume"), row, [id] { browser().downloads().resume(id); }));
            else
                line->addWidget(RowButton("view-refresh", QStyle::SP_BrowserReload, QStringLiteral("Try Again"), row, [id] { browser().downloads().retry(id); }));
            line->addWidget(RowButton("edit-clear-history", QStyle::SP_LineEditClearButton, QStringLiteral("Remove from List"), row, [id] { browser().downloads().remove(id); }));
            break;
        }
        entry->setSizeHint(QSize(0, row->sizeHint().height()));
        list->setItemWidget(entry, row);
        if (current.isValid() && current.toULongLong() == id)
            list->setCurrentItem(entry, selected ? QItemSelectionModel::ClearAndSelect : QItemSelectionModel::NoUpdate);
    }
    list->colorRows();
    list->doItemsLayout();
    list->verticalScrollBar()->setValue(scrolled);
}

} // namespace summit::kde
