// Summit for KDE: a page in a Qt widget (WebViewWidget.h).
#include "WebViewWidget.h"

#include "WPEDisplayQt.h"
#include "common/Browser.h"
#include "common/FrameStats.h"
#include "common/Keymap.h"
#include "common/PageCommands.h"
#include "common/PageDrops.h"
#include "common/PagePinch.h"
#include "common/PageTools.h"
#include "core/DarkPages.h"

#include <QApplication>
#include <QCursor>
#include <QDrag>
#include <QGuiApplication>
#include <QImage>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QNativeGestureEvent>
#include <QToolTip>
#include <QTouchEvent>
#include <QWheelEvent>
#include <QWindow>

#include <epoxy/egl.h>
#include <epoxy/gl.h>

#include <cmath>
#include <cstring>
#include <utility>

namespace summit::kde {

namespace {

// A touchpad that brings nothing for so long has ended its scroll (X11). Longer
// than the 150 ms of which the engine takes the speed of a glide: Qt gives a
// mouse wheel's turns there as pixels too, and a wheel never glides.
constexpr int kScrollPauseMs = 200;

WPEModifiers wpeModifiers(Qt::KeyboardModifiers keys, Qt::MouseButtons buttons = Qt::NoButton)
{
    unsigned modifiers = 0;
    if (keys & Qt::ControlModifier)
        modifiers |= WPE_MODIFIER_KEYBOARD_CONTROL;
    if (keys & Qt::ShiftModifier)
        modifiers |= WPE_MODIFIER_KEYBOARD_SHIFT;
    if (keys & Qt::AltModifier)
        modifiers |= WPE_MODIFIER_KEYBOARD_ALT;
    if (keys & Qt::MetaModifier)
        modifiers |= WPE_MODIFIER_KEYBOARD_META;
    if (buttons & Qt::LeftButton)
        modifiers |= WPE_MODIFIER_POINTER_BUTTON1;
    if (buttons & Qt::MiddleButton)
        modifiers |= WPE_MODIFIER_POINTER_BUTTON2;
    if (buttons & Qt::RightButton)
        modifiers |= WPE_MODIFIER_POINTER_BUTTON3;
    return static_cast<WPEModifiers>(modifiers);
}

guint wpeButton(Qt::MouseButton button)
{
    switch (button) {
    case Qt::LeftButton:
        return 1;
    case Qt::MiddleButton:
        return 2;
    case Qt::RightButton:
        return 3;
    default:
        return 0;
    }
}

WPEInputSource wpeSource(const QInputEvent* event)
{
    const QInputDevice* device = event->device();
    switch (device ? device->type() : QInputDevice::DeviceType::Mouse) {
    case QInputDevice::DeviceType::TouchScreen:
        return WPE_INPUT_SOURCE_TOUCHSCREEN;
    case QInputDevice::DeviceType::TouchPad:
        return WPE_INPUT_SOURCE_TOUCHPAD;
    case QInputDevice::DeviceType::Stylus:
    case QInputDevice::DeviceType::Airbrush:
        return WPE_INPUT_SOURCE_PEN;
    case QInputDevice::DeviceType::Keyboard:
        return WPE_INPUT_SOURCE_KEYBOARD;
    default:
        return WPE_INPUT_SOURCE_MOUSE;
    }
}

// CSS cursor names (as WebKit gives them) and Qt's shapes.
Qt::CursorShape cursorShape(const char* name)
{
    struct Entry {
        const char* name;
        Qt::CursorShape shape;
    };
    static const Entry entries[] = {
        { "default", Qt::ArrowCursor }, { "pointer", Qt::PointingHandCursor }, { "text", Qt::IBeamCursor },
        { "vertical-text", Qt::IBeamCursor }, { "wait", Qt::WaitCursor }, { "progress", Qt::BusyCursor },
        { "help", Qt::WhatsThisCursor }, { "crosshair", Qt::CrossCursor }, { "move", Qt::SizeAllCursor },
        { "all-scroll", Qt::SizeAllCursor }, { "not-allowed", Qt::ForbiddenCursor }, { "no-drop", Qt::ForbiddenCursor },
        { "grab", Qt::OpenHandCursor }, { "grabbing", Qt::ClosedHandCursor }, { "col-resize", Qt::SplitHCursor },
        { "row-resize", Qt::SplitVCursor }, { "ew-resize", Qt::SizeHorCursor }, { "e-resize", Qt::SizeHorCursor },
        { "w-resize", Qt::SizeHorCursor }, { "ns-resize", Qt::SizeVerCursor }, { "n-resize", Qt::SizeVerCursor },
        { "s-resize", Qt::SizeVerCursor }, { "nesw-resize", Qt::SizeBDiagCursor }, { "ne-resize", Qt::SizeBDiagCursor },
        { "sw-resize", Qt::SizeBDiagCursor }, { "nwse-resize", Qt::SizeFDiagCursor }, { "nw-resize", Qt::SizeFDiagCursor },
        { "se-resize", Qt::SizeFDiagCursor }, { "copy", Qt::DragCopyCursor }, { "alias", Qt::DragLinkCursor },
        { "context-menu", Qt::ArrowCursor }, { "cell", Qt::CrossCursor }, { "zoom-in", Qt::CrossCursor },
        { "zoom-out", Qt::CrossCursor }, { "none", Qt::BlankCursor },
    };
    for (const auto& entry : entries) {
        if (name && !strcmp(name, entry.name))
            return entry.shape;
    }
    return Qt::ArrowCursor;
}

void releaseBuffer(WPEView* view, WPEBuffer*& buffer)
{
    if (!buffer)
        return;
    if (view)
        wpe_view_buffer_released(view, buffer);
    g_object_unref(buffer);
    buffer = nullptr;
}

} // namespace

WebViewWidget::WebViewWidget(WebKitWebView* webView, QWidget* parent)
    : QWidget(parent)
    , m_webView(WEBKIT_WEB_VIEW(g_object_ref(webView)))
    , m_view(webkit_web_view_get_wpe_view(webView))
{
    summit::desktop::WatchPinch(m_webView, m_view);
    setUp();
}

WebViewWidget::WebViewWidget(WPEView* view, QWidget* parent)
    : QWidget(parent)
    , m_holdsView(true)
    , m_view(WPE_VIEW(g_object_ref(view)))
{
    toplevelTitlesWindow(m_view);
    setUp();
}

void WebViewWidget::setUp()
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    m_scrollEnd.setSingleShot(true);
    connect(&m_scrollEnd, &QTimer::timeout, this, &WebViewWidget::endScroll);
    // Qt drops a change of window that happens while a popup is open: the page gets
    // no focus event then, or one that is wrong. The window's own focus is right.
    connect(qApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow* now) {
        if (!m_view || QApplication::focusWidget() != this)
            return;
        if (now && now == window()->windowHandle()) {
            if (!QApplication::activePopupWidget())
                wpe_view_focus_in(m_view);
        } else if (m_menuOpen && !(now && now->type() == Qt::Popup))
            wpe_view_focus_out(m_view);
    });
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_InputMethodEnabled);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    attachWidget(m_view, this);
    if (g_signal_lookup("summit-tooltip-changed", WPE_TYPE_VIEW)) {
        g_signal_connect(m_view, "summit-tooltip-changed", G_CALLBACK(+[](WPEView* view, const char* text, WebViewWidget* widget) {
            if (attachedWidget(view) != widget || !widget->m_pointerInside)
                return;
            if (!widget->toolTip().isEmpty())
                QToolTip::hideText();
            // Qt wraps rich text. Escape all page text before adding the
            // wrapper so even a title containing HTML displays literally.
            auto tip = QString::fromUtf8(text).toHtmlEscaped();
            if (!tip.isEmpty())
                tip = QStringLiteral("<qt>") + tip.replace(QLatin1Char('\n'), QStringLiteral("<br>")) + QStringLiteral("</qt>");
            widget->setToolTip(tip);
        }), this);
    }
    if (!PageCanvas::windowHasOne(window()))
        m_canvas = PageCanvas::take(this, this);
    static bool grabberSet = false;
    if (!grabberSet) {
        grabberSet = true;
        summit::desktop::frames::SetGrabber([](WPEView* view, summit::desktop::frames::Picture& picture) {
            auto* widget = attachedWidget(view);
            return widget && widget->grabFrame(picture);
        });
    }
}

bool WebViewWidget::grabFrame(summit::desktop::frames::Picture& picture)
{
    if (!m_current && !m_pending)
        return false;
    // A hidden page has none.
    const bool borrowed = !m_canvas;
    if (borrowed)
        m_canvas = PageCanvas::take(this, this);
    // What the widget draws, cut to the page (Responsive Design Mode leaves
    // a margin around it); the grab paints, so a real paint follows to let
    // the engine know its frame is on screen.
    QImage image = m_canvas->grabFramebuffer();
    if (borrowed)
        dropCanvas();
    else
        m_canvas->update();
    if (image.isNull())
        return false;
    const qreal ratio = devicePixelRatioF();
    const QRect page = pageRect();
    const QRect pixels = QRect(std::lround(page.x() * ratio), std::lround(page.y() * ratio), std::lround(page.width() * ratio),
        std::lround(page.height() * ratio)).intersected(QRect(QPoint(0, 0), image.size()));
    if (pixels.isEmpty())
        return false;
    image = image.copy(pixels).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    picture.width = image.width();
    picture.height = image.height();
    picture.stride = static_cast<int>(image.bytesPerLine());
    picture.pixels.assign(image.constBits(), image.constBits() + image.sizeInBytes());
    return true;
}

WebViewWidget::~WebViewWidget()
{
    g_signal_handlers_disconnect_by_data(m_view, this);
    if (attachedWidget(m_view) == this) {
        attachWidget(m_view, nullptr);
        summit::kde::bindToplevel(m_view, nullptr);
    }
    flushPending();
    // With its window perhaps, which takes nothing back then.
    delete std::exchange(m_canvas, nullptr);
    releaseBuffer(m_view, m_previous);
    releaseBuffer(m_view, m_current);
    g_clear_object(&m_imContext);
    if (m_webView)
        g_object_unref(m_webView);
    if (m_holdsView)
        g_object_unref(m_view);
}

void WebViewWidget::setInputMethodContext(WPEInputMethodContext* context)
{
    if (g_set_object(&m_imContext, context) && QGuiApplication::focusObject() == this)
        QGuiApplication::inputMethod()->update(Qt::ImQueryAll);
}

// ---------------------------------------------------------------- frames

void WebViewWidget::present(WPEBuffer* buffer, const WPERectangle*, unsigned)
{
    flushPending();
    if (m_fence.ready(m_view, buffer, this, [](void* data, WPEBuffer* ready) {
        static_cast<WebViewWidget*>(data)->queueFrame(ready);
    }))
        queueFrame(buffer);
}

void WebViewWidget::flushPending()
{
    m_fence.cancel();
    flushRendered();
    // Replaced, hidden or closed before paint. It was already delivered.
    if (auto* pending = std::exchange(m_pending, nullptr)) {
        summit::desktop::frames::Shown(m_view);
        summit::desktop::frames::Acknowledge(m_view, pending);
        releaseBuffer(m_view, pending);
    }
}

void WebViewWidget::queueFrame(WPEBuffer* buffer)
{
    if (attachedWidget(m_view) != this) {
        summit::desktop::frames::SkipFrame(m_view, buffer);
        return;
    }
    m_pending = WPE_BUFFER(g_object_ref(buffer));
    summit::desktop::frames::Delivered(m_view);
    if (!isVisible() || window()->property("summitPagesOccluded").toBool())
        keepPending();
    updateCanvas();
}

// The window or its tab is out of view and does not paint: the frame counts as
// shown, and is what it shows first when it is back. Dropped, the engine would
// think it is on screen and the widget show the one before: stretched if it was
// resized, or a tab that was left while it loaded without what it loaded.
void WebViewWidget::keepPending()
{
    flushRendered();
    if (!m_pending)
        return;
    releaseBuffer(m_view, m_previous);
    releaseBuffer(m_view, m_current);
    m_current = std::exchange(m_pending, nullptr);
    summit::desktop::frames::Shown(m_view);
    summit::desktop::frames::Acknowledge(m_view, m_current);
}

void WebViewWidget::takeCanvas()
{
    if (!m_canvas)
        m_canvas = PageCanvas::take(this, this);
    m_canvas->setGeometry(rect());
    m_canvas->show();
}

void WebViewWidget::dropCanvas()
{
    if (m_canvas)
        PageCanvas::giveBack(std::exchange(m_canvas, nullptr));
    // Nothing samples it any more.
    releaseBuffer(m_view, m_previous);
}

void WebViewWidget::updateCanvas()
{
    if (m_canvas)
        m_canvas->update();
}

void WebViewWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (m_canvas)
        m_canvas->setGeometry(rect());
    // The page follows its widget (a window resize, a tile's splitter,
    // #336): before, only showing the widget told the engine its size, and
    // a resized window kept showing the page at its old size, stretched.
    if (isVisible())
        resizePage();
}

QRect WebViewWidget::pageRect() const
{
    if (!m_pageSize.isValid())
        return rect();
    QSize size = m_pageSize.boundedTo(this->size());
    return QRect(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size);
}

void WebViewWidget::resizePage()
{
    const QSize size = pageRect().size();
    if (m_view && size.width() > 0 && size.height() > 0
        && (wpe_view_get_width(m_view) != size.width() || wpe_view_get_height(m_view) != size.height()))
        wpe_view_resized(m_view, size.width(), size.height());
}

void WebViewWidget::setPageSize(QSize size)
{
    if (size == m_pageSize)
        return;
    m_pageSize = size;
    if (isVisible())
        resizePage();
    updateCanvas();
}

void WebViewWidget::paintCanvas(PageCanvas& canvas)
{
    if (m_pending) {
        // The frame shown until now is let go once this one is on screen.
        if (m_current) {
            releaseBuffer(m_view, m_previous);
            m_previous = m_current;
        }
        m_current = m_pending;
        m_pending = nullptr;
        m_renderedPending = m_current;
    }
    const qreal ratio = devicePixelRatioF();
    const QRect page = pageRect();
    QRectF pageInPixels(page.x() * ratio, page.y() * ratio, page.width() * ratio, page.height() * ratio);
    // The page got taller or lower and its new frame is not here yet (#732):
    // the last one stays where it is, from the top, and is not stretched.
    const bool fits = m_current && std::abs(wpe_buffer_get_width(m_current) - pageInPixels.width()) <= 1;
    const bool covers = fits && !m_pageSize.isValid() && std::abs(wpe_buffer_get_height(m_current) - pageInPixels.height()) <= 1;
    if (fits)
        pageInPixels.setHeight(wpe_buffer_get_height(m_current));
    // A frame that covers all of it goes over the one before, which stays when
    // the new one is empty (a page's new web process). Else below it is white, a
    // dark page's colour (#739), or the neutral background around a page in
    // Responsive Design Mode.
    if (!covers || !canvas.hasPicture()) {
        if (m_pageSize.isValid())
            canvas.clear(0.55f, 0.55f, 0.57f);
        else if (summit::desktop::PageTools::hasDarkBackground(m_webView)) {
            constexpr float shade = (summit::darkpages::kBackground & 0xff) / 255.0f;
            canvas.clear(shade, shade, shade);
        } else
            canvas.clear(1, 1, 1);
    }
    if (!m_current)
        return;
    canvas.draw(m_current, pageInPixels);
}

void WebViewWidget::canvasSwapped()
{
    flushRendered();
    // The texture sampled the previous frame for the last time already.
    releaseBuffer(m_view, m_previous);
}

void WebViewWidget::flushRendered()
{
    if (m_renderedPending && m_view) {
        summit::desktop::frames::Shown(m_view);
        summit::desktop::frames::Acknowledge(m_view, std::exchange(m_renderedPending, nullptr));
    }
}

void WebViewWidget::setCursorFromName(const char* name)
{
    setCursor(QCursor(cursorShape(name)));
}

void WebViewWidget::setCursorFromBytes(GBytes* bytes, unsigned width, unsigned height, unsigned stride, unsigned hotspotX, unsigned hotspotY)
{
    QImage image(static_cast<const uchar*>(g_bytes_get_data(bytes, nullptr)), width, height, stride, QImage::Format_ARGB32_Premultiplied);
    setCursor(QCursor(QPixmap::fromImage(image.copy()), hotspotX, hotspotY));
}

// ---------------------------------------------------------------- input

static void sendEvent(WPEView* view, WPEEvent* event)
{
    summit::desktop::UpdateKeymapModifiers(wpe_view_get_display(view), wpe_event_get_modifiers(event));
    // chrome.idle: input is activity.
    summit::desktop::Browser::shared().extensions().noteUserActivity();
    // A click or key press: the page's next download is the user's (#436).
    if (auto type = wpe_event_get_event_type(event); type == WPE_EVENT_POINTER_DOWN || type == WPE_EVENT_KEYBOARD_KEY_DOWN)
        summit::desktop::Browser::shared().noteUserGesture(view);
    wpe_view_event(view, event);
    wpe_event_unref(event);
}

namespace {

// As GDK numbers them (PageMouse): 8 and 9 for the back and forward buttons.
unsigned mouseButton(Qt::MouseButton button)
{
    if (guint page = wpeButton(button))
        return page;
    unsigned number = 8;
    for (unsigned bit = Qt::BackButton; bit && number < 32; bit <<= 1, ++number)
        if (bit == static_cast<unsigned>(button))
            return number;
    return 0;
}

// The gesture's trail over the page, and what letting go would do (#717).
class GestureTrail final : public QWidget {
public:
    GestureTrail(const summit::desktop::PageMouse& mouse, QWidget* parent)
        : QWidget(parent)
        , m_mouse(mouse)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (!m_mouse.drawing())
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPolygonF line;
        for (const auto& [x, y] : m_mouse.points())
            line << QPointF(x, y);
        // Seen on any page: white around the highlight colour.
        painter.setPen(QPen(QColor(255, 255, 255, 200), 7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(line);
        painter.setPen(QPen(palette().color(QPalette::Highlight), 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(line);
        const QString text = QString::fromStdString(m_mouse.label());
        if (text.isEmpty())
            return;
        QRectF box(QPointF(), QSizeF(fontMetrics().size(Qt::TextSingleLine, text)) + QSizeF(28, 14));
        box.moveCenter(QPointF(width() / 2.0, height() * 0.8));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(25, 25, 25, 217));
        painter.drawRoundedRect(box, box.height() / 2, box.height() / 2);
        painter.setPen(Qt::white);
        painter.drawText(box, Qt::AlignCenter, text);
    }

private:
    const summit::desktop::PageMouse& m_mouse;
};

} // namespace

void WebViewWidget::showTrail()
{
    if (!m_mouse.drawing()) {
        if (m_trail)
            m_trail->hide();
        return;
    }
    if (!m_trail)
        m_trail = new GestureTrail(m_mouse, this);
    m_trail->setGeometry(rect());
    m_trail->show();
    m_trail->raise();
    m_trail->update();
}

void WebViewWidget::sendClick(const summit::desktop::PageMouse::Release& release, QMouseEvent* event)
{
    // A right click held back for a gesture that was none.
    m_lastPointer = QPointF(release.x, release.y);
    const QPointF position = pagePoint(m_lastPointer);
    const guint32 time = static_cast<guint32>(event->timestamp());
    const guint count = wpe_view_compute_press_count(m_view, position.x(), position.y(), 3, time);
    for (bool down : { true, false })
        sendEvent(m_view, wpe_event_pointer_button_new(down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP, m_view, wpeSource(event), time,
            wpeModifiers(event->modifiers(), down ? Qt::RightButton : Qt::NoButton), 3, position.x(), position.y(), count));
}

void WebViewWidget::sendButton(QMouseEvent* event, bool down)
{
    if (const unsigned number = m_view ? mouseButton(event->button()) : 0) {
        const bool onPage = QRectF(pageRect()).contains(event->position());
        if (down && onPage && m_mouse.pressed(m_webView, number, event->position().x(), event->position().y())) {
            showTrail();
            event->accept();
            return;
        }
        if (!down) {
            if (const auto release = m_mouse.released(number); release.taken) {
                showTrail();
                event->accept();
                if (release.click)
                    sendClick(release, event);
                else if (!release.command.empty())
                    // Not from inside this event: it may close the tab.
                    QMetaObject::invokeMethod(this, [this, id = QString::fromStdString(release.command)] { Q_EMIT commandChosen(id); }, Qt::QueuedConnection);
                return;
            }
        }
    }
    guint button = wpeButton(event->button());
    if (!button || !m_view)
        return;
    m_lastPointer = event->position();
    QPointF position = pagePoint(event->position());
    // The grey around a page in Responsive Design Mode takes presses.
    if (down && !QRectF(QPointF(0, 0), QSizeF(pageRect().size())).contains(position)) {
        event->accept();
        return;
    }
    guint32 time = static_cast<guint32>(event->timestamp());
    guint count = down ? wpe_view_compute_press_count(m_view, position.x(), position.y(), button, time)
                       : wpe_view_get_press_count(m_view, button);
    // The buttons held after this event, as WPE wants them.
    sendEvent(m_view, wpe_event_pointer_button_new(down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP, m_view, wpeSource(event),
        time, wpeModifiers(event->modifiers(), event->buttons()), button, position.x(), position.y(), count));
    event->accept();
}

// A move or the release of the drag the engine carries out in the page.
void WebViewWidget::sendDrag(QPointF page, bool up)
{
    if (!m_view)
        return;
    const auto time = static_cast<guint32>(g_get_monotonic_time() / 1000);
    summit::desktop::PageDrops::away(m_webView, page.x() < 0 && page.y() < 0);
    sendEvent(m_view, up ? wpe_event_pointer_button_new(WPE_EVENT_POINTER_UP, m_view, WPE_INPUT_SOURCE_MOUSE, time, static_cast<WPEModifiers>(0), 1,
                               page.x(), page.y(), 1)
                         : wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, m_view, WPE_INPUT_SOURCE_MOUSE, time, WPE_MODIFIER_POINTER_BUTTON1,
                               page.x(), page.y(), 0, 0));
    if (up)
        summit::desktop::PageDrops::away(m_webView, false);
}

// Lets go there, once the page has answered about that place: its dragend
// says what became of the drag. At no place (-1, -1) the drag ended elsewhere,
// or Escape ended it, and nothing is dropped.
void WebViewWidget::endDrag(QPointF page)
{
    sendDrag(page, false);
    if (m_webView)
        summit::desktop::PageDrops::settled(m_webView, [self = QPointer(this), page] {
            if (self)
                self->sendDrag(page, true);
        });
}

void WebViewWidget::dragGoesOn(std::optional<QPoint> point, bool drop)
{
    const QPointF place = point ? pagePoint(*point) : QPointF(-1, -1);
    if (drop) {
        endDrag(place);
        m_dragDropped = true;
    } else
        sendDrag(place, false);
}

// What the page drags is the desktop's drag too, for other windows and
// Summit's own tabs. Over the page the engine goes on with its own.
void WebViewWidget::dragOut()
{
    const auto what = *summit::desktop::PageDrops::dragged(m_webView);
    auto* data = new QMimeData;
    if (!what.url.empty())
        data->setUrls({ QUrl::fromEncoded(QByteArray::fromStdString(what.url)) });
    if (!what.text.empty())
        data->setText(QString::fromStdString(what.text));
    if (!what.html.empty())
        data->setHtml(QString::fromStdString(what.html));
    auto* drag = new QDrag(this);
    drag->setMimeData(data);
    const QString label = fontMetrics().elidedText(QString::fromStdString(what.label).simplified(), Qt::ElideRight, 260);
    if (!label.isEmpty()) {
        const QSize size = fontMetrics().size(Qt::TextSingleLine, label) + QSize(16, 10);
        QPixmap picture(size * devicePixelRatioF());
        picture.setDevicePixelRatio(devicePixelRatioF());
        picture.fill(Qt::transparent);
        QPainter painter(&picture);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setFont(font());
        painter.setPen(palette().color(QPalette::Mid));
        painter.setBrush(palette().color(QPalette::ToolTipBase));
        painter.drawRoundedRect(QRectF(QPointF(0.5, 0.5), QSizeF(size) - QSizeF(1, 1)), 5, 5);
        painter.setPen(palette().color(QPalette::ToolTipText));
        painter.drawText(QRect(QPoint(0, 0), size), Qt::AlignCenter, label);
        painter.end();
        drag->setPixmap(picture);
        drag->setHotSpot(QPoint(-12, -8));
    }
    m_dragDropped = false;
    QPointer<WebViewWidget> self(this);
    drag->exec((what.copy ? Qt::CopyAction : Qt::IgnoreAction) | (what.link ? Qt::LinkAction : Qt::IgnoreAction),
        what.copy ? Qt::CopyAction : Qt::LinkAction);
    if (!self)
        return;
    // It ended elsewhere: so it ends for the page.
    if (!m_dragDropped)
        endDrag(QPointF(-1, -1));
    summit::desktop::PageDrops::pressed();
}

void WebViewWidget::mousePressEvent(QMouseEvent* event)
{
    summit::desktop::PageDrops::pressed();
    if (!hasFocus())
        setFocus(Qt::MouseFocusReason);
    sendButton(event, true);
}

void WebViewWidget::mouseReleaseEvent(QMouseEvent* event)
{
    sendButton(event, false);
}

void WebViewWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    // WPE counts presses itself (wpe_view_compute_press_count).
    sendButton(event, true);
}

void WebViewWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_view)
        return;
    QPointF delta = m_pointerInside ? event->position() - m_lastPointer : QPointF();
    m_lastPointer = event->position();
    QPointF position = pagePoint(event->position());
    m_pointerInside = true;
    if (m_mouse.moved(event->position().x(), event->position().y())) {
        showTrail();
        event->accept();
        return;
    }
    if ((event->buttons() & Qt::LeftButton) && summit::desktop::PageDrops::dragged(m_webView)) {
        event->accept();
        dragOut();
        return;
    }
    sendEvent(m_view, wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, m_view, wpeSource(event), static_cast<guint32>(event->timestamp()),
        wpeModifiers(event->modifiers(), event->buttons()), position.x(), position.y(), delta.x(), delta.y()));
    event->accept();
}

void WebViewWidget::wheelEvent(QWheelEvent* event)
{
    if (!m_view)
        return;
    if (m_mouse.cancel())
        showTrail();
    QPointF position = pagePoint(event->position());
    double dx, dy;
    gboolean precise;
    // Its first and last events may bring no pixels: they are still the
    // touchpad's. The engine lets the page glide only when it sees the end.
    // A mouse's wheel turned meanwhile is still a wheel, though Qt counts it
    // to the touchpad's scroll.
    const bool phased = event->phase() != Qt::NoScrollPhase;
    const bool notches = event->pixelDelta().isNull()
        && (!phased || (event->source() == Qt::MouseEventNotSynthesized && !event->angleDelta().isNull()));
    m_scrollEnd.stop();
    if (!notches) {
        // Touchpads: pixels, in WPE's direction (as its Wayland platform gives them).
        dx = event->pixelDelta().x();
        dy = event->pixelDelta().y();
        precise = TRUE;
        // On X11 nothing says that the fingers left it: a pause does.
        m_scrollTime = static_cast<guint32>(event->timestamp());
        if (!phased)
            m_scrollEnd.start(kScrollPauseMs);
    } else {
        // Wheels: notches (120 per notch; high-resolution wheels give parts of one).
        dx = event->angleDelta().x() / 120.0;
        dy = event->angleDelta().y() / 120.0;
        precise = FALSE;
    }
    bool stop = event->phase() == Qt::ScrollEnd;
    auto* wheel = wpe_event_scroll_new(m_view, wpeSource(event), static_cast<guint32>(event->timestamp()),
        wpeModifiers(event->modifiers(), event->buttons()), dx, dy, precise, stop && !dx && !dy, position.x(), position.y());
    // With Ctrl, it zooms (#740).
    if (summit::desktop::WheelZoom(m_webView, m_view, wheel))
        wpe_event_unref(wheel);
    else
        sendEvent(m_view, wheel);
    event->accept();
}

void WebViewWidget::endScroll()
{
    if (!m_view)
        return;
    const QPointF position = pagePoint(m_lastPointer);
    sendEvent(m_view, wpe_event_scroll_new(m_view, WPE_INPUT_SOURCE_TOUCHPAD, m_scrollTime + kScrollPauseMs, static_cast<WPEModifiers>(0), 0, 0, TRUE, TRUE, position.x(), position.y()));
}

void WebViewWidget::keyPressEvent(QKeyEvent* event)
{
    if (!m_view)
        return;
    if (event->key() == Qt::Key_Escape && m_mouse.cancel()) {
        showTrail();
        event->accept();
        return;
    }
    // Escape ends a drag inside the page, with nothing dropped.
    if (event->key() == Qt::Key_Escape && summit::desktop::PageDrops::dragging(m_webView)) {
        endDrag(QPointF(-1, -1));
        summit::desktop::PageDrops::pressed();
        event->accept();
        return;
    }
    // Stop's key too (#821): the page gets it all the same, as on GNOME.
    if (event->key() == Qt::Key_Escape && !event->modifiers())
        Q_EMIT escapePressed();
    // X keysyms (Qt gives the platform's on xcb and Wayland alike) and evdev keycodes.
    guint keyval = event->nativeVirtualKey();
    guint keycode = event->nativeScanCode();
    sendEvent(m_view, wpe_event_keyboard_new(WPE_EVENT_KEYBOARD_KEY_DOWN, m_view, WPE_INPUT_SOURCE_KEYBOARD,
        static_cast<guint32>(event->timestamp()), wpeModifiers(event->modifiers()), keycode, keyval));
    event->accept();
}

void WebViewWidget::keyReleaseEvent(QKeyEvent* event)
{
    if (!m_view)
        return;
    // Qt lets a key that is held go before each repetition. A page gets one
    // keyup, at the end, and `repeat` on the keydowns between.
    if (event->isAutoRepeat()) {
        event->accept();
        return;
    }
    sendEvent(m_view, wpe_event_keyboard_new(WPE_EVENT_KEYBOARD_KEY_UP, m_view, WPE_INPUT_SOURCE_KEYBOARD,
        static_cast<guint32>(event->timestamp()), wpeModifiers(event->modifiers()), event->nativeScanCode(), event->nativeVirtualKey()));
    event->accept();
}

bool WebViewWidget::event(QEvent* event)
{
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel: {
        if (!m_view)
            return false;
        auto* touch = static_cast<QTouchEvent*>(event);
        if (event->type() == QEvent::TouchBegin && !hasFocus())
            setFocus(Qt::MouseFocusReason);
        guint32 time = static_cast<guint32>(touch->timestamp());
        for (const QEventPoint& point : touch->points()) {
            WPEEventType type;
            switch (point.state()) {
            case QEventPoint::Pressed:
                type = WPE_EVENT_TOUCH_DOWN;
                break;
            case QEventPoint::Updated:
                type = WPE_EVENT_TOUCH_MOVE;
                break;
            case QEventPoint::Released:
                type = WPE_EVENT_TOUCH_UP;
                break;
            default:
                if (event->type() != QEvent::TouchCancel)
                    continue;
                type = WPE_EVENT_TOUCH_CANCEL;
                break;
            }
            if (event->type() == QEvent::TouchCancel)
                type = WPE_EVENT_TOUCH_CANCEL;
            const QPointF position = pagePoint(point.position());
            sendEvent(m_view, wpe_event_touch_new(type, m_view, WPE_INPUT_SOURCE_TOUCHSCREEN, time, wpeModifiers(touch->modifiers()),
                point.id(), position.x(), position.y()));
        }
        event->accept();
        return true;
    }
    case QEvent::NativeGesture: {
        // Zooms the page, unless the page wants it (#921). Qt tells how much
        // the scale changed; the engine's side wants the one since the start.
        using summit::desktop::PadPhase;
        auto* gesture = static_cast<QNativeGestureEvent*>(event);
        const QPointF position = pagePoint(gesture->position());
        switch (gesture->gestureType()) {
        case Qt::BeginNativeGesture:
            m_padScale = 1;
            summit::desktop::PadPinched(m_webView, PadPhase::Begin, 1, position.x(), position.y());
            break;
        case Qt::ZoomNativeGesture:
            m_padScale += gesture->value();
            summit::desktop::PadPinched(m_webView, PadPhase::Move, m_padScale, position.x(), position.y());
            break;
        case Qt::EndNativeGesture:
            summit::desktop::PadPinched(m_webView, PadPhase::End, m_padScale, position.x(), position.y());
            break;
        default:
            return QWidget::event(event);
        }
        event->accept();
        return true;
    }
    case QEvent::ShortcutOverride: {
        // Keys the page should have before the window's shortcuts: plain
        // typing and editing keys (the window keeps Ctrl+T and the like,
        // Shift+Escape, F3, F5, F6, F7 for caret browsing, and F10 to F12).
        auto* key = static_cast<QKeyEvent*>(event);
        const int code = key->key();
        const bool function = code == Qt::Key_F3 || (code >= Qt::Key_F5 && code <= Qt::Key_F7) || (code >= Qt::Key_F10 && code <= Qt::Key_F12);
        if (!(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && !function
            && !(code == Qt::Key_Escape && (key->modifiers() & Qt::ShiftModifier))) {
            event->accept();
            return true;
        }
        break;
    }
    case QEvent::ParentChange:
    case QEvent::Show:
        bindToplevel();
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

void WebViewWidget::bindToplevel()
{
    if (m_view)
        summit::kde::bindToplevel(m_view, window());
}

void WebViewWidget::focusInEvent(QFocusEvent* event)
{
    m_menuOpen = false;
    if (m_view)
        wpe_view_focus_in(m_view);
    // Sent when a popup closes, also when another window took over meanwhile.
    if (event->reason() == Qt::PopupFocusReason) {
        QTimer::singleShot(200, this, [this] {
            if (m_view && !QApplication::activePopupWidget() && QGuiApplication::focusWindow() != window()->windowHandle())
                wpe_view_focus_out(m_view);
        });
    }
    QWidget::focusInEvent(event);
}

void WebViewWidget::focusOutEvent(QFocusEvent* event)
{
    if (m_mouse.cancel())
        showTrail();
    summit::desktop::StopPinch(m_webView);
    // A menu that opens takes the keys, not the page's focus, as on GNOME: a page
    // that hears "blur" there closes or misplaces what belongs to its field. An
    // extension's popup and the app's panels are popups too, and take the focus.
    m_menuOpen = event->reason() == Qt::PopupFocusReason && qobject_cast<QMenu*>(QApplication::activePopupWidget());
    if (m_view && !m_menuOpen)
        wpe_view_focus_out(m_view);
    QWidget::focusOutEvent(event);
}

void WebViewWidget::enterEvent(QEnterEvent* event)
{
    if (!m_view)
        return;
    m_lastPointer = event->position();
    QPointF position = pagePoint(event->position());
    m_pointerInside = true;
    sendEvent(m_view, wpe_event_pointer_move_new(WPE_EVENT_POINTER_ENTER, m_view, wpeSource(event), static_cast<guint32>(event->timestamp()),
        wpeModifiers(event->modifiers(), event->buttons()), position.x(), position.y(), 0, 0));
}

void WebViewWidget::leaveEvent(QEvent*)
{
    if (!m_view)
        return;
    m_pointerInside = false;
    if (!toolTip().isEmpty()) {
        QToolTip::hideText();
        setToolTip({});
    }
    sendEvent(m_view, wpe_event_pointer_move_new(WPE_EVENT_POINTER_LEAVE, m_view, WPE_INPUT_SOURCE_MOUSE, 0,
        wpeModifiers(QGuiApplication::keyboardModifiers()), pagePoint(m_lastPointer).x(), pagePoint(m_lastPointer).y(), 0, 0));
}

void WebViewWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    takeCanvas();
    bindToplevel();
    if (m_view) {
        const QSize size = pageRect().size();
        wpe_view_resized(m_view, size.width(), size.height());
        if (!window()->property("summitPagesOccluded").toBool())
            wpe_view_map(m_view);
    }
}

void WebViewWidget::setWindowOccluded(QWidget* window, bool occluded)
{
    if (!window || window->property("summitPagesOccluded").toBool() == occluded)
        return;
    window->setProperty("summitPagesOccluded", occluded);
    for (auto* widget : window->findChildren<WebViewWidget*>()) {
        if (!widget->m_view || !widget->isVisible() || widget->window() != window)
            continue;
        if (occluded) {
            wpe_view_unmap(widget->m_view);
            widget->keepPending();
        } else {
            wpe_view_map(widget->m_view);
            widget->updateCanvas();
        }
    }
}

void WebViewWidget::hideEvent(QHideEvent* event)
{
    summit::desktop::StopPinch(m_webView);
    if (m_view)
        wpe_view_unmap(m_view);
    // A frame whose fence is still waited for is kept once it is ready.
    keepPending();
    // Minimised: it is back at once, with the same picture.
    if (!event->spontaneous())
        dropCanvas();
    QWidget::hideEvent(event);
}

void WebViewWidget::contextMenuEvent(QContextMenuEvent* event)
{
    // The page decides (its "context-menu" signal reaches the browser).
    event->accept();
}

void WebViewWidget::inputMethodEvent(QInputMethodEvent* event)
{
    summit::kde::inputMethodEvent(m_imContext, *event);
    event->accept();
}

QVariant WebViewWidget::inputMethodQuery(Qt::InputMethodQuery query) const
{
    QVariant value = summit::kde::inputMethodQuery(m_imContext, query);
    if (query == Qt::ImEnabled)
        return value.toBool();
    // The page's coordinates; the widget's are offset in Responsive Design Mode.
    if (query == Qt::ImCursorRectangle && value.isValid())
        value = value.toRect().translated(pageRect().topLeft());
    return value.isValid() ? value : QWidget::inputMethodQuery(query);
}

} // namespace summit::kde
