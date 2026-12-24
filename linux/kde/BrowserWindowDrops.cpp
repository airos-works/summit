// Summit for KDE: files and links dropped on the window (#734) open in tabs
// at that place. What opens is Browser's (common/Drops.cpp).
#include "BrowserWindow.h"
#include "WebViewWidget.h"
#include "common/PageDrops.h"

#include "core/Address.h"

#include <QDropEvent>
#include <QFile>
#include <QLineEdit>
#include <QMimeData>
#include <QPointer>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QUrl>

using summit::desktop::Browser;
using summit::desktop::PageDrop;
using summit::desktop::PageDrops;
using summit::desktop::Tab;

namespace summit::kde {

namespace {

std::vector<std::string> Dropped(const QMimeData* data)
{
    std::vector<std::string> urls;
    if (!data)
        return urls;
    if (data->hasUrls()) {
        for (const QUrl& url : data->urls())
            urls.push_back(url.toEncoded().toStdString());
        return urls;
    }
    return data->hasText() ? Browser::droppedAddresses(data->text().toStdString()) : urls;
}

bool HasFiles(const QMimeData* data)
{
    if (!data || !data->hasUrls())
        return false;
    for (const QUrl& url : data->urls())
        if (url.isLocalFile())
            return true;
    return false;
}

// The same for a page. What is dragged out of Summit may be a page's own
// choice: it does not get to name the files here.
PageDrop ForPage(const QMimeData* data, bool own)
{
    PageDrop drop;
    if (!data)
        return drop;
    for (const QUrl& url : data->urls()) {
        if (url.isLocalFile()) {
            if (!own)
                drop.files.push_back(LocalPath(url));
        } else if (const std::string address = summit::WebActionURL(url.toEncoded().toStdString()); !address.empty())
            drop.uris += address + "\r\n";
    }
    // A file manager's drag names the folders in its text.
    if (!drop.files.empty() || (HasFiles(data) && own))
        return { drop.files, {}, {}, {} };
    drop.text = data->text().toStdString();
    drop.html = data->html().toStdString();
    return drop;
}

} // namespace

std::string LocalPath(const QUrl& url)
{
    // toLocalFile() replaces what is not UTF-8 in a name, and then there is no such file.
    if (url.host().isEmpty())
        return QByteArray::fromPercentEncoding(url.path(QUrl::FullyEncoded).toLatin1()).toStdString();
    return QFile::encodeName(url.toLocalFile()).toStdString();
}

// The page has the first word about what is over it (#756). What it does not
// take is the window's.
bool BrowserWindow::dragOverPage(QDropEvent* event, QPoint point)
{
    WebViewWidget* page = nullptr;
    for (auto* widget = childAt(point); widget && widget != this && !page; widget = widget->parentWidget())
        page = qobject_cast<WebViewWidget*>(widget);
    const bool drop = event->type() == QEvent::Drop;
    auto* from = qobject_cast<WebViewWidget*>(event->source());
    if (from && from != page)
        from->dragGoesOn({}, false);
    if (!page || !page->webView()) {
        PageDrops::left();
        return false;
    }
    if (!(event->possibleActions() & (Qt::CopyAction | Qt::LinkAction)))
        return false;
    const auto accept = [&] {
        markDrop({});
        event->setDropAction(event->possibleActions() & Qt::CopyAction ? Qt::CopyAction : Qt::LinkAction);
        event->accept();
        return true;
    };
    if (from == page) {
        page->dragGoesOn(page->mapFrom(this, point), drop);
        return accept();
    }
    const bool own = event->source() && !dragsDownload(event);
    const PageDrop what = ForPage(event->mimeData(), own);
    if (what.empty()) {
        PageDrops::left();
        return false;
    }
    const QPointF place = page->pagePosition(page->mapFrom(this, point));
    // The answer comes later, and Qt asks no more once an event is refused. A
    // window with tabs takes what the page does not want; in an app's nothing
    // happens to it.
    if (!drop)
        return (PageDrops::over(page->webView(), place.x(), place.y(), what) || !m_model->webApp().empty()) && accept();
    QRect mark;
    const size_t index = dropIndexAt(point, &mark);
    const auto urls = m_model->webApp().empty() ? Dropped(event->mimeData()) : std::vector<std::string>();
    PageDrops::drop(page->webView(), place.x(), place.y(), what, [self = QPointer(this), page = QPointer(page), urls, index, own](bool taken) {
        if (!self || (!taken && (urls.empty() || !Browser::shared().openDropped(*self->m_model, urls, index, own))))
            return;
        self->activateWindow();
        self->raise();
        if (taken && page)
            page->setFocus();
    });
    return accept();
}

// Where a drop at a place of the window goes, and the line that shows it.
size_t BrowserWindow::dropIndexAt(QPoint point, QRect* mark)
{
    const size_t end = m_model->tabs().size();
    for (auto& [id, tile] : m_pinnedTiles) {
        const QRect place(tile->mapTo(this, QPoint(0, 0)), tile->size());
        Tab* tab = tile->isVisible() && place.contains(point) ? m_model->find(id) : nullptr;
        if (const int index = tab ? indexOf(*tab) : -1; index >= 0) {
            const bool after = point.x() > place.center().x();
            *mark = QRect(after ? place.right() - 1 : place.left(), place.top(), 2, place.height());
            return size_t(index) + (after ? 1 : 0);
        }
    }
    const QPoint inBar = m_dropStrip->mapFrom(this, point);
    if (m_dropStrip->isVisible() && m_dropStrip->rect().contains(inBar)) {
        const int index = m_dropStrip->tabAt(inBar);
        if (index < 0)
            return end;
        const bool rows = m_dropStrip->shape() == QTabBar::RoundedWest || m_dropStrip->shape() == QTabBar::RoundedEast;
        const QRect place = tabRow(index).translated(m_dropStrip->mapTo(this, QPoint(0, 0)));
        const bool after = rows ? point.y() > place.center().y() : point.x() > place.center().x();
        *mark = rows ? QRect(place.left(), after ? place.bottom() - 1 : place.top(), place.width(), 2)
                     : QRect(after ? place.right() - 1 : place.left(), place.top(), 2, place.height());
        return size_t(index) + (after ? 1 : 0);
    }
    for (QWidget* strip : std::initializer_list<QWidget*> { m_tabRow, m_tabSidebar })
        if (strip->isVisible() && strip->rect().contains(strip->mapFrom(this, point)))
            return end;
    // The toolbar and the page: next to the tab shown.
    Tab* tab = m_model->selected();
    const int index = tab ? indexOf(*tab) : -1;
    return index < 0 ? end : size_t(index) + 1;
}

void BrowserWindow::markDrop(const QRect& place)
{
    if (!m_dropMark) {
        m_dropMark = new QWidget(this);
        m_dropMark->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_dropMark->setAutoFillBackground(true);
        QPalette colors = m_dropMark->palette();
        colors.setColor(QPalette::Window, palette().color(QPalette::Highlight));
        m_dropMark->setPalette(colors);
    }
    m_dropMark->setVisible(!place.isNull());
    if (!place.isNull()) {
        m_dropMark->setGeometry(place);
        m_dropMark->raise();
    }
}

// A drag of files or links over the window: true when it is taken.
bool BrowserWindow::openableDrag(QDropEvent* event, QPoint point)
{
    // An app's window has one page.
    if (!m_model->webApp().empty() || Dropped(event->mimeData()).empty())
        return false;
    QRect mark;
    dropIndexAt(point, &mark);
    markDrop(mark);
    // Never as a move: the file stays where it is.
    if (!(event->possibleActions() & (Qt::CopyAction | Qt::LinkAction)))
        return false;
    event->setDropAction(event->possibleActions() & Qt::CopyAction ? Qt::CopyAction : Qt::LinkAction);
    event->accept();
    return true;
}

bool BrowserWindow::openDrop(QDropEvent* event, QPoint point)
{
    if (!openableDrag(event, point))
        return false;
    QRect mark;
    const size_t index = dropIndexAt(point, &mark);
    markDrop({});
    // After the drag, which the other application waits for.
    QTimer::singleShot(0, this, [this, urls = Dropped(event->mimeData()), index, own = event->source() && !dragsDownload(event)] {
        if (Browser::shared().openDropped(*m_model, urls, index, own)) {
            activateWindow();
            raise();
        }
    });
    return true;
}

void BrowserWindow::dragLeaveEvent(QDragLeaveEvent* event)
{
    markDrop({});
    PageDrops::left();
    QMainWindow::dragLeaveEvent(event);
}

// The address field takes links as text; files dropped on it open.
void BrowserWindow::installDrops(QTabBar* strip)
{
    m_dropStrip = strip;
    struct Files : QObject {
        BrowserWindow* window;
        Files(BrowserWindow* window) : QObject(window), window(window) { }
        bool eventFilter(QObject* object, QEvent* event) override
        {
            const auto type = event->type();
            if (type != QEvent::DragEnter && type != QEvent::DragMove && type != QEvent::Drop)
                return false;
            auto* drop = static_cast<QDropEvent*>(event);
            if (!HasFiles(drop->mimeData()))
                return false;
            const QPoint point = static_cast<QWidget*>(object)->mapTo(window, drop->position().toPoint());
            return type == QEvent::Drop ? window->openDrop(drop, point) : window->openableDrag(drop, point);
        }
    };
    m_address->installEventFilter(new Files(this));
}

} // namespace summit::kde
