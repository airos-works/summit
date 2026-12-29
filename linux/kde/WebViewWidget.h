// Summit for KDE: the engine (WPE WebKit) inside Qt 6 widgets.
//
// The engine draws each page in its web process into DMA-BUF (or, without a
// GPU, shared memory) buffers through the WPE Platform API. WPEDisplayQt is
// the Qt platform for it; WebViewWidget shows a page's buffers (imported into
// Qt's EGL context without a copy) and turns Qt's input, focus, size, scale
// and window state into WPE's. Qt runs on EGL for this: main.cpp asks xcb for
// its EGL integration, and Wayland always is EGL.
#pragma once

#include "PageCanvas.h"

#include <QPointF>
#include <QRect>
#include <QSize>
#include <QTimer>
#include <QWidget>

#include <wpe/webkit.h>
#include <wpe/wpe-platform.h>

#include <optional>

#include "common/FrameFence.h"
#include "common/FrameStats.h"
#include "common/PageMouse.h"

namespace summit::kde {

// The WPE display for Qt, made the engine's primary display on first use
// (after QApplication: it needs Qt's EGL display). Web views must be created
// with it ("display" property).
WPEDisplay* wpeDisplayQt();

class WebViewWidget final : public QWidget, private PageCanvas::Painter {
    Q_OBJECT
public:
    // The widget showing web_view, which must have been made on wpeDisplayQt().
    explicit WebViewWidget(WebKitWebView*, QWidget* parent = nullptr);
    // A widget for a view no web view has (the Web Inspector's), whose window
    // takes the view's title; it keeps a reference to the view.
    explicit WebViewWidget(WPEView*, QWidget* parent = nullptr);
    ~WebViewWidget() override;

    WebKitWebView* webView() const { return m_webView; }
    WPEView* wpeView() const { return m_view; }
    // page_frame (MCP): the frame on screen, cut to the page, BGRA premultiplied.
    bool grabFrame(summit::desktop::frames::Picture&);
    // Where the pointer was last over the widget (for the page's menus).
    QPointF lastPointer() const { return m_lastPointer; }

    // A point of the widget as the page's.
    QPointF pagePosition(QPoint point) const { return pagePoint(point); }
    // What this page drags is over it (#756): the engine goes on with its
    // own drag. Nullopt: elsewhere.
    void dragGoesOn(std::optional<QPoint> point, bool drop);

    // From the platform: a frame to show (WPEView::render_buffer).
    void present(WPEBuffer*, const WPERectangle* damage, unsigned damageCount);
    void setCursorFromName(const char*);
    void setCursorFromBytes(GBytes*, unsigned width, unsigned height, unsigned stride, unsigned hotspotX, unsigned hotspotY);
    // The page's input method context (made on focus of an editable element).
    void setInputMethodContext(WPEInputMethodContext*);
    // Responsive Design Mode (#155): the page at that size (CSS pixels; an
    // invalid size: the widget's), at most the widget's, centred over grey.
    void setPageSize(QSize);
    // Covered windows (#619): every page widget in window stops drawing (its
    // engine view is unmapped, so the page is not shown; the widget keeps its
    // last frame) and maps again when this says false. Widgets shown in the
    // window meanwhile follow it.
    static void setWindowOccluded(QWidget* window, bool occluded);

Q_SIGNALS:
    // What a gesture or an extra mouse button runs (#717, core/Commands).
    void commandChosen(const QString& id);
    // Escape without other keys, before the page gets it (#821).
    void escapePressed();

protected:
    bool event(QEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void keyReleaseEvent(QKeyEvent*) override;
    void focusInEvent(QFocusEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void showEvent(QShowEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void hideEvent(QHideEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void inputMethodEvent(QInputMethodEvent*) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery) const override;
    bool focusNextPrevChild(bool) override { return false; }

private:
    void queueFrame(WPEBuffer*);
    void flushPending();
    void keepPending();
    void paintCanvas(PageCanvas&) override;
    void canvasSwapped() override;
    void takeCanvas();
    void dropCanvas();
    void updateCanvas();
    void flushRendered();
    void sendButton(QMouseEvent*, bool down);
    void sendClick(const summit::desktop::PageMouse::Release&, QMouseEvent*);
    void showTrail();
    void endScroll();
    void dragOut();
    void sendDrag(QPointF page, bool up);
    void endDrag(QPointF page);
    void bindToplevel();
    // The page's size and place in the widget now; a point of the widget as
    // the page's.
    QRect pageRect() const;
    QPointF pagePoint(QPointF point) const { return point - QPointF(pageRect().topLeft()); }
    void resizePage();

    WebKitWebView* m_webView = nullptr; // null for a widget made from a view
    bool m_holdsView = false; // a reference to m_view (no web view keeps it)
    void setUp();
    WPEView* m_view = nullptr;
    PageCanvas* m_canvas = nullptr; // while it is shown
    summit::desktop::frames::FrameFence m_fence {};
    // The frame shown, the one to show next, and the one shown before
    // (released once the next is on screen).
    WPEBuffer* m_current = nullptr;
    WPEBuffer* m_pending = nullptr;
    WPEBuffer* m_renderedPending = nullptr;
    WPEBuffer* m_previous = nullptr;
    QPointF m_lastPointer; // the widget's coordinates
    // Ends the scroll of a touchpad that does not say when the fingers leave it.
    QTimer m_scrollEnd;
    guint32 m_scrollTime = 0; // its last event's
    summit::desktop::PageMouse m_mouse; // gestures and extra buttons (#717)
    QWidget* m_trail = nullptr;
    bool m_pointerInside = false;
    bool m_menuOpen = false; // a menu took the keys: the page kept its focus
    double m_padScale = 1; // of the pinch on a touchpad (#921)
    bool m_dragDropped = false; // its own drag ended here
    QSize m_pageSize;
    WPEInputMethodContext* m_imContext = nullptr;
};

} // namespace summit::kde
