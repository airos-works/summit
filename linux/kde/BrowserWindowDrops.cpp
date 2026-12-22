// Summit for KDE: files and links dropped on the window (#734) open in tabs
// at that place. What opens is Browser's (common/Drops.cpp).
#include "BrowserWindow.h"

#include <QDropEvent>
#include <QLineEdit>
#include <QMimeData>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QUrl>

using summit::desktop::Browser;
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

} // namespace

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
        const QRect place = m_dropStrip->tabRect(index).translated(m_dropStrip->mapTo(this, QPoint(0, 0)));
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
    QTimer::singleShot(0, this, [this, urls = Dropped(event->mimeData()), index, own = event->source() != nullptr] {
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
