// Summit for KDE: the OpenGL surface a page is shown with (PageCanvas.h).
#include "PageCanvas.h"
#include "core/LogText.h"

#include <QEvent>
#include <QOpenGLContext>

#include <cmath>

namespace summit::kde {

PageCanvas::PageCanvas(QWidget* parent)
    : QOpenGLWidget(parent)
{
    // The page's widget has the pointer, the keyboard and the drops.
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
    setUpdateBehavior(PartialUpdate); // hasPicture()
    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if (m_painter)
            m_painter->canvasSwapped();
    });
}

PageCanvas::~PageCanvas()
{
    if (!context())
        return; // never shown
    makeCurrent();
    if (m_texture)
        glDeleteTextures(1, &m_texture);
    m_blitter.destroy();
    doneCurrent();
}

PageCanvas* PageCanvas::take(QWidget* page, Painter* painter)
{
    PageCanvas* canvas = nullptr;
    for (auto* spare : page->window()->findChildren<PageCanvas*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (!spare->m_painter) {
            canvas = spare;
            break;
        }
    }
    if (canvas)
        canvas->setParent(page);
    else
        canvas = new PageCanvas(page);
    canvas->m_painter = painter;
    canvas->setGeometry(page->rect());
    canvas->lower();
    return canvas;
}

void PageCanvas::giveBack(PageCanvas* canvas)
{
    canvas->m_painter = nullptr;
    canvas->m_hasPicture = false;
    canvas->forgetFrame();
    canvas->hide();
    auto* window = canvas->window();
    for (auto* spare : window->findChildren<PageCanvas*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (spare != canvas && !spare->m_painter) {
            canvas->deleteLater();
            return;
        }
    }
    canvas->setParent(window);
}

bool PageCanvas::windowHasOne(const QWidget* window)
{
    return window->findChild<PageCanvas*>() != nullptr;
}

void PageCanvas::initializeGL()
{
    initializeOpenGLFunctions();
    m_blitter.create();
    m_hasPicture = false;
}

bool PageCanvas::event(QEvent* event)
{
    // Qt may give it a new, empty picture then.
    switch (event->type()) {
    case QEvent::Show:
    case QEvent::ParentChange:
    case QEvent::WindowChangeInternal:
    case QEvent::ScreenChangeInternal:
        m_hasPicture = false;
        break;
    default:
        break;
    }
    return QOpenGLWidget::event(event);
}

void PageCanvas::resizeGL(int, int)
{
    m_hasPicture = false; // a new, empty one
}

void PageCanvas::paintGL()
{
    if (m_painter)
        m_painter->paintCanvas(*this);
}

void PageCanvas::clear(float red, float green, float blue)
{
    glClearColor(red, green, blue, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}

void PageCanvas::draw(WPEBuffer* buffer, QRectF target)
{
    const unsigned texture = textureFor(buffer);
    if (!texture)
        return;
    const qreal ratio = devicePixelRatioF();
    const QSize viewport(std::lround(width() * ratio), std::lround(height() * ratio));
    glViewport(0, 0, viewport.width(), viewport.height());
    // The first frame of a page's new web process can be empty, all
    // transparent: drawn as it is, it was black for a moment.
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_blitter.bind();
    m_blitter.blit(texture, QOpenGLTextureBlitter::targetTransform(target, QRect(QPoint(0, 0), viewport)), QOpenGLTextureBlitter::OriginTopLeft);
    m_blitter.release();
    glDisable(GL_BLEND);
    m_hasPicture = true;
}

void PageCanvas::forgetFrame()
{
    // Its texture goes with it: it would keep the frame's memory.
    m_textureBuffer = nullptr;
    if (!m_texture)
        return;
    makeCurrent();
    glDeleteTextures(1, &m_texture);
    m_texture = 0;
    doneCurrent();
}

unsigned PageCanvas::textureFor(WPEBuffer* buffer)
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
                g_warning("Summit: Qt's EGL cannot import the engine's frames: %s", error ? log::Plain(error->message) : "?");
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
            done = true;
        }
    }
    if (!done) {
        // Nothing to draw: an empty texture is black, over the frame before.
        m_textureBuffer = nullptr;
        return 0;
    }
    m_textureBuffer = buffer;
    return m_texture;
}

} // namespace summit::kde
