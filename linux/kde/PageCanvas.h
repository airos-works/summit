// Summit for KDE: the OpenGL surface a page is shown with.
//
// A QOpenGLWidget has an OpenGL context and a picture of its own size, with a
// depth buffer as large, for as long as it lives. A page needs that only while
// it is on screen: WebViewWidget takes a canvas as it is shown and gives it
// back as it is hidden, and a window keeps one that nobody uses, for the next
// tab. So the memory follows the pages on screen, not the tabs that are open.
#pragma once

// libepoxy before Qt's OpenGL headers, which would include GL/gl.h.
#include <epoxy/egl.h>
#include <epoxy/gl.h>

#include <QOpenGLFunctions>
#include <QOpenGLTextureBlitter>
#include <QOpenGLWidget>

#include <wpe/wpe-platform.h>

namespace summit::kde {

class PageCanvas final : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT
public:
    // Who draws on it and hears that it is on screen.
    class Painter {
    public:
        virtual void paintCanvas(PageCanvas&) = 0;
        virtual void canvasSwapped() = 0;

    protected:
        ~Painter() = default;
    };

    // The page's canvas, filling page and below its other children: the spare
    // one of its window, or a new one. Not shown yet.
    static PageCanvas* take(QWidget* page, Painter*);
    // Back to its window, which keeps one; another one goes.
    static void giveBack(PageCanvas*);
    // Whether a window has one. Qt decides as it makes a window how it is put
    // together, and would make it again for the first canvas that comes later.
    static bool windowHasOne(const QWidget* window);

    ~PageCanvas() override;

    // In paintCanvas(): whether it still shows what its page drew last. A frame
    // drawn over that keeps it where the frame is transparent.
    bool hasPicture() const { return m_hasPicture; }
    // One colour, then the frame at target (pixels), over what is there.
    void clear(float red, float green, float blue);
    void draw(WPEBuffer*, QRectF target);
    // The frame drawn last is not needed any more.
    void forgetFrame();

protected:
    bool event(QEvent*) override;
    void initializeGL() override;
    void resizeGL(int width, int height) override;
    void paintGL() override;

private:
    explicit PageCanvas(QWidget* parent);
    unsigned textureFor(WPEBuffer*);

    Painter* m_painter = nullptr; // null: the window's spare one
    QOpenGLTextureBlitter m_blitter;
    unsigned m_texture = 0;
    WPEBuffer* m_textureBuffer = nullptr;
    bool m_hasPicture = false;
};

} // namespace summit::kde
