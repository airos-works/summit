// The window's side of touch on Windows (#906): one finger scrolls, taps or
// presses long, two zoom. Pages get pointer events of the type "touch".
#pragma once

#include "WebEvent.h"
#include <WebCore/FloatPoint.h>
#include <WebCore/FloatSize.h>
#include <WebCore/PointerID.h>
#include <windows.h>
#include <wtf/Deque.h>
#include <wtf/Ref.h>
#include <wtf/RefCounted.h>
#include <wtf/RefCountedAndCanMakeWeakPtr.h>
#include <wtf/TZoneMalloc.h>
#include <wtf/WeakRef.h>

namespace WebKit {

class WebPageProxy;

class TouchInput final : public RefCountedAndCanMakeWeakPtr<TouchInput> {
    WTF_MAKE_TZONE_ALLOCATED(TouchInput);
public:
    static constexpr UINT_PTR kTimer = 0x906;

    static Ref<TouchInput> create(WebPageProxy& page, HWND window) { return adoptRef(*new TouchInput(page, window)); }
    ~TouchInput();

    // False for a pen or a mouse, whose message goes to Windows.
    bool handle(UINT message, WPARAM, LPARAM);
    void longPress();
    using DragHandler = Function<void(WebCore::FloatPoint, uint8_t)>;
    bool startDrag(DragHandler&&);

private:
    TouchInput(WebPageProxy&, HWND);

    struct Contact {
        UINT32 system { 0 };
        WebCore::PointerID id { 0 };
        WebCore::FloatPoint start;
        WebCore::FloatPoint now;
        std::optional<uint8_t> target;
        bool down { true };
        bool announced { true };
    };
    struct Sample {
        MonotonicTime time;
        WebCore::FloatPoint point;
    };
    enum class Mode : uint8_t {
        Press,      // nothing decided yet
        Scroll,     // the page moves with the finger, or with two
        Page,       // the page has the finger: a map, a slider, a drawing
        Drag,       // a draggable element follows a long press
        HeldText,   // a long press selected a word, the finger selects more
        Held,       // a long press elsewhere: the menu comes with the release
        Done
    };
    // From the first finger down to the last one up. A quick second tap can
    // begin before the page has answered the first.
    struct Gesture : RefCounted<Gesture> {
        Vector<Contact> contacts;
        Mode mode { Mode::Press };
        Deque<Sample> samples;
        DragHandler drag;
        WebCore::FloatPoint last;
        float spread { 0 };
        bool two { false };
        bool zooms { false };
        bool horizontal { true };
        bool vertical { true };
        bool pressedLong { false };
        bool stoppedFling { false };
        bool touchPrevented { false };
        bool crossedSlop { false };
        unsigned pendingMoves { 0 };
        bool draggingMouse { false }; // the page also has a mouse button down
        WebCore::FloatSize waiting;
        double waitingZoom { 1 };
        bool asked { false };
    };

    WebCore::FloatPoint place(LPARAM) const;
    OptionSet<WebEventModifier> modifiers() const;
    void down(UINT32, WebCore::FloatPoint);
    void move(Gesture&, Contact&, WebCore::FloatPoint);
    void up(Gesture&, Contact&);
    void cancel(Gesture&);
    void decide(Gesture&);
    void beginScroll(Gesture&);
    void beginPage(Gesture&, bool atOnce);
    void giveToPage(Gesture&);
    void follow(Gesture&);
    void flush(Gesture&, uint8_t phase, WebCore::FloatSize velocity = { });
    void tap(Gesture&);
    void menu(WebCore::FloatPoint, WebCore::PointerID);
    void send(uint8_t phase, Contact&, bool primary, Gesture&, bool tapAfter = false);
    void cancelPointers(Gesture&);
    void stopTimer(const Gesture&);
    void mouse(WebEventType, bool right, WebCore::FloatPoint, WebCore::PointerID, int clicks, bool ofDrag);
    WebCore::FloatPoint middle(const Gesture&) const;
    float spread(const Gesture&) const;
    WebCore::FloatSize velocity(const Gesture&) const;

    WeakRef<WebPageProxy> m_page;
    HWND m_window;
    RefPtr<Gesture> m_gesture;
    WebCore::PointerID m_next { 3 };
    MonotonicTime m_lastTap;
    WebCore::FloatPoint m_lastTapPoint;
    int m_taps { 0 };
};

} // namespace WebKit
