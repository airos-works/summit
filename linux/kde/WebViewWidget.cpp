// Summit for KDE: a page in a Qt widget (WebViewWidget.h).
#include "WebViewWidget.h"

#include "WPEDisplayQt.h"
#include "common/Browser.h"
#include "common/FrameStats.h"
#include "common/Keymap.h"
#include "common/PageCommands.h"
#include "common/PageDrops.h"
#include "common/PageTools.h"
#include "core/DarkPages.h"

#include <QCursor>
#include <QDrag>
#include <QGuiApplication>
#include <QImage>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QTouchEvent>
#include <QWheelEvent>

#include <epoxy/egl.h>
#include <epoxy/gl.h>

#include <cmath>
#include <cstring>
#include <utility>

namespace summit::kde {

namespace {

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
    : QOpenGLWidget(parent)
    , m_webView(WEBKIT_WEB_VIEW(g_object_ref(webView)))
    , m_view(webkit_web_view_get_wpe_view(webView))
{
    setUp();
}

WebViewWidget::WebViewWidget(WPEView* view, QWidget* parent)
    : QOpenGLWidget(parent)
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
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_InputMethodEnabled);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    attachWidget(m_view, this);
    connect(this, &QOpenGLWidget::frameSwapped, this, &WebViewWidget::frameSwapped);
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
    // What the widget draws, cut to the page (Responsive Design Mode leaves
    // a margin around it); the grab paints, so a real paint follows to let
    // the engine know its frame is on screen.
    QImage image = grabFramebuffer();
    update();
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
    if (attachedWidget(m_view) == this) {
        attachWidget(m_view, nullptr);
        summit::kde::bindToplevel(m_view, nullptr);
    }
    flushPending();
    makeCurrent();
    if (m_texture)
        glDeleteTextures(1, &m_texture);
    m_blitter.destroy();
    doneCurrent();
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
    g_set_object(&m_imContext, context);
}

// ---------------------------------------------------------------- frames

void WebViewWidget::present(WPEBuffer* buffer, const WPERectangle*, unsigned)
{
    flushPending();
    if (!isVisible()) {
        summit::desktop::frames::SkipFrame(m_view, buffer);
        return;
    }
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
    if (!isVisible() || attachedWidget(m_view) != this) {
        summit::desktop::frames::SkipFrame(m_view, buffer);
        return;
    }
    m_pending = WPE_BUFFER(g_object_ref(buffer));
    summit::desktop::frames::Delivered(m_view);
    if (window()->property("summitPagesOccluded").toBool())
        keepPending();
    update();
}

// The window is out of view and does not paint: the frame counts as shown, and
// is what it shows first when it is back. Dropped, the engine would think it
// is on screen and the window show the one before, stretched if it was resized.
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

void WebViewWidget::initializeGL()
{
    initializeOpenGLFunctions();
    m_blitter.create();
}

void WebViewWidget::resizeGL(int, int) { }

void WebViewWidget::resizeEvent(QResizeEvent* event)
{
    QOpenGLWidget::resizeEvent(event);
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
    update();
}

unsigned WebViewWidget::textureForBuffer(WPEBuffer* buffer)
{
    if (m_textureBuffer == buffer && m_texture)
        return m_texture;
    if (!m_texture)
        glGenTextures(1, &m_texture);
    glBindTexture(GL_TEXTURE_2D, m_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    bool done = false;
    if (WPE_IS_BUFFER_DMA_BUF(buffer)) {
        // The engine's frame as it is (WPE caches the EGLImage in the buffer).
        GError* error = nullptr;
        if (EGLImage image = wpe_buffer_import_to_egl_image(buffer, &error)) {
            glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, image);
            done = true;
        } else {
            static bool warned;
            if (!warned)
                g_warning("Summit: Qt's EGL cannot import the engine's frames: %s", error ? error->message : "?");
            warned = true;
            g_clear_error(&error);
        }
    }
    if (!done) {
        GBytes* pixels = nullptr;
        int stride = 0;
        GLenum format = GL_RGBA;
        if (WPE_IS_BUFFER_SHM(buffer)) {
            pixels = wpe_buffer_shm_get_data(WPE_BUFFER_SHM(buffer));
            stride = wpe_buffer_shm_get_stride(WPE_BUFFER_SHM(buffer));
            format = GL_BGRA;
        } else {
            GError* error = nullptr;
            pixels = wpe_buffer_import_to_pixels(buffer, &error);
            stride = wpe_buffer_get_width(buffer) * 4;
            g_clear_error(&error);
        }
        if (pixels) {
            glPixelStorei(GL_UNPACK_ROW_LENGTH, stride / 4);
            // OpenGL ES takes BGRA pixels only into a BGRA texture: with GL_RGBA the page stayed black (#755).
            const GLint internalFormat = format == GL_BGRA && QOpenGLContext::currentContext()->isOpenGLES() ? GL_BGRA : GL_RGBA;
            glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, wpe_buffer_get_width(buffer), wpe_buffer_get_height(buffer), 0, format,
                GL_UNSIGNED_BYTE, g_bytes_get_data(pixels, nullptr));
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        }
    }
    m_textureBuffer = buffer;
    return m_texture;
}

void WebViewWidget::paintGL()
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
    // White, a dark page's colour (#739), or the neutral background around a
    // page in Responsive Design Mode.
    if (m_pageSize.isValid())
        glClearColor(0.55f, 0.55f, 0.57f, 1);
    else if (summit::desktop::PageTools::hasDarkBackground(m_webView)) {
        constexpr float shade = (summit::darkpages::kBackground & 0xff) / 255.0f;
        glClearColor(shade, shade, shade, 1);
    } else
        glClearColor(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!m_current)
        return;
    unsigned texture = textureForBuffer(m_current);
    if (!texture)
        return;
    qreal ratio = devicePixelRatioF();
    QSize viewport(std::lround(width() * ratio), std::lround(height() * ratio));
    glViewport(0, 0, viewport.width(), viewport.height());
    m_blitter.bind();
    const QRect page = pageRect();
    QRectF pageInPixels(page.x() * ratio, page.y() * ratio, page.width() * ratio, page.height() * ratio);
    // The page got taller or lower and its new frame is not here yet (#732):
    // the last one stays where it is, from the top, and is not stretched.
    if (std::abs(wpe_buffer_get_width(m_current) - pageInPixels.width()) <= 1)
        pageInPixels.setHeight(wpe_buffer_get_height(m_current));
    QMatrix4x4 target = QOpenGLTextureBlitter::targetTransform(pageInPixels, QRect(QPoint(0, 0), viewport));
    m_blitter.blit(texture, target, QOpenGLTextureBlitter::OriginTopLeft);
    m_blitter.release();
}

void WebViewWidget::frameSwapped()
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
    if (!event->pixelDelta().isNull()) {
        // Touchpads: pixels, in WPE's direction (as its Wayland platform gives them).
        dx = event->pixelDelta().x();
        dy = event->pixelDelta().y();
        precise = TRUE;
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
            sendEvent(m_view, wpe_event_touch_new(type, m_view, WPE_INPUT_SOURCE_TOUCHSCREEN, time, wpeModifiers(touch->modifiers()),
                point.id(), point.position().x(), point.position().y()));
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
    return QOpenGLWidget::event(event);
}

void WebViewWidget::bindToplevel()
{
    if (m_view)
        summit::kde::bindToplevel(m_view, window());
}

void WebViewWidget::focusInEvent(QFocusEvent* event)
{
    if (m_view)
        wpe_view_focus_in(m_view);
    QOpenGLWidget::focusInEvent(event);
}

void WebViewWidget::focusOutEvent(QFocusEvent* event)
{
    if (m_mouse.cancel())
        showTrail();
    if (m_view)
        wpe_view_focus_out(m_view);
    QOpenGLWidget::focusOutEvent(event);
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
    sendEvent(m_view, wpe_event_pointer_move_new(WPE_EVENT_POINTER_LEAVE, m_view, WPE_INPUT_SOURCE_MOUSE, 0,
        wpeModifiers(QGuiApplication::keyboardModifiers()), pagePoint(m_lastPointer).x(), pagePoint(m_lastPointer).y(), 0, 0));
}

void WebViewWidget::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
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
            widget->update();
        }
    }
}

void WebViewWidget::hideEvent(QHideEvent* event)
{
    if (m_view)
        wpe_view_unmap(m_view);
    flushPending();
    QOpenGLWidget::hideEvent(event);
}

void WebViewWidget::contextMenuEvent(QContextMenuEvent* event)
{
    // The page decides (its "context-menu" signal reaches the browser).
    event->accept();
}

void WebViewWidget::inputMethodEvent(QInputMethodEvent* event)
{
    int cursor = event->preeditString().size();
    for (const auto& attribute : event->attributes()) {
        if (attribute.type == QInputMethodEvent::Cursor)
            cursor = attribute.start;
    }
    inputMethodCommit(m_imContext, event->commitString(), event->preeditString(), cursor);
    event->accept();
}

QVariant WebViewWidget::inputMethodQuery(Qt::InputMethodQuery query) const
{
    if (query == Qt::ImEnabled)
        return m_imContext != nullptr;
    QVariant value = summit::kde::inputMethodQuery(m_imContext, query);
    // The page's coordinates; the widget's are offset in Responsive Design Mode.
    if (query == Qt::ImCursorRectangle && value.isValid())
        value = value.toRect().translated(pageRect().topLeft());
    return value.isValid() ? value : QOpenGLWidget::inputMethodQuery(query);
}

} // namespace summit::kde
