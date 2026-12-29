// Summit for KDE: the WPE Platform for Qt 6 (see WebViewWidget.h): the
// display, its screens, clipboard and input methods, and each view's toplevel
// (the Qt window its widget is in).
#include "WPEDisplayQt.h"

#include "PageAccessible.h"
#include "WebViewWidget.h"
#include "common/Browser.h"
#include "common/CaretPlace.h"
#include "common/FrameStats.h"
#include "core/LogText.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QMimeData>
#include <QOpenGLContext>
#include <QPointer>
#include <QScreen>
#include <QWidget>
#include <QWindow>

#include <epoxy/egl.h>
#include <gio/gio.h>

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

#ifndef EGL_DRM_RENDER_NODE_FILE_EXT
#define EGL_DRM_RENDER_NODE_FILE_EXT 0x3377
#endif

G_BEGIN_DECLS

// The engine's: the desktop's primary selection, as a clipboard (#804).
void webkit_summit_set_primary_selection(WPEClipboard*);

#define SUMMIT_TYPE_WPE_DISPLAY_QT (summit_wpe_display_qt_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEDisplayQt, summit_wpe_display_qt, SUMMIT, WPE_DISPLAY_QT, WPEDisplay)
#define SUMMIT_TYPE_WPE_VIEW_QT (summit_wpe_view_qt_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEViewQt, summit_wpe_view_qt, SUMMIT, WPE_VIEW_QT, WPEView)
#define SUMMIT_TYPE_WPE_TOPLEVEL_QT (summit_wpe_toplevel_qt_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEToplevelQt, summit_wpe_toplevel_qt, SUMMIT, WPE_TOPLEVEL_QT, WPEToplevel)
#define SUMMIT_TYPE_WPE_SCREEN_QT (summit_wpe_screen_qt_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEScreenQt, summit_wpe_screen_qt, SUMMIT, WPE_SCREEN_QT, WPEScreen)
#define SUMMIT_TYPE_WPE_CLIPBOARD_QT (summit_wpe_clipboard_qt_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEClipboardQt, summit_wpe_clipboard_qt, SUMMIT, WPE_CLIPBOARD_QT, WPEClipboard)
#define SUMMIT_TYPE_WPE_IM_CONTEXT_QT (summit_wpe_im_context_qt_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEIMContextQt, summit_wpe_im_context_qt, SUMMIT, WPE_IM_CONTEXT_QT, WPEInputMethodContext)

#define SUMMIT_TYPE_WPE_VIEW_ACCESSIBLE_QT (summit_wpe_view_accessible_qt_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEViewAccessibleQt, summit_wpe_view_accessible_qt, SUMMIT, WPE_VIEW_ACCESSIBLE_QT, GObject)

G_END_DECLS

namespace {

// Follows a widget's window for its toplevel.
class ToplevelWatcher final : public QObject {
public:
    explicit ToplevelWatcher(SummitWPEToplevelQt* toplevel) : m_toplevel(toplevel) { }
    void bind(QWidget* window);
    QWidget* window() const { return m_window; }
    // The page's title (wpe_toplevel_set_title), the window's own only for a
    // view in a window of its own (the Web Inspector's).
    void setTitle(const char* title)
    {
        m_title = QString::fromUtf8(title ? title : "");
        if (m_titlesWindow && m_window)
            m_window->setWindowTitle(m_title);
    }
    void setTitlesWindow() { m_titlesWindow = true; }

protected:
    bool eventFilter(QObject*, QEvent*) override;

private:
    void stateChanged();
    void scaleChanged();
    SummitWPEToplevelQt* m_toplevel;
    // The WPE view can be attached again after its old window is gone.
    QPointer<QWidget> m_window;
    QMetaObject::Connection m_screenConnection;
    QString m_title;
    bool m_titlesWindow = false;
};

} // namespace

struct _SummitWPEDisplayQt {
    WPEDisplay parent;
    EGLDisplay eglDisplay;
    WPEDRMDevice* drmDevice;
    WPEBufferFormats* formats;
    std::vector<SummitWPEScreenQt*>* screens;
};

struct _SummitWPEViewQt {
    WPEView parent;
    summit::kde::WebViewWidget* widget;
    // The page's accessibility tree (PageAccessible.h): "bus name:path".
    char* pageRoot;
    SummitWPEViewAccessibleQt* accessible;
    // The input method context the engine made with the view, before it had a
    // widget, and keeps with it through every later one (weak).
    WPEInputMethodContext* imContext;
};

struct _SummitWPEViewAccessibleQt {
    GObject parent;
    SummitWPEViewQt* view; // cleared when the view goes
};

struct _SummitWPEToplevelQt {
    WPEToplevel parent;
    ToplevelWatcher* watcher;
};

struct _SummitWPEScreenQt {
    WPEScreen parent;
    QScreen* screen;
};

struct _SummitWPEClipboardQt {
    WPEClipboard parent;
    bool settingLocal;
    QClipboard::Mode mode;
};

struct _SummitWPEIMContextQt {
    WPEInputMethodContext parent;
    bool focused; // a text field of the page has the focus, and the page too
    char* preedit;
    int cursor;
    std::vector<std::pair<int, int>>* underlines; // of preedit: start and end
    bool dropping; // what Qt's input method says now is not for the engine
    QRect* cursorArea; // as the engine says it (CaretPlace.h)
    int caretOffsetX, caretOffsetY;
    char* surrounding;
    int surroundingCursor;
    int surroundingAnchor;
};

G_DEFINE_FINAL_TYPE(SummitWPEDisplayQt, summit_wpe_display_qt, WPE_TYPE_DISPLAY)
G_DEFINE_FINAL_TYPE(SummitWPEViewQt, summit_wpe_view_qt, WPE_TYPE_VIEW)
static void viewAccessibleQtInterfaceInit(WPEViewAccessibleInterface*);
G_DEFINE_FINAL_TYPE_WITH_CODE(SummitWPEViewAccessibleQt, summit_wpe_view_accessible_qt, G_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE(WPE_TYPE_VIEW_ACCESSIBLE, viewAccessibleQtInterfaceInit))
G_DEFINE_FINAL_TYPE(SummitWPEToplevelQt, summit_wpe_toplevel_qt, WPE_TYPE_TOPLEVEL)
G_DEFINE_FINAL_TYPE(SummitWPEScreenQt, summit_wpe_screen_qt, WPE_TYPE_SCREEN)
G_DEFINE_FINAL_TYPE(SummitWPEClipboardQt, summit_wpe_clipboard_qt, WPE_TYPE_CLIPBOARD)
G_DEFINE_FINAL_TYPE(SummitWPEIMContextQt, summit_wpe_im_context_qt, WPE_TYPE_INPUT_METHOD_CONTEXT)

// ---------------------------------------------------------------- screens

static void screenQtUpdate(SummitWPEScreenQt* screen)
{
    if (!screen->screen)
        return;
    auto* wpeScreen = WPE_SCREEN(screen);
    QRect geometry = screen->screen->geometry();
    QSizeF physical = screen->screen->physicalSize();
    wpe_screen_set_position(wpeScreen, geometry.x(), geometry.y());
    wpe_screen_set_size(wpeScreen, geometry.width(), geometry.height());
    wpe_screen_set_physical_size(wpeScreen, physical.width(), physical.height());
    wpe_screen_set_scale(wpeScreen, screen->screen->devicePixelRatio());
    wpe_screen_set_refresh_rate(wpeScreen, static_cast<int>(screen->screen->refreshRate() * 1000));
}

static void summit_wpe_screen_qt_class_init(SummitWPEScreenQtClass* klass)
{
    WPE_SCREEN_CLASS(klass)->invalidate = [](WPEScreen* screen) {
        SUMMIT_WPE_SCREEN_QT(screen)->screen = nullptr;
        WPE_SCREEN_CLASS(summit_wpe_screen_qt_parent_class)->invalidate(screen);
    };
}

static void summit_wpe_screen_qt_init(SummitWPEScreenQt*) { }

static guint32 sNextScreenId = 1;

static void displayQtAddScreen(SummitWPEDisplayQt* display, QScreen* qscreen)
{
    auto* screen = SUMMIT_WPE_SCREEN_QT(g_object_new(SUMMIT_TYPE_WPE_SCREEN_QT, "id", sNextScreenId++, nullptr));
    screen->screen = qscreen;
    screenQtUpdate(screen);
    auto update = [screen] { screenQtUpdate(screen); };
    QObject::connect(qscreen, &QScreen::geometryChanged, qscreen, update);
    QObject::connect(qscreen, &QScreen::physicalDotsPerInchChanged, qscreen, update);
    QObject::connect(qscreen, &QScreen::refreshRateChanged, qscreen, update);
    display->screens->push_back(screen);
    wpe_display_screen_added(WPE_DISPLAY(display), WPE_SCREEN(screen));
}

static SummitWPEScreenQt* displayQtScreenFor(SummitWPEDisplayQt* display, QScreen* qscreen)
{
    for (auto* screen : *display->screens) {
        if (screen->screen == qscreen)
            return screen;
    }
    return nullptr;
}

// ---------------------------------------------------------------- display

static WPEDRMDevice* drmDeviceForEGLDisplay(EGLDisplay eglDisplay)
{
    if (eglDisplay == EGL_NO_DISPLAY || !epoxy_has_egl_extension(eglDisplay, "EGL_EXT_device_query"))
        return nullptr;
    EGLAttrib device = 0;
    if (!eglQueryDisplayAttribEXT(eglDisplay, EGL_DEVICE_EXT, &device) || !device)
        return nullptr;
    auto eglDevice = reinterpret_cast<EGLDeviceEXT>(device);
    const char* extensions = eglQueryDeviceStringEXT(eglDevice, EGL_EXTENSIONS);
    if (!extensions || !epoxy_extension_in_string(extensions, "EGL_EXT_device_drm"))
        return nullptr;
    const char* primary = eglQueryDeviceStringEXT(eglDevice, EGL_DRM_DEVICE_FILE_EXT);
    const char* render = epoxy_extension_in_string(extensions, "EGL_EXT_device_drm_render_node")
        ? eglQueryDeviceStringEXT(eglDevice, EGL_DRM_RENDER_NODE_FILE_EXT) : nullptr;
    if (!primary && !render)
        return nullptr;
    return wpe_drm_device_new(primary, render);
}

static gboolean displayQtConnect(WPEDisplay* wpeDisplay, GError** error)
{
    auto* display = SUMMIT_WPE_DISPLAY_QT(wpeDisplay);
    if (!qGuiApp) {
        g_set_error_literal(error, WPE_DISPLAY_ERROR, WPE_DISPLAY_ERROR_CONNECTION_FAILED, "Qt has no application");
        return FALSE;
    }
    // Qt's EGL display (the shared context's), so frames import into its contexts.
    const char* software = g_getenv("SUMMIT_SOFTWARE_RENDERING");
    if (!software || strcmp(software, "1")) {
        if (auto* context = QOpenGLContext::globalShareContext()) {
            if (auto* egl = context->nativeInterface<QNativeInterface::QEGLContext>())
                display->eglDisplay = egl->display();
        }
        display->drmDevice = drmDeviceForEGLDisplay(display->eglDisplay);
    }
    if (!display->drmDevice)
        g_message("Summit: no DRM device behind Qt's EGL display; pages are drawn without the GPU");

    display->screens = new std::vector<SummitWPEScreenQt*>;
    for (auto* screen : QGuiApplication::screens())
        displayQtAddScreen(display, screen);
    QObject::connect(qGuiApp, &QGuiApplication::screenAdded, qGuiApp, [display](QScreen* screen) { displayQtAddScreen(display, screen); });
    QObject::connect(qGuiApp, &QGuiApplication::screenRemoved, qGuiApp, [display](QScreen* qscreen) {
        auto* screen = displayQtScreenFor(display, qscreen);
        if (!screen)
            return;
        std::erase(*display->screens, screen);
        wpe_display_screen_removed(WPE_DISPLAY(display), WPE_SCREEN(screen));
        g_object_unref(screen);
    });
    return TRUE;
}

static WPEView* displayQtCreateView(WPEDisplay* wpeDisplay)
{
    auto* view = WPE_VIEW(g_object_new(SUMMIT_TYPE_WPE_VIEW_QT, "display", wpeDisplay, nullptr));
    auto* toplevel = WPE_TOPLEVEL(g_object_new(SUMMIT_TYPE_WPE_TOPLEVEL_QT, "display", wpeDisplay, "max-views", 1, nullptr));
    wpe_view_set_toplevel(view, toplevel);
    g_object_unref(toplevel);
    return view;
}

static gpointer displayQtGetEGLDisplay(WPEDisplay* wpeDisplay, GError** error)
{
    auto* display = SUMMIT_WPE_DISPLAY_QT(wpeDisplay);
    if (display->eglDisplay == EGL_NO_DISPLAY) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "Qt draws without EGL");
        return nullptr;
    }
    return display->eglDisplay;
}

static WPEDRMDevice* displayQtGetDRMDevice(WPEDisplay* wpeDisplay)
{
    return SUMMIT_WPE_DISPLAY_QT(wpeDisplay)->drmDevice;
}

// The formats Qt's EGL display imports (without the external-only ones,
// which a GL_TEXTURE_2D cannot sample).
static WPEBufferFormats* displayQtGetPreferredBufferFormats(WPEDisplay* wpeDisplay)
{
    auto* display = SUMMIT_WPE_DISPLAY_QT(wpeDisplay);
    if (!display->drmDevice || display->eglDisplay == EGL_NO_DISPLAY)
        return nullptr;
    if (display->formats)
        return WPE_BUFFER_FORMATS(g_object_ref(display->formats));
    if (!epoxy_has_egl_extension(display->eglDisplay, "EGL_EXT_image_dma_buf_import_modifiers"))
        return nullptr;
    // Looked up directly: epoxy picks an extension function's provider from
    // the current context, and with none current yet (a restored session
    // makes its pages before Qt has drawn) it aborted Summit.
    using QueryFormats = EGLBoolean (*)(EGLDisplay, EGLint, EGLint*, EGLint*);
    using QueryModifiers = EGLBoolean (*)(EGLDisplay, EGLint, EGLint, EGLuint64KHR*, EGLBoolean*, EGLint*);
    auto queryFormats = reinterpret_cast<QueryFormats>(eglGetProcAddress("eglQueryDmaBufFormatsEXT"));
    auto queryModifiers = reinterpret_cast<QueryModifiers>(eglGetProcAddress("eglQueryDmaBufModifiersEXT"));
    if (!queryFormats || !queryModifiers)
        return nullptr;
    EGLint count = 0;
    if (!queryFormats(display->eglDisplay, 0, nullptr, &count) || count <= 0)
        return nullptr;
    std::vector<EGLint> formats(count);
    queryFormats(display->eglDisplay, count, formats.data(), &count);
    auto* builder = wpe_buffer_formats_builder_new(display->drmDevice);
    wpe_buffer_formats_builder_append_group(builder, display->drmDevice, WPE_BUFFER_FORMAT_USAGE_RENDERING);
    for (EGLint format : formats) {
        EGLint modifierCount = 0;
        queryModifiers(display->eglDisplay, format, 0, nullptr, nullptr, &modifierCount);
        if (modifierCount <= 0) {
            wpe_buffer_formats_builder_append_format(builder, format, 0x00ffffffffffffffULL); // DRM_FORMAT_MOD_INVALID
            continue;
        }
        std::vector<EGLuint64KHR> modifiers(modifierCount);
        std::vector<EGLBoolean> externalOnly(modifierCount);
        queryModifiers(display->eglDisplay, format, modifierCount, modifiers.data(), externalOnly.data(), &modifierCount);
        for (EGLint i = 0; i < modifierCount; ++i) {
            if (!externalOnly[i])
                wpe_buffer_formats_builder_append_format(builder, format, modifiers[i]);
        }
    }
    display->formats = wpe_buffer_formats_builder_end(builder);
    return WPE_BUFFER_FORMATS(g_object_ref(display->formats));
}

static guint displayQtGetNScreens(WPEDisplay* wpeDisplay)
{
    auto* display = SUMMIT_WPE_DISPLAY_QT(wpeDisplay);
    return display->screens ? display->screens->size() : 0;
}

static WPEScreen* displayQtGetScreen(WPEDisplay* wpeDisplay, guint index)
{
    auto* display = SUMMIT_WPE_DISPLAY_QT(wpeDisplay);
    if (!display->screens || index >= display->screens->size())
        return nullptr;
    return WPE_SCREEN((*display->screens)[index]);
}

static WPEClipboard* displayQtGetClipboard(WPEDisplay*);
static WPEClipboard* clipboardQtNew(WPEDisplay*, QClipboard::Mode);
static WPEInputMethodContext* displayQtCreateInputMethodContext(WPEDisplay*, WPEView*);

static void summit_wpe_display_qt_class_init(SummitWPEDisplayQtClass* klass)
{
    auto* displayClass = WPE_DISPLAY_CLASS(klass);
    displayClass->connect = displayQtConnect;
    displayClass->create_view = displayQtCreateView;
    displayClass->get_egl_display = displayQtGetEGLDisplay;
    displayClass->get_drm_device = displayQtGetDRMDevice;
    displayClass->get_preferred_buffer_formats = displayQtGetPreferredBufferFormats;
    displayClass->get_n_screens = displayQtGetNScreens;
    displayClass->get_screen = displayQtGetScreen;
    displayClass->get_clipboard = displayQtGetClipboard;
    displayClass->create_input_method_context = displayQtCreateInputMethodContext;
}

static void summit_wpe_display_qt_init(SummitWPEDisplayQt* display)
{
    display->eglDisplay = EGL_NO_DISPLAY;
}

static void imContextQtAskCaret(WPEInputMethodContext*);

static void imContextQtAskCaret(WPEInputMethodContext*);

namespace summit::kde {

WPEDisplay* wpeDisplayQt()
{
    static WPEDisplay* display;
    if (!display) {
        display = WPE_DISPLAY(g_object_new(SUMMIT_TYPE_WPE_DISPLAY_QT, nullptr));
        GError* error = nullptr;
        if (!wpe_display_connect(display, &error)) {
            g_warning("Summit: cannot connect the engine to Qt: %s", log::Plain(error->message));
            g_error_free(error);
        }
        wpe_display_set_primary(display);
        // What the middle button pastes, and selected text of pages (#804).
        // Without one of the desktop's it stays inside Summit.
        if (QGuiApplication::clipboard()->supportsSelection()) {
            WPEClipboard* selection = clipboardQtNew(display, QClipboard::Selection);
            webkit_summit_set_primary_selection(selection);
            g_object_unref(selection);
        }
    }
    return display;
}

void attachWidget(WPEView* view, WebViewWidget* widget)
{
    if (!SUMMIT_IS_WPE_VIEW_QT(view))
        return;
    auto* qt = SUMMIT_WPE_VIEW_QT(view);
    if (qt->pageRoot && qt->widget && qt->widget != widget)
        setPageAccessible(qt->widget, {});
    if (qt->widget && qt->widget != widget)
        qt->widget->setInputMethodContext(nullptr);
    qt->widget = widget;
    if (widget)
        widget->setInputMethodContext(qt->imContext);
    if (qt->pageRoot && widget)
        setPageAccessible(widget, QString::fromUtf8(qt->pageRoot));
}

WebViewWidget* attachedWidget(WPEView* view)
{
    return view && SUMMIT_IS_WPE_VIEW_QT(view) ? SUMMIT_WPE_VIEW_QT(view)->widget : nullptr;
}

void toplevelTitlesWindow(WPEView* view)
{
    auto* toplevel = wpe_view_get_toplevel(view);
    if (toplevel && SUMMIT_IS_WPE_TOPLEVEL_QT(toplevel))
        SUMMIT_WPE_TOPLEVEL_QT(toplevel)->watcher->setTitlesWindow();
}

void bindToplevel(WPEView* view, QWidget* window)
{
    auto* toplevel = wpe_view_get_toplevel(view);
    if (toplevel && SUMMIT_IS_WPE_TOPLEVEL_QT(toplevel))
        SUMMIT_WPE_TOPLEVEL_QT(toplevel)->watcher->bind(window);
}

// A password: the input method gets no text around the caret.
static bool inputMethodSecret(WPEInputMethodContext* context)
{
    const auto purpose = wpe_input_method_context_get_input_purpose(context);
    return purpose == WPE_INPUT_PURPOSE_PASSWORD || purpose == WPE_INPUT_PURPOSE_PIN
        || (wpe_input_method_context_get_input_hints(context) & WPE_INPUT_HINT_PRIVATE);
}

static Qt::InputMethodHints inputMethodHints(WPEInputMethodContext* context)
{
    Qt::InputMethodHints hints;
    switch (wpe_input_method_context_get_input_purpose(context)) {
    case WPE_INPUT_PURPOSE_DIGITS:
        hints |= Qt::ImhDigitsOnly;
        break;
    case WPE_INPUT_PURPOSE_NUMBER:
        hints |= Qt::ImhPreferNumbers;
        break;
    case WPE_INPUT_PURPOSE_PHONE:
        hints |= Qt::ImhDialableCharactersOnly;
        break;
    case WPE_INPUT_PURPOSE_URL:
    case WPE_INPUT_PURPOSE_EMAIL:
        hints |= Qt::ImhNoAutoUppercase;
        break;
    case WPE_INPUT_PURPOSE_PASSWORD:
    case WPE_INPUT_PURPOSE_PIN:
        hints |= Qt::ImhHiddenText | Qt::ImhNoAutoUppercase;
        break;
    default:
        break;
    }
    bool learn = !inputMethodSecret(context);
    // The input method is not to learn from what is typed in a private or Tor window.
    auto* widget = attachedWidget(wpe_input_method_context_get_view(context));
    if (auto* webView = widget ? widget->webView() : nullptr) {
        if (auto* session = webkit_web_view_get_network_session(webView); session && webkit_network_session_is_ephemeral(session))
            learn = false;
    }
    if (!learn)
        hints |= Qt::ImhSensitiveData | Qt::ImhNoPredictiveText;
    return hints;
}

void inputMethodEvent(WPEInputMethodContext* context, const QInputMethodEvent& event)
{
    if (!context || !SUMMIT_IS_WPE_IM_CONTEXT_QT(context))
        return;
    auto* qt = SUMMIT_WPE_IM_CONTEXT_QT(context);
    if (qt->dropping)
        return;
    g_object_ref(context);
    if (event.replacementLength() > 0)
        g_signal_emit_by_name(context, "delete-surrounding", event.replacementStart(), static_cast<guint>(event.replacementLength()));
    const bool hadPreedit = qt->preedit && *qt->preedit;
    const QString preedit = event.preeditString();
    if (!event.commitString().isEmpty()) {
        const QByteArray text = event.commitString().toUtf8();
        g_signal_emit_by_name(context, "committed", text.constData());
    }
    g_free(qt->preedit);
    qt->preedit = g_strdup(preedit.toUtf8().constData());
    qt->cursor = preedit.size();
    qt->underlines->clear();
    for (const auto& attribute : event.attributes()) {
        if (attribute.type == QInputMethodEvent::Cursor)
            qt->cursor = std::clamp<int>(attribute.start, 0, preedit.size());
        else if (attribute.type == QInputMethodEvent::TextFormat && attribute.length > 0) {
            const int start = std::clamp<int>(attribute.start, 0, preedit.size());
            const int end = std::clamp<int>(attribute.start + attribute.length, start, preedit.size());
            if (end > start)
                qt->underlines->emplace_back(start, end);
        }
    }
    if (!hadPreedit && !preedit.isEmpty()) {
        imContextQtAskCaret(context);
        g_signal_emit_by_name(context, "preedit-started");
    }
    if (hadPreedit || !preedit.isEmpty())
        g_signal_emit_by_name(context, "preedit-changed");
    if (hadPreedit && preedit.isEmpty())
        g_signal_emit_by_name(context, "preedit-finished");
    g_object_unref(context);
}

QVariant inputMethodQuery(WPEInputMethodContext* context, Qt::InputMethodQuery query)
{
    if (!context || !SUMMIT_IS_WPE_IM_CONTEXT_QT(context))
        return {};
    auto* qt = SUMMIT_WPE_IM_CONTEXT_QT(context);
    const auto before = [qt](int bytes) { return QString::fromUtf8(qt->surrounding ? qt->surrounding : "", qt->surrounding ? bytes : 0); };
    switch (query) {
    case Qt::ImEnabled:
        // Outside a text field the keys are the page's alone.
        return qt->focused;
    case Qt::ImHints:
        return static_cast<int>(inputMethodHints(context));
    case Qt::ImCursorRectangle:
        if (!qt->cursorArea)
            return {};
        else {
            // Never outside the page.
            auto* view = wpe_input_method_context_get_view(context);
            QRect area = *qt->cursorArea;
            area.moveTo(std::clamp(area.x() + qt->caretOffsetX, 0, std::max(wpe_view_get_width(view) - area.width(), 0)),
                std::clamp(area.y() + qt->caretOffsetY, 0, std::max(wpe_view_get_height(view) - area.height(), 0)));
            return area;
        }
    case Qt::ImSurroundingText:
        return QString::fromUtf8(qt->surrounding ? qt->surrounding : "");
    case Qt::ImCursorPosition:
        return before(qt->surroundingCursor).size();
    case Qt::ImAnchorPosition:
        return before(qt->surroundingAnchor).size();
    case Qt::ImCurrentSelection: {
        const int cursor = before(qt->surroundingCursor).size(), anchor = before(qt->surroundingAnchor).size();
        return QString::fromUtf8(qt->surrounding ? qt->surrounding : "").mid(std::min(cursor, anchor), std::abs(cursor - anchor));
    }
    default:
        return {};
    }
}

} // namespace summit::kde

// ---------------------------------------------------------------- view

// WebKit gives the view the root of its web process's accessibility tree, again
// for each new process; the widget that shows the view has it as a child.
static void viewAccessibleQtInterfaceInit(WPEViewAccessibleInterface* iface)
{
    iface->bind = [](WPEViewAccessible* accessible, const char* root) {
        auto* view = SUMMIT_WPE_VIEW_ACCESSIBLE_QT(accessible)->view;
        if (!view)
            return;
        g_free(view->pageRoot);
        view->pageRoot = g_strdup(root);
        if (view->widget)
            summit::kde::setPageAccessible(view->widget, QString::fromUtf8(root));
    };
}

static void summit_wpe_view_accessible_qt_class_init(SummitWPEViewAccessibleQtClass*) { }
static void summit_wpe_view_accessible_qt_init(SummitWPEViewAccessibleQt*) { }

static void summit_wpe_view_qt_class_init(SummitWPEViewQtClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = [](GObject* object) {
        summit::desktop::frames::Forget(WPE_VIEW(object));
        auto* view = SUMMIT_WPE_VIEW_QT(object);
        if (view->accessible)
            view->accessible->view = nullptr;
        g_clear_object(&view->accessible);
        g_clear_pointer(&view->pageRoot, g_free);
        g_clear_weak_pointer(&view->imContext);
        G_OBJECT_CLASS(summit_wpe_view_qt_parent_class)->dispose(object);
    };
    auto* viewClass = WPE_VIEW_CLASS(klass);
    viewClass->render_buffer = [](WPEView* view, WPEBuffer* buffer, const WPERectangle* damage, guint count, GError**) -> gboolean {
        auto* widget = SUMMIT_WPE_VIEW_QT(view)->widget;
        if (!widget) {
            summit::desktop::frames::SkipFrame(view, buffer);
            return TRUE;
        }
        widget->present(buffer, damage, count);
        return TRUE;
    };
    viewClass->set_cursor_from_name = [](WPEView* view, const char* name) {
        if (auto* widget = SUMMIT_WPE_VIEW_QT(view)->widget)
            widget->setCursorFromName(name);
    };
    viewClass->set_cursor_from_bytes = [](WPEView* view, GBytes* bytes, guint width, guint height, guint stride, guint x, guint y) {
        if (auto* widget = SUMMIT_WPE_VIEW_QT(view)->widget)
            widget->setCursorFromBytes(bytes, width, height, stride, x, y);
    };
    viewClass->can_be_mapped = [](WPEView* view) -> gboolean {
        auto* widget = SUMMIT_WPE_VIEW_QT(view)->widget;
        return widget && widget->isVisible();
    };
    viewClass->get_accessible = [](WPEView* wpeView) {
        auto* view = SUMMIT_WPE_VIEW_QT(wpeView);
        if (!view->accessible) {
            view->accessible = SUMMIT_WPE_VIEW_ACCESSIBLE_QT(g_object_new(SUMMIT_TYPE_WPE_VIEW_ACCESSIBLE_QT, nullptr));
            view->accessible->view = view;
        }
        return WPE_VIEW_ACCESSIBLE(view->accessible);
    };
}

static void summit_wpe_view_qt_init(SummitWPEViewQt*) { }

// ---------------------------------------------------------------- toplevel

void ToplevelWatcher::bind(QWidget* window)
{
    if (window == m_window)
        return;
    if (m_window) {
        m_window->removeEventFilter(this);
        QObject::disconnect(m_screenConnection);
    }
    m_window = window;
    if (!window)
        return;
    if (m_titlesWindow && !m_title.isEmpty())
        window->setWindowTitle(m_title);
    window->installEventFilter(this);
    if (auto* handle = window->windowHandle()) {
        m_screenConnection = QObject::connect(handle, &QWindow::screenChanged, this, [this](QScreen*) {
            wpe_toplevel_screen_changed(WPE_TOPLEVEL(m_toplevel));
            scaleChanged();
        });
    }
    wpe_toplevel_resized(WPE_TOPLEVEL(m_toplevel), window->width(), window->height());
    scaleChanged();
    stateChanged();
    wpe_toplevel_screen_changed(WPE_TOPLEVEL(m_toplevel));
}

void ToplevelWatcher::stateChanged()
{
    if (!m_window)
        return;
    unsigned state = WPE_TOPLEVEL_STATE_NONE;
    if (m_window->isFullScreen())
        state |= WPE_TOPLEVEL_STATE_FULLSCREEN;
    if (m_window->isMaximized())
        state |= WPE_TOPLEVEL_STATE_MAXIMIZED;
    if (m_window->isActiveWindow())
        state |= WPE_TOPLEVEL_STATE_ACTIVE;
    wpe_toplevel_state_changed(WPE_TOPLEVEL(m_toplevel), static_cast<WPEToplevelState>(state));
}

void ToplevelWatcher::scaleChanged()
{
    if (m_window)
        wpe_toplevel_scale_changed(WPE_TOPLEVEL(m_toplevel), m_window->devicePixelRatioF());
}

bool ToplevelWatcher::eventFilter(QObject* object, QEvent* event)
{
    switch (event->type()) {
    case QEvent::WindowStateChange:
    case QEvent::ActivationChange:
        stateChanged();
        break;
    case QEvent::Resize:
        if (m_window)
            wpe_toplevel_resized(WPE_TOPLEVEL(m_toplevel), m_window->width(), m_window->height());
        break;
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    case QEvent::DevicePixelRatioChange:
#endif
    case QEvent::ScreenChangeInternal:
        scaleChanged();
        break;
    case QEvent::WinIdChange:
        // The native window came (or went): screens and scale follow it.
        if (auto* handle = m_window ? m_window->windowHandle() : nullptr) {
            QObject::disconnect(m_screenConnection);
            m_screenConnection = QObject::connect(handle, &QWindow::screenChanged, this, [this](QScreen*) {
                wpe_toplevel_screen_changed(WPE_TOPLEVEL(m_toplevel));
                scaleChanged();
            });
        }
        break;
    default:
        break;
    }
    return QObject::eventFilter(object, event);
}

static void summit_wpe_toplevel_qt_class_init(SummitWPEToplevelQtClass* klass)
{
    G_OBJECT_CLASS(klass)->finalize = [](GObject* object) {
        delete SUMMIT_WPE_TOPLEVEL_QT(object)->watcher;
        G_OBJECT_CLASS(summit_wpe_toplevel_qt_parent_class)->finalize(object);
    };
    auto* toplevelClass = WPE_TOPLEVEL_CLASS(klass);
    toplevelClass->get_screen = [](WPEToplevel* toplevel) -> WPEScreen* {
        auto* window = SUMMIT_WPE_TOPLEVEL_QT(toplevel)->watcher->window();
        auto* display = SUMMIT_WPE_DISPLAY_QT(wpe_toplevel_get_display(toplevel));
        if (!window || !display || !window->screen())
            return nullptr;
        return WPE_SCREEN(displayQtScreenFor(display, window->screen()));
    };
    toplevelClass->set_fullscreen = [](WPEToplevel* toplevel, gboolean fullscreen) -> gboolean {
        auto* window = SUMMIT_WPE_TOPLEVEL_QT(toplevel)->watcher->window();
        if (!window)
            return FALSE;
        window->setWindowState(fullscreen ? window->windowState() | Qt::WindowFullScreen : window->windowState() & ~Qt::WindowFullScreen);
        return TRUE;
    };
    toplevelClass->set_maximized = [](WPEToplevel* toplevel, gboolean maximized) -> gboolean {
        auto* window = SUMMIT_WPE_TOPLEVEL_QT(toplevel)->watcher->window();
        if (!window)
            return FALSE;
        window->setWindowState(maximized ? window->windowState() | Qt::WindowMaximized : window->windowState() & ~Qt::WindowMaximized);
        return TRUE;
    };
    toplevelClass->set_minimized = [](WPEToplevel* toplevel) -> gboolean {
        auto* window = SUMMIT_WPE_TOPLEVEL_QT(toplevel)->watcher->window();
        if (!window)
            return FALSE;
        window->showMinimized();
        return TRUE;
    };
    toplevelClass->set_title = [](WPEToplevel* toplevel, const char* title) {
        SUMMIT_WPE_TOPLEVEL_QT(toplevel)->watcher->setTitle(title);
    };
    toplevelClass->resize = [](WPEToplevel* toplevel, int width, int height) -> gboolean {
        auto* window = SUMMIT_WPE_TOPLEVEL_QT(toplevel)->watcher->window();
        if (!window)
            return FALSE;
        window->resize(width, height);
        return TRUE;
    };
}

static void summit_wpe_toplevel_qt_init(SummitWPEToplevelQt* toplevel)
{
    toplevel->watcher = new ToplevelWatcher(toplevel);
}

// ---------------------------------------------------------------- clipboard

static void summit_wpe_clipboard_qt_class_init(SummitWPEClipboardQtClass* klass)
{
    auto* clipboardClass = WPE_CLIPBOARD_CLASS(klass);
    // Pages copy into the WPEClipboard (local content), which Summit offers
    // to the desktop through Qt; what other applications copy is read through Qt.
    clipboardClass->changed = [](WPEClipboard* wpeClipboard, GPtrArray* formats, gboolean isLocal, WPEClipboardContent* content) {
        auto* clipboard = SUMMIT_WPE_CLIPBOARD_QT(wpeClipboard);
        if (isLocal && content) {
            auto* data = new QMimeData;
            if (const char* text = wpe_clipboard_content_get_text(content))
                data->setText(QString::fromUtf8(text));
            for (guint i = 0; formats && i < formats->len; ++i) {
                auto* format = static_cast<const char*>(g_ptr_array_index(formats, i));
                if (g_str_has_prefix(format, "text/plain"))
                    continue;
                if (GBytes* bytes = wpe_clipboard_content_get_bytes(content, format)) {
                    gsize size = 0;
                    auto* bytesData = static_cast<const char*>(g_bytes_get_data(bytes, &size));
                    data->setData(QString::fromUtf8(format), QByteArray(bytesData, static_cast<qsizetype>(size)));
                }
            }
            clipboard->settingLocal = true;
            QGuiApplication::clipboard()->setMimeData(data, clipboard->mode);
            clipboard->settingLocal = false;
        }
        WPE_CLIPBOARD_CLASS(summit_wpe_clipboard_qt_parent_class)->changed(wpeClipboard, formats, isLocal, content);
    };
    clipboardClass->read = [](WPEClipboard* wpeClipboard, const char* format) -> GBytes* {
        const QMimeData* data = QGuiApplication::clipboard()->mimeData(SUMMIT_WPE_CLIPBOARD_QT(wpeClipboard)->mode);
        if (!data)
            return nullptr;
        QByteArray bytes;
        if (g_str_has_prefix(format, "text/plain"))
            bytes = data->text().toUtf8();
        else
            bytes = data->data(QString::fromUtf8(format));
        if (bytes.isNull())
            return nullptr;
        return g_bytes_new(bytes.constData(), bytes.size());
    };
}

static void summit_wpe_clipboard_qt_init(SummitWPEClipboardQt*) { }

static WPEClipboard* clipboardQtNew(WPEDisplay* wpeDisplay, QClipboard::Mode mode)
{
    auto* clipboard = SUMMIT_WPE_CLIPBOARD_QT(g_object_new(SUMMIT_TYPE_WPE_CLIPBOARD_QT, "display", wpeDisplay, nullptr));
    clipboard->mode = mode;
    auto changed = [clipboard] {
        if (clipboard->settingLocal)
            return;
        const QMimeData* data = QGuiApplication::clipboard()->mimeData(clipboard->mode);
        GPtrArray* formats = g_ptr_array_new();
        if (data) {
            for (const QString& format : data->formats())
                g_ptr_array_add(formats, const_cast<char*>(g_intern_string(format.toUtf8().constData())));
            if (data->hasText())
                g_ptr_array_add(formats, const_cast<char*>(g_intern_static_string("text/plain;charset=utf-8")));
        }
        // The engine reads the list up to a null that is not counted in it.
        g_ptr_array_add(formats, nullptr);
        g_ptr_array_set_size(formats, static_cast<int>(formats->len) - 1);
        WPE_CLIPBOARD_GET_CLASS(clipboard)->changed(WPE_CLIPBOARD(clipboard), formats, FALSE, nullptr);
        g_ptr_array_unref(formats);
    };
    QObject::connect(QGuiApplication::clipboard(), &QClipboard::changed, qGuiApp, [changed, mode](QClipboard::Mode which) {
        if (which == mode)
            changed();
    });
    // The engine asks for the clipboard late, as a rule for the first paste:
    // say what is on it already.
    changed();
    return WPE_CLIPBOARD(clipboard);
}

static WPEClipboard* displayQtGetClipboard(WPEDisplay* wpeDisplay)
{
    return clipboardQtNew(wpeDisplay, QClipboard::Clipboard);
}

// ---------------------------------------------------------------- input methods

// Qt has one input method for the whole program: a page speaks for it only
// while its own widget has the focus (another tile, or a page that loses the
// focus late, must not end what is being typed elsewhere).
static bool imContextQtHasFocus(WPEInputMethodContext* context)
{
    auto* widget = summit::kde::attachedWidget(wpe_input_method_context_get_view(context));
    return widget && QGuiApplication::focusObject() == widget;
}

static void imContextQtUpdate(WPEInputMethodContext* context, Qt::InputMethodQueries queries)
{
    if (imContextQtHasFocus(context))
        QGuiApplication::inputMethod()->update(queries);
}

// The widget begins or ends to take an input method. Told to Qt as a widget
// that takes the focus anew: update(ImEnabled) alone does not reach IBus's
// plugin, which then gets the keys without a focus and composes nothing.
static void imContextQtFocusChanged(WPEInputMethodContext* context)
{
    if (!imContextQtHasFocus(context))
        return;
    if (auto* window = QGuiApplication::focusWindow())
        Q_EMIT window->focusObjectChanged(QGuiApplication::focusObject());
    QGuiApplication::inputMethod()->update(Qt::ImQueryAll);
}

// The engine calls focus_in when a text field gets the focus while the view
// has it, and misses it when the view loses and gets the focus in the same
// moment, as a tile does that is clicked. It speaks of the caret and of keys
// for a text field with the focus alone, so any of these says the same.
static void imContextQtInField(WPEInputMethodContext* wpeContext)
{
    auto* context = SUMMIT_WPE_IM_CONTEXT_QT(wpeContext);
    if (context->focused || !imContextQtHasFocus(wpeContext) || !wpe_view_get_has_focus(wpe_input_method_context_get_view(wpeContext)))
        return;
    WPE_INPUT_METHOD_CONTEXT_GET_CLASS(wpeContext)->focus_in(wpeContext);
}

// Only while something is composed: nobody else needs the caret's place, and
// plain typing costs nothing.
static void imContextQtAskCaret(WPEInputMethodContext* wpeContext)
{
    auto* widget = summit::kde::attachedWidget(wpe_input_method_context_get_view(wpeContext));
    summit::desktop::AskCaretOffset(widget ? widget->webView() : nullptr, G_OBJECT(wpeContext), [](GObject* object, int x, int y) {
        auto* context = SUMMIT_WPE_IM_CONTEXT_QT(object);
        if (context->caretOffsetX == x && context->caretOffsetY == y)
            return;
        context->caretOffsetX = x;
        context->caretOffsetY = y;
        imContextQtUpdate(WPE_INPUT_METHOD_CONTEXT(context), Qt::ImCursorRectangle);
    });
}

static void summit_wpe_im_context_qt_class_init(SummitWPEIMContextQtClass* klass)
{
    G_OBJECT_CLASS(klass)->finalize = [](GObject* object) {
        auto* context = SUMMIT_WPE_IM_CONTEXT_QT(object);
        g_free(context->preedit);
        g_free(context->surrounding);
        delete context->cursorArea;
        delete context->underlines;
        G_OBJECT_CLASS(summit_wpe_im_context_qt_parent_class)->finalize(object);
    };
    auto* contextClass = WPE_INPUT_METHOD_CONTEXT_CLASS(klass);
    contextClass->get_preedit_string = [](WPEInputMethodContext* wpeContext, gchar** text, GList** underlines, guint* cursorOffset) {
        auto* context = SUMMIT_WPE_IM_CONTEXT_QT(wpeContext);
        if (text)
            *text = g_strdup(context->preedit ? context->preedit : "");
        if (underlines) {
            *underlines = nullptr;
            for (const auto& [start, end] : *context->underlines)
                *underlines = g_list_append(*underlines, wpe_input_method_underline_new(start, end));
            if (!*underlines && context->preedit && *context->preedit)
                *underlines = g_list_append(nullptr, wpe_input_method_underline_new(0, g_utf8_strlen(context->preedit, -1)));
        }
        if (cursorOffset)
            *cursorOffset = context->cursor;
    };
    // Qt runs the input method before the widget sees a key (inputMethodEvent).
    contextClass->filter_key_event = [](WPEInputMethodContext* wpeContext, WPEEvent*) -> gboolean {
        imContextQtInField(wpeContext);
        return FALSE;
    };
    contextClass->focus_in = [](WPEInputMethodContext* wpeContext) {
        SUMMIT_WPE_IM_CONTEXT_QT(wpeContext)->focused = true;
        imContextQtFocusChanged(wpeContext);
        summit::desktop::Browser::shared().textFieldFocused();
    };
    contextClass->focus_out = [](WPEInputMethodContext* wpeContext) {
        auto* context = SUMMIT_WPE_IM_CONTEXT_QT(wpeContext);
        if (imContextQtHasFocus(wpeContext))
            QGuiApplication::inputMethod()->commit();
        context->focused = false;
        g_clear_pointer(&context->preedit, g_free);
        context->underlines->clear();
        imContextQtFocusChanged(wpeContext);
    };
    contextClass->set_cursor_area = [](WPEInputMethodContext* wpeContext, int x, int y, int width, int height) {
        auto* context = SUMMIT_WPE_IM_CONTEXT_QT(wpeContext);
        delete context->cursorArea;
        context->cursorArea = new QRect(x, y, width, height);
        imContextQtInField(wpeContext);
        imContextQtUpdate(wpeContext, Qt::ImCursorRectangle);
        if (context->preedit && *context->preedit)
            imContextQtAskCaret(wpeContext);
    };
    contextClass->set_surrounding = [](WPEInputMethodContext* wpeContext, const char* text, guint length, guint cursor, guint anchor) {
        auto* context = SUMMIT_WPE_IM_CONTEXT_QT(wpeContext);
        imContextQtInField(wpeContext);
        if (summit::kde::inputMethodSecret(wpeContext))
            return;
        g_free(context->surrounding);
        context->surrounding = g_strndup(text, length);
        context->surroundingCursor = cursor;
        context->surroundingAnchor = anchor;
        imContextQtUpdate(wpeContext, Qt::ImSurroundingText | Qt::ImCursorPosition | Qt::ImAnchorPosition | Qt::ImCurrentSelection);
    };
    contextClass->reset = [](WPEInputMethodContext* wpeContext) {
        if (imContextQtHasFocus(wpeContext))
            QGuiApplication::inputMethod()->reset();
    };
}

static void imContextQtContentType(WPEInputMethodContext* wpeContext, GParamSpec* property, gpointer)
{
    auto* context = SUMMIT_WPE_IM_CONTEXT_QT(wpeContext);
    if (summit::kde::inputMethodSecret(wpeContext))
        g_clear_pointer(&context->surrounding, g_free);
    if (!context->focused || !imContextQtHasFocus(wpeContext))
        return;
    // Another purpose is another field, and a script moved the focus: the
    // engine says nothing else. Composing ends here; it would go on in the
    // field that was left, with a password's letters. The engine must not
    // change or end the text there, which would bring the focus back to it, so
    // it only forgets the text ("preedit-started"), and the text stays. IBus's
    // plugin reads the hints of a new focus only.
    if (!std::strcmp(property->name, "input-purpose")) {
        const bool composing = context->preedit && *context->preedit;
        context->dropping = true;
        QGuiApplication::inputMethod()->reset();
        context->dropping = false;
        g_clear_pointer(&context->preedit, g_free);
        context->underlines->clear();
        if (composing)
            g_signal_emit_by_name(context, "preedit-started");
    }
    imContextQtFocusChanged(wpeContext);
}

static void summit_wpe_im_context_qt_init(SummitWPEIMContextQt* context)
{
    context->underlines = new std::vector<std::pair<int, int>>;
    g_signal_connect(context, "notify::input-purpose", G_CALLBACK(imContextQtContentType), nullptr);
    g_signal_connect(context, "notify::input-hints", G_CALLBACK(imContextQtContentType), nullptr);
}

static WPEInputMethodContext* displayQtCreateInputMethodContext(WPEDisplay*, WPEView* view)
{
    auto* context = WPE_INPUT_METHOD_CONTEXT(g_object_new(SUMMIT_TYPE_WPE_IM_CONTEXT_QT, "view", view, nullptr));
    if (SUMMIT_IS_WPE_VIEW_QT(view)) {
        auto* qt = SUMMIT_WPE_VIEW_QT(view);
        g_set_weak_pointer(&qt->imContext, context);
        if (qt->widget)
            qt->widget->setInputMethodContext(context);
    }
    return context;
}
