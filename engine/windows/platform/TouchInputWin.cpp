// Recognizes what a finger does on the page (#906).
//
// The page is asked with every finger that comes down, since touch-action
// decides whether a drag scrolls. Then:
//   a drag that may scroll     pointercancel, and the page moves
//   a drag the page takes     pointer and touch events, no native scroll
//   a tap                      pointer events, then the mouse events and the click
//   a long press               the word, or the menu when the finger goes
#include "config.h"
#include "TouchInputWin.h"

#include "NativeWebMouseEvent.h"
#include "TouchTargetWin.h"
#include "WebPageMessages.h"
#include "WebPageProxy.h"
#include "WebProcessProxy.h"
#include <WebCore/PointerEventTypeNames.h>
#include <windowsx.h>
#include <wtf/TZoneMallocInlines.h>

namespace WebKit {
using namespace WebCore;
using namespace SummitTouch;

WTF_MAKE_TZONE_ALLOCATED_IMPL(TouchInput);

// In the page's pixels at a zoom of 100 %. Edge waits about as far and as long.
static constexpr float kSlop = 15;
static constexpr float kZoomSlop = 12;
static constexpr UINT kLongPress = 550;
static constexpr float kDoubleTapReach = 30;
static constexpr Seconds kFlickWindow = 100_ms;
static constexpr Seconds kRest = 50_ms;

TouchInput::TouchInput(WebPageProxy& page, HWND window)
    : m_page(page)
    , m_window(window)
{
}

TouchInput::~TouchInput()
{
    ::KillTimer(m_window, kTimer);
}

FloatPoint TouchInput::place(LPARAM lParam) const
{
    POINT point { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
    ::ScreenToClient(m_window, &point);
    FloatPoint result(point.x, point.y);
    result.scale(1 / m_page->intrinsicDeviceScaleFactor());
    return result;
}

OptionSet<WebEventModifier> TouchInput::modifiers() const
{
    OptionSet<WebEventModifier> result;
    if (::GetKeyState(VK_CONTROL) < 0)
        result.add(WebEventModifier::ControlKey);
    if (::GetKeyState(VK_SHIFT) < 0)
        result.add(WebEventModifier::ShiftKey);
    if (::GetKeyState(VK_MENU) < 0)
        result.add(WebEventModifier::AltKey);
    return result;
}

bool TouchInput::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    UINT32 system = GET_POINTERID_WPARAM(wParam);
    POINTER_INPUT_TYPE type = PT_POINTER;
    Contact* contact = nullptr;
    if (m_gesture) {
        for (auto& candidate : m_gesture->contacts) {
            if (candidate.system == system && candidate.down)
                contact = &candidate;
        }
    }
    if (!contact && (!::GetPointerType(system, &type) || type != PT_TOUCH))
        return false;

    Ref page = m_page.get();
    if (message == WM_POINTERDOWN) {
        if (!contact)
            down(system, place(lParam));
        return true;
    }
    if (!contact)
        return true;
    Ref gesture = *m_gesture;
    if (message == WM_POINTERCAPTURECHANGED || (HIWORD(wParam) & POINTER_MESSAGE_FLAG_CANCELED))
        cancel(gesture);
    else if (message == WM_POINTERUPDATE)
        move(gesture, *contact, place(lParam));
    else if (message == WM_POINTERUP) {
        contact->now = place(lParam);
        up(gesture, *contact);
    }
    return true;
}

void TouchInput::send(uint8_t phase, Contact& contact, bool primary, Gesture& gesture, bool tapAfter)
{
    Ref page = m_page.get();
    if (!contact.announced || !page->hasRunningProcess())
        return;
    // Wait through the move that crosses the threshold. A busy page may
    // always have newer moves in flight, even when it lets the drag scroll.
    bool decidingMove = phase == Moved && !gesture.crossedSlop && (gesture.mode == Mode::Press || gesture.mode == Mode::Held);
    if (decidingMove) {
        ++gesture.pendingMoves;
        gesture.crossedSlop = gesture.two
            ? std::abs(spread(gesture) - gesture.spread) > kZoomSlop || (middle(gesture) - gesture.last).diagonalLength() > kSlop
            : (contact.now - contact.start).diagonalLength() > kSlop;
    }
    page->legacyMainFrameProcess().sendWithAsyncReply(Messages::WebPage::TouchPointerSummit(phase, contact.id, primary, contact.now, modifiers()), [weakThis = WeakPtr { *this }, gesture = Ref { gesture }, id = contact.id, phase, decidingMove, tapAfter](uint8_t target) {
        RefPtr protectedThis = weakThis.get();
        if (!protectedThis)
            return;
        if (target & TouchPrevented)
            gesture->touchPrevented = true;
        if (tapAfter && !gesture->touchPrevented)
            protectedThis->tap(gesture);
        if (decidingMove)
            --gesture->pendingMoves;
        else if (phase == Began) {
            for (auto& contact : gesture->contacts) {
                if (contact.id == id)
                    contact.target = target & kAllTargets;
            }
            if (target & StoppedFling)
                gesture->stoppedFling = true;
        } else
            return;
        protectedThis->decide(gesture);
    }, page->webPageIDInMainFrameProcess());
}

void TouchInput::down(UINT32 system, FloatPoint point)
{
    bool first = !m_gesture || m_gesture->contacts.findIf([](auto& contact) { return contact.down; }) == notFound;
    if (first) {
        m_gesture = adoptRef(*new Gesture);
        m_gesture->last = point;
        ::SetTimer(m_window, kTimer, kLongPress, nullptr);
    } else
        ::KillTimer(m_window, kTimer);
    Ref gesture = *m_gesture;
    Contact contact;
    contact.system = system;
    contact.id = m_next;
    m_next = m_next >= 1000000 ? 3 : m_next + 1;
    contact.start = contact.now = point;
    // A finger that joins a scroll is no pointer of the page's any more.
    contact.announced = gesture->mode == Mode::Press || gesture->mode == Mode::Page;
    if (!contact.announced)
        contact.target = PanX | PanY | Zoom;
    gesture->contacts.append(contact);
    gesture->samples.append({ MonotonicTime::now(), point });
    if (!first) {
        gesture->crossedSlop = false;
        gesture->two = gesture->contacts.size() == 2 && gesture->contacts[0].down;
        gesture->spread = spread(gesture);
        gesture->last = middle(gesture);
        gesture->samples.clear();
        if (gesture->mode == Mode::Scroll && gesture->two)
            gesture->zooms = gesture->contacts[0].target.value_or(0) & Zoom;
    }
    send(Began, gesture->contacts.last(), first, gesture);
}

FloatPoint TouchInput::middle(const Gesture& gesture) const
{
    FloatPoint sum;
    int count = 0;
    for (auto& contact : gesture.contacts) {
        if (contact.down) {
            sum.move(contact.now.x(), contact.now.y());
            ++count;
        }
    }
    return count ? FloatPoint(sum.x() / count, sum.y() / count) : gesture.last;
}

float TouchInput::spread(const Gesture& gesture) const
{
    if (gesture.contacts.size() < 2)
        return 0;
    return std::max(10.f, (gesture.contacts[0].now - gesture.contacts[1].now).diagonalLength());
}

void TouchInput::move(Gesture& gesture, Contact& contact, FloatPoint point)
{
    if (point == contact.now) {
        while (gesture.samples.size() > 2 && MonotonicTime::now() - gesture.samples.first().time > 2 * kFlickWindow)
            gesture.samples.removeFirst();
        // A finger that rests still reports. The time matters for a flick.
        gesture.samples.append({ MonotonicTime::now(), middle(gesture) });
        return;
    }
    contact.now = point;
    gesture.samples.append({ MonotonicTime::now(), middle(gesture) });
    while (gesture.samples.size() > 2 && gesture.samples.last().time - gesture.samples.first().time > 2 * kFlickWindow)
        gesture.samples.removeFirst();

    bool primary = &contact == &gesture.contacts.first();
    switch (gesture.mode) {
    case Mode::Press:
    case Mode::Held:
        send(Moved, contact, primary, gesture);
        decide(gesture);
        break;
    case Mode::Page:
        send(Moved, contact, primary, gesture);
        if (primary && gesture.draggingMouse)
            mouse(WebEventType::MouseMove, false, contact.now, contact.id, 1, true);
        break;
    case Mode::Scroll:
        follow(gesture);
        break;
    case Mode::Drag:
        if (primary) {
            if (gesture.drag)
                gesture.drag(point, Moved);
            else
                mouse(WebEventType::MouseMove, false, point, contact.id, 1, false);
        }
        break;
    case Mode::HeldText: {
        Ref page = m_page.get();
        page->legacyMainFrameProcess().sendWithAsyncReply(Messages::WebPage::TouchSelectSummit(Moved, contact.now), [](bool) { }, page->webPageIDInMainFrameProcess());
        break;
    }
    case Mode::Done:
        break;
    }
}

// With every move, answer and release while the gesture is still open.
void TouchInput::decide(Gesture& gesture)
{
    if (gesture.mode != Mode::Press && gesture.mode != Mode::Held)
        return;
    for (auto& contact : gesture.contacts) {
        if (!contact.target)
            return;
    }
    // The finger can cross the threshold before the web process answers.
    // A passive listener cannot cancel the event and never takes this path.
    if (gesture.touchPrevented) {
        stopTimer(gesture);
        giveToPage(gesture);
        return;
    }
    if (gesture.pendingMoves)
        return;
    auto& first = gesture.contacts.first();
    auto target = *first.target;

    if (gesture.contacts.size() > 1) {
        if (!gesture.two) {
            // Three fingers belong to the page, or to nothing.
            bool any = gesture.contacts.findIf([](auto& contact) { return contact.down; }) != notFound;
            if (!any)
                gesture.mode = Mode::Done;
            return;
        }
        auto& second = gesture.contacts[1];
        bool zooms = first.down && second.down && target & Zoom && *second.target & Zoom;
        bool pans = (target & (PanX | PanY)) && (*second.target & (PanX | PanY));
        if (!zooms && !pans) {
            giveToPage(gesture);
            return;
        }
        bool apart = std::abs(spread(gesture) - gesture.spread) > kZoomSlop;
        bool moved = (middle(gesture) - gesture.last).diagonalLength() > kSlop;
        if ((zooms && apart) || ((pans || zooms) && moved)) {
            gesture.zooms = zooms;
            beginScroll(gesture);
        } else if (!first.down && !second.down) {
            send(Ended, first, true, gesture);
            send(Ended, second, false, gesture);
            gesture.mode = Mode::Done;
        }
        return;
    }

    if ((target & MouseNow) && gesture.mode == Mode::Press) {
        stopTimer(gesture);
        beginPage(gesture, true);
        return;
    }
    auto way = first.now - first.start;
    if (way.diagonalLength() > kSlop) {
        stopTimer(gesture);
        if (gesture.mode == Mode::Held && (target & Draggable) && !(target & Prevented)) {
            gesture.mode = Mode::Drag;
            cancelPointers(gesture);
            mouse(WebEventType::MouseMove, false, first.start, first.id, 0, false);
            mouse(WebEventType::MouseDown, false, first.start, first.id, 1, false);
            mouse(WebEventType::MouseMove, false, first.now, first.id, 1, false);
            return;
        }
        bool across = std::abs(way.width()) > std::abs(way.height());
        if (target & (across ? PanX : PanY)) {
            // Near an axis the drag keeps to it.
            float x = std::abs(way.width()), y = std::abs(way.height());
            gesture.horizontal = (target & PanX) && x * 2 > y;
            gesture.vertical = (target & PanY) && y * 2 > x;
            beginScroll(gesture);
        } else
            beginPage(gesture, false);
        return;
    }
    if (!first.down) {
        stopTimer(gesture);
        bool held = gesture.mode == Mode::Held;
        gesture.mode = Mode::Done;
        send(Ended, first, true, gesture, !held && !gesture.stoppedFling);
        if (held)
            menu(first.now, first.id);
        return;
    }
    if (gesture.pressedLong && gesture.mode == Mode::Press)
        longPress();
}

// A late answer to an earlier gesture leaves the timer of the new one alone.
void TouchInput::stopTimer(const Gesture& gesture)
{
    if (&gesture == m_gesture)
        ::KillTimer(m_window, kTimer);
}

void TouchInput::cancelPointers(Gesture& gesture)
{
    for (auto& contact : gesture.contacts) {
        send(Cancelled, contact, &contact == &gesture.contacts.first(), gesture);
        contact.announced = false;
    }
}

void TouchInput::beginScroll(Gesture& gesture)
{
    gesture.mode = Mode::Scroll;
    cancelPointers(gesture);
    // The way to the threshold is not made up for, as in Edge.
    FloatPoint from = gesture.last;
    if (!gesture.two) {
        auto way = gesture.contacts.first().now - gesture.contacts.first().start;
        gesture.last = gesture.contacts.first().start + way * (kSlop / way.diagonalLength());
        from = gesture.contacts.first().start;
    } else {
        gesture.last = middle(gesture);
        gesture.spread = spread(gesture);
    }
    Ref page = m_page.get();
    page->legacyMainFrameProcess().sendWithAsyncReply(Messages::WebPage::TouchScrollSummit(Began, from, { }, { }, 1), [] { }, page->webPageIDInMainFrameProcess());
    follow(gesture);
    if (gesture.contacts.findIf([](auto& contact) { return contact.down; }) == notFound) {
        // A flick that was over before the page had answered.
        gesture.mode = Mode::Done;
        flush(gesture, Ended, velocity(gesture));
    }
}

void TouchInput::follow(Gesture& gesture)
{
    auto now = middle(gesture);
    auto delta = gesture.last - now;
    gesture.last = now;
    if (!gesture.two) {
        if (!gesture.horizontal)
            delta.setWidth(0);
        if (!gesture.vertical)
            delta.setHeight(0);
    } else if (gesture.zooms) {
        float wide = spread(gesture);
        gesture.waitingZoom *= wide / gesture.spread;
        gesture.spread = wide;
    }
    gesture.waiting += delta;
    // One question at a time: a slow page gets the sum.
    if (!gesture.asked)
        flush(gesture, Moved);
}

void TouchInput::flush(Gesture& gesture, uint8_t phase, FloatSize velocity)
{
    if (phase == Moved && gesture.waiting.isZero() && gesture.waitingZoom == 1)
        return;
    Ref page = m_page.get();
    if (!page->hasRunningProcess())
        return;
    gesture.asked = true;
    page->legacyMainFrameProcess().sendWithAsyncReply(Messages::WebPage::TouchScrollSummit(phase, gesture.last, std::exchange(gesture.waiting, { }), velocity, std::exchange(gesture.waitingZoom, 1)), [weakThis = WeakPtr { *this }, gesture = Ref { gesture }] {
        gesture->asked = false;
        if (RefPtr protectedThis = weakThis.get(); protectedThis && gesture->mode == Mode::Scroll)
            protectedThis->flush(gesture, Moved);
    }, page->webPageIDInMainFrameProcess());
}

FloatSize TouchInput::velocity(const Gesture& gesture) const
{
    if (gesture.samples.size() < 2)
        return { };
    auto& last = gesture.samples.last();
    if (MonotonicTime::now() - last.time > kRest)
        return { };
    auto* first = &last;
    for (auto& sample : gesture.samples) {
        if (last.time - sample.time <= kFlickWindow) {
            first = &sample;
            break;
        }
    }
    auto time = (last.time - first->time).seconds();
    if (time < 0.005)
        return { };
    auto way = first->point - last.point;
    if (!gesture.two) {
        if (!gesture.horizontal)
            way.setWidth(0);
        if (!gesture.vertical)
            way.setHeight(0);
    }
    return way / static_cast<float>(time);
}

void TouchInput::beginPage(Gesture& gesture, bool atOnce)
{
    auto& first = gesture.contacts.first();
    gesture.mode = Mode::Page;
    if (!(*first.target & Prevented)) {
        gesture.draggingMouse = true;
        mouse(WebEventType::MouseMove, false, first.start, first.id, 0, true);
        mouse(WebEventType::MouseDown, false, first.start, first.id, 1, true);
        if (!atOnce || first.now != first.start)
            mouse(WebEventType::MouseMove, false, first.now, first.id, 1, true);
    }
    if (!first.down) {
        send(Ended, first, true, gesture);
        if (std::exchange(gesture.draggingMouse, false))
            mouse(WebEventType::MouseUp, false, first.now, first.id, 1, true);
        gesture.mode = Mode::Done;
    }
}

// A map zooms with two fingers by itself. Fingers that went before the page
// had answered are reported now.
void TouchInput::giveToPage(Gesture& gesture)
{
    gesture.mode = Mode::Page;
    bool any = false;
    for (auto& contact : gesture.contacts) {
        any = any || contact.down;
        if (!contact.down)
            send(Ended, contact, &contact == &gesture.contacts.first(), gesture);
    }
    if (!any)
        gesture.mode = Mode::Done;
}

void TouchInput::up(Gesture& gesture, Contact& contact)
{
    contact.down = false;
    bool last = gesture.contacts.findIf([](auto& contact) { return contact.down; }) == notFound;
    if (last)
        ::KillTimer(m_window, kTimer);
    else
        gesture.last = middle(gesture);
    bool primary = &contact == &gesture.contacts.first();
    switch (gesture.mode) {
    case Mode::Press:
    case Mode::Held:
        // The release of a finger the page has not answered waits for the
        // answer: a flick can be over before, and must end in pointercancel.
        if (gesture.contacts.size() > 1 && contact.target) {
            send(Ended, contact, primary, gesture);
            contact.announced = false;
        }
        decide(gesture);
        break;
    case Mode::Page:
        send(Ended, contact, primary, gesture);
        if (primary && std::exchange(gesture.draggingMouse, false))
            mouse(WebEventType::MouseUp, false, contact.now, contact.id, 1, true);
        if (last)
            gesture.mode = Mode::Done;
        break;
    case Mode::Scroll:
        if (last) {
            gesture.mode = Mode::Done;
            flush(gesture, Ended, velocity(gesture));
        } else if (gesture.two) {
            // The finger that stays goes on scrolling.
            gesture.two = false;
            gesture.horizontal = gesture.vertical = true;
            gesture.last = middle(gesture);
            gesture.samples.clear();
        }
        break;
    case Mode::Drag:
        if (primary) {
            gesture.mode = Mode::Done;
            if (auto drag = std::exchange(gesture.drag, nullptr))
                drag(contact.now, Ended);
            else
                mouse(WebEventType::MouseUp, false, contact.now, contact.id, 1, true);
        }
        break;
    case Mode::HeldText:
        gesture.mode = Mode::Done;
        menu(contact.now, contact.id);
        break;
    case Mode::Done:
        break;
    }
}

void TouchInput::cancel(Gesture& gesture)
{
    ::KillTimer(m_window, kTimer);
    auto mode = std::exchange(gesture.mode, Mode::Done);
    for (auto& contact : gesture.contacts)
        contact.down = false;
    auto& first = gesture.contacts.first();
    if (mode == Mode::Scroll)
        flush(gesture, Cancelled);
    else if (auto drag = std::exchange(gesture.drag, nullptr))
        drag(first.now, Cancelled);
    else if (mode == Mode::Drag || std::exchange(gesture.draggingMouse, false))
        mouse(WebEventType::MouseUp, false, first.now, first.id, 1, true);
    cancelPointers(gesture);
}

bool TouchInput::startDrag(DragHandler&& handler)
{
    RefPtr gesture = m_gesture;
    if (!gesture || gesture->mode != Mode::Drag || gesture->drag)
        return false;
    gesture->drag = WTF::move(handler);
    gesture->drag(gesture->contacts.first().now, Began);
    return true;
}

void TouchInput::longPress()
{
    ::KillTimer(m_window, kTimer);
    RefPtr gesture = m_gesture;
    if (!gesture || gesture->mode != Mode::Press || gesture->contacts.size() != 1 || !gesture->contacts.first().down)
        return;
    gesture->pressedLong = true;
    if (!gesture->contacts.first().target || gesture->pendingMoves)
        return;
    gesture->mode = Mode::Held;
    ::SetFocus(m_window);
    if (*gesture->contacts.first().target & Draggable)
        return;
    Ref page = m_page.get();
    page->legacyMainFrameProcess().sendWithAsyncReply(Messages::WebPage::TouchSelectSummit(Began, gesture->contacts.first().now), [weakThis = WeakPtr { *this }, gesture](bool selected) {
        // Meanwhile the finger may have gone, or gone on.
        RefPtr protectedThis = weakThis.get();
        if (!protectedThis || !selected || gesture->mode != Mode::Held)
            return;
        gesture->mode = Mode::HeldText;
        protectedThis->cancelPointers(*gesture);
    }, page->webPageIDInMainFrameProcess());
}

void TouchInput::tap(Gesture& gesture)
{
    auto& contact = gesture.contacts.first();
    auto now = MonotonicTime::now();
    bool again = m_taps && now - m_lastTap < Seconds::fromMilliseconds(::GetDoubleClickTime()) && (contact.now - m_lastTapPoint).diagonalLength() < kDoubleTapReach;
    m_taps = again ? m_taps + 1 : 1;
    m_lastTap = now;
    m_lastTapPoint = contact.now;
    ::SetFocus(m_window);
    mouse(WebEventType::MouseMove, false, contact.now, contact.id, 0, false);
    mouse(WebEventType::MouseDown, false, contact.now, contact.id, m_taps, false);
    mouse(WebEventType::MouseUp, false, contact.now, contact.id, m_taps, false);
}

void TouchInput::menu(FloatPoint point, PointerID id)
{
    mouse(WebEventType::MouseMove, false, point, id, 0, false);
    mouse(WebEventType::MouseDown, true, point, id, 1, false);
    mouse(WebEventType::MouseUp, true, point, id, 1, false);
}

void TouchInput::mouse(WebEventType type, bool right, FloatPoint point, PointerID id, int clicks, bool ofDrag)
{
    float scale = m_page->intrinsicDeviceScaleFactor();
    POINT client { std::lround(point.x() * scale), std::lround(point.y() * scale) }, screen = client;
    ::ClientToScreen(m_window, &screen);
    DoublePoint global { screen.x / scale, screen.y / scale };
    bool pressed = type == WebEventType::MouseDown || (type == WebEventType::MouseMove && clicks);
    MSG message { };
    message.hwnd = m_window;
    message.message = type == WebEventType::MouseMove ? WM_MOUSEMOVE : type == WebEventType::MouseDown ? (right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN) : (right ? WM_RBUTTONUP : WM_LBUTTONUP);
    message.wParam = pressed ? (right ? MK_RBUTTON : MK_LBUTTON) : 0;
    message.lParam = MAKELPARAM(client.x, client.y);
    message.time = ::GetTickCount();
    message.pt = screen;
    auto button = type == WebEventType::MouseMove && !pressed ? WebMouseEventButton::None : right ? WebMouseEventButton::Right : WebMouseEventButton::Left;
    Ref page = m_page.get();
    page->handleMouseEvent(NativeWebMouseEvent::create({
        { type, modifiers(), MonotonicTime::now() },
        {
            .button = button,
            .buttons = static_cast<unsigned short>(pressed ? (right ? 2 : 1) : 0),
            .position = DoublePoint { point.x(), point.y() },
            .globalPosition = global,
            .clickCount = clicks,
            .force = 0,
            .inputSource = WebEventInputSource::Default,
            // A drag the page has selects no text.
            .canInitiateDrag = ofDrag ? PlatformMouseEvent::CanInitiateDrag::No : PlatformMouseEvent::CanInitiateDrag::Yes,
            .syntheticClickType = WebMouseEventSyntheticClickType::OneFingerTap,
            .pointerId = id,
            .pointerType = touchPointerEventType(),
            // No click after a drag.
            .gestureWasCancelled = ofDrag && type == WebEventType::MouseUp ? GestureWasCancelled::Yes : GestureWasCancelled::No,
            .unadjustedMovementDelta = { },
            .coalescedEvents = { },
        }
    }, message));
}

} // namespace WebKit
