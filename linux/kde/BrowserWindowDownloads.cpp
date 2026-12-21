// Summit for KDE: the downloads panel of a browser window
// (linux/common/Downloads.h), a pop-up under its toolbar button, as Firefox
// has it.
#include "BrowserWindow.h"

#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using summit::desktop::Browser;
using summit::desktop::Downloads;

namespace summit::kde {

namespace {

constexpr const char* kDownload = "summitDownload";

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
        shape += std::to_string(item->id) + ':' + std::to_string(static_cast<int>(item->record.state)) + ' ';
    return shape;
}

void SetProgress(QProgressBar* progress, double fraction)
{
    if (fraction >= 0) {
        progress->setRange(0, 1000);
        progress->setValue(static_cast<int>(fraction * 1000));
    } else
        progress->setRange(0, 0); // busy
}

// A row: a double click opens a finished download's file.
class DownloadRow final : public QFrame {
public:
    DownloadRow(uint64_t id, bool openable, QWidget* parent)
        : QFrame(parent)
        , m_id(id)
        , m_openable(openable)
    {
        setProperty(kDownload, QVariant::fromValue<qulonglong>(id));
        if (openable)
            setCursor(Qt::PointingHandCursor);
    }

protected:
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (!m_openable || event->button() != Qt::LeftButton)
            return QFrame::mouseDoubleClickEvent(event);
        browser().downloads().open(m_id);
        if (auto* panel = window())
            panel->close();
    }

private:
    uint64_t m_id;
    bool m_openable;
};

// The panel. A click on the button that opened it only closes it (the
// press is not given to the button again, which would open it again).
class DownloadsPanel final : public QFrame {
public:
    DownloadsPanel(QWidget* opener, QWidget* parent)
        : QFrame(parent, Qt::Popup)
        , m_opener(opener)
    {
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
QToolButton* RowButton(const char* icon, const QString& tooltip, QWidget* parent, std::function<void()> run)
{
    auto* button = new QToolButton(parent);
    button->setIcon(QIcon::fromTheme(QLatin1String(icon)));
    button->setToolTip(tooltip);
    button->setAutoRaise(true);
    QObject::connect(button, &QToolButton::clicked, qApp, [run = std::move(run)] {
        QMetaObject::invokeMethod(qApp, [run] { run(); }, Qt::QueuedConnection);
    });
    return button;
}

} // namespace

void BrowserWindow::showDownloads()
{
    m_downloadsAction->setVisible(true);
    if (m_downloadsPanel) {
        m_downloadsPanel->raise();
        return;
    }
    // Under its button, which Compact Mode may have hidden (#686).
    if (m_model->chromeHides() && !m_model->chromeShown().top) {
        withChrome([this] { showDownloads(); });
        return;
    }
    auto* panel = new DownloadsPanel(m_downloadsButton, this);
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setFrameShape(QFrame::StyledPanel);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* scroll = new QScrollArea(panel);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_downloadsRows = new QWidget(scroll);
    auto* rows = new QVBoxLayout(m_downloadsRows);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(2);
    rows->addStretch();
    scroll->setWidget(m_downloadsRows);
    layout->addWidget(scroll, 1);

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
        m_downloadsRows = nullptr;
        m_downloadsShape.clear();
    });
    fillDownloads();
    panel->resize(420, std::clamp(m_downloadsRows->sizeHint().height() + 60, 120, 480));
    // Under the button, right edges aligned (the button may have just been
    // shown: the toolbar places it first).
    if (auto* toolbarLayout = m_downloadsButton->parentWidget()->layout())
        toolbarLayout->activate();
    QPoint corner = m_downloadsButton->mapToGlobal(QPoint(m_downloadsButton->width(), m_downloadsButton->height()));
    panel->move(corner.x() - panel->width(), corner.y());
    panel->show();
}

void BrowserWindow::downloadStarted()
{
    if (isActiveWindow())
        showDownloads();
}

void BrowserWindow::downloadsChanged()
{
    auto& downloads = browser().downloads();
    m_downloadsAction->setVisible(!downloads.items().empty());
    size_t running = std::count_if(downloads.items().begin(), downloads.items().end(),
        [](auto& item) { return item->record.state == State::Active; });
    m_downloadsButton->setToolTip(running ? QStringLiteral("Downloads (%1 in progress)").arg(running) : QStringLiteral("Downloads"));
    if (m_downloadsPanel)
        fillDownloads();
}

void BrowserWindow::fillDownloads()
{
    if (!m_downloadsRows)
        return;
    auto& downloads = browser().downloads();
    auto* rows = static_cast<QVBoxLayout*>(m_downloadsRows->layout());
    // The same downloads in the same states: the rows change in place (a
    // click on one of their buttons is not lost to rows made again).
    std::string shape = Shape(downloads);
    if (shape == m_downloadsShape && !shape.empty()) {
        for (auto* row : m_downloadsRows->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
            QVariant id = row->property(kDownload);
            auto* item = id.isValid() ? downloads.find(id.toULongLong()) : nullptr;
            if (!item)
                continue;
            if (auto* status = row->findChild<QLabel*>(QStringLiteral("status")))
                status->setText(qt(downloads.statusText(*item)));
            if (auto* progress = row->findChild<QProgressBar*>(QStringLiteral("progress")))
                SetProgress(progress, downloads.fraction(*item));
        }
        return;
    }
    m_downloadsShape = shape;
    while (rows->count() > 1) {
        auto* entry = rows->takeAt(0);
        delete entry->widget();
        delete entry;
    }
    if (downloads.items().empty()) {
        auto* empty = new QLabel(QStringLiteral("No downloads"), m_downloadsRows);
        empty->setAlignment(Qt::AlignCenter);
        empty->setEnabled(false);
        empty->setMinimumHeight(48);
        rows->insertWidget(0, empty);
        return;
    }
    int index = 0;
    for (auto& owned : downloads.items()) {
        auto& item = *owned;
        uint64_t id = item.id;
        auto* row = new DownloadRow(id, item.record.state == State::Succeeded, m_downloadsRows);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(6, 4, 4, 4);
        auto* text = new QVBoxLayout;
        text->setSpacing(2);
        auto* title = new QLabel(row);
        QString name = qt(item.record.filename.empty() ? item.record.url : item.record.filename);
        title->setText(title->fontMetrics().elidedText(name, Qt::ElideMiddle, 300));
        title->setToolTip(qt(item.record.path.empty() ? item.record.url : item.record.path));
        text->addWidget(title);
        if (item.record.state == State::Active) {
            auto* progress = new QProgressBar(row);
            progress->setObjectName(QStringLiteral("progress"));
            progress->setTextVisible(false);
            progress->setMaximumHeight(6);
            SetProgress(progress, downloads.fraction(item));
            text->addWidget(progress);
        }
        auto* status = new QLabel(qt(downloads.statusText(item)), row);
        status->setObjectName(QStringLiteral("status"));
        QFont small = status->font();
        small.setPointSizeF(small.pointSizeF() * 0.9);
        status->setFont(small);
        status->setForegroundRole(QPalette::PlaceholderText);
        text->addWidget(status);
        line->addLayout(text, 1);
        switch (item.record.state) {
        case State::Active:
            line->addWidget(RowButton("dialog-cancel", QStringLiteral("Cancel"), row, [id] { browser().downloads().cancel(id); }));
            break;
        case State::Succeeded:
            line->addWidget(RowButton("document-open-folder", QStringLiteral("Show in Folder"), row, [id] { browser().downloads().show(id); }));
            break;
        default:
            line->addWidget(RowButton("view-refresh", QStringLiteral("Try Again"), row, [id] { browser().downloads().retry(id); }));
            line->addWidget(RowButton("edit-clear-history", QStringLiteral("Remove from List"), row, [id] { browser().downloads().remove(id); }));
            break;
        }
        rows->insertWidget(index++, row);
    }
}

} // namespace summit::kde
