// The page's side of touch on Windows (#906): pointer events of the type
// "touch", scrolling with a glide, zoom about the fingers and the word under
// a long press. The page's window (TouchInputWin.cpp) recognizes the gesture.
// Dispatch pointer events first, followed by the page's TouchEvents (#910).
#include "config.h"
#include "WebPage.h"

#include "TouchTargetWin.h"
#include "WebEventConversion.h"
#include "WebTouchEvent.h"
#include <WebCore/PlatformTouchEvent.h>
#include <WebCore/ContainerNodeInlines.h>
#include <WebCore/Document.h>
#include <WebCore/Editor.h>
#include <WebCore/ElementInlines.h>
#include <WebCore/EventHandler.h>
#include <WebCore/EventNames.h>
#include <WebCore/FocusController.h>
#include <WebCore/FrameSelection.h>
#include <WebCore/HTMLFrameOwnerElement.h>
#include <WebCore/HTMLElement.h>
#include <WebCore/HTMLInputElement.h>
#include <WebCore/HitTestRequest.h>
#include <WebCore/HitTestResult.h>
#include <WebCore/LocalFrameInlines.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/MouseEvent.h>
#include <WebCore/Page.h>
#include <WebCore/PlatformMouseEvent.h>
#include <WebCore/PointerCaptureController.h>
#include <WebCore/PointerEventTypeNames.h>
#include <WebCore/RemoteFrameGeometryTransformer.h>
#include <WebCore/RenderBoxInlines.h>
#include <WebCore/RenderLayer.h>
#include <WebCore/RenderLayerScrollableArea.h>
#include <WebCore/RenderObjectInlines.h>
#include <WebCore/StyleComputedStyle+GettersInlines.h>
#include <WebCore/ScrollAnimator.h>
#include <WebCore/ScrollableArea.h>
#include <WebCore/Timer.h>
#include <WebCore/UserGestureIndicator.h>
#include <WebCore/VisiblePosition.h>
#include <WebCore/VisibleSelection.h>
#include <WebCore/VisibleUnits.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/RefCountedAndCanMakeWeakPtr.h>
#include <wtf/TZoneMallocInlines.h>

namespace WebKit {
using namespace WebCore;

namespace {

// How a flicked page slows down, in pixels per second squared. Measured
// against Edge: a flick of 2,000 pixels a second glides about 900 pixels.
constexpr float kDeceleration = 2300;
constexpr float kFastestFlick = 8000;
constexpr double kLargestZoom = 5;

class TouchPage final : public RefCountedAndCanMakeWeakPtr<TouchPage> {
    WTF_MAKE_TZONE_ALLOCATED_INLINE(TouchPage);
public:
    static Ref<TouchPage> create(WebPage& page) { return adoptRef(*new TouchPage(page)); }

    uint8_t pointer(uint8_t phase, PointerID, bool primary, FloatPoint, OptionSet<WebEventModifier>);
    void scroll(uint8_t phase, FloatPoint, FloatSize delta, FloatSize velocity);
    void zoom(double factor, FloatPoint center);
    bool select(uint8_t phase, FloatPoint);

private:
    explicit TouchPage(WebPage& page)
        : m_page(page)
        , m_timer(*this, &TouchPage::glide)
    {
    }

    struct Scroller {
        WeakPtr<ScrollableArea> area;
        bool isMainFrame { false };
    };
    Vector<Scroller> scrollers(Node*) const;
    HitTestResult hit(FloatPoint, bool insideControls) const;
    bool moves(const Scroller&, FloatSize) const;
    bool scrolls(const Scroller&, ScrollEventAxis) const;
    float pageScale() const { return m_page && m_page->corePage() ? m_page->corePage()->pageScaleFactor() : 1; }
    void moveBy(FloatSize);
    void glide();
    void endScroll();
    void settle(FloatSize velocity);

    WeakPtr<WebPage> m_page;
    Timer m_timer;
    Vector<Scroller> m_chain;
    Scroller m_scroller;
    bool m_latched { false };
    FloatPoint m_position;
    FloatPoint m_glideStart;
    FloatSize m_velocity;
    MonotonicTime m_glideTime;
    FloatPoint m_last;
    Vector<WebPlatformTouchPoint> m_contacts;
    bool dispatchTouch(LocalFrame&, uint8_t phase, PointerID, FloatPoint, OptionSet<WebEventModifier>);
    VisibleSelection m_word;
};

HashMap<PageIdentifier, Ref<TouchPage>>& touchPages()
{
    static NeverDestroyed<HashMap<PageIdentifier, Ref<TouchPage>>> pages;
    return pages;
}

// Null for a page that is closed. The caller keeps what it gets: the page may
// close itself in one of its own handlers.
RefPtr<TouchPage> touchPage(WebPage& page)
{
    if (!page.corePage())
        return nullptr;
    return touchPages().ensure(page.identifier(), [&] { return TouchPage::create(page); }).iterator->value.ptr();
}

HitTestResult TouchPage::hit(FloatPoint point, bool insideControls) const
{
    RefPtr frame = m_page ? m_page->localMainFrame() : nullptr;
    RefPtr view = frame ? frame->view() : nullptr;
    if (!view)
        return HitTestResult { };
    OptionSet<HitTestRequest::Type> type { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::Active, HitTestRequest::Type::AllowChildFrameContent };
    if (!insideControls)
        type.add(HitTestRequest::Type::DisallowUserAgentShadowContent);
    return frame->eventHandler().hitTestResultAtPoint(LayoutPoint { view->windowToContents(flooredIntPoint(point)) }, type);
}

// From the innermost box to the page, through the frames.
auto TouchPage::scrollers(Node* node) const -> Vector<Scroller>
{
    Vector<Scroller> result;
    for (RefPtr current = node; current; ) {
        CheckedPtr<RenderObject> renderer = current->renderer();
        for (RefPtr parent = current; !renderer && parent; parent = parent->parentInComposedTree())
            renderer = parent->renderer();
        for (; renderer && !renderer->isRenderView(); renderer = renderer->containingBlock()) {
            CheckedPtr box = dynamicDowncast<RenderBox>(*renderer);
            if (!box || !box->canBeScrolledAndHasScrollableArea())
                continue;
            if (CheckedPtr area = box->layer() ? box->layer()->scrollableArea() : nullptr)
                result.append({ *area, false });
        }
        Ref document = current->document();
        RefPtr frame = document->frame();
        if (!frame || !frame->view())
            break;
        result.append({ *frame->view(), frame->isMainFrame() });
        current = document->ownerElement();
    }
    return result;
}

bool TouchPage::scrolls(const Scroller& scroller, ScrollEventAxis axis) const
{
    CheckedPtr area = scroller.area.get();
    if (!area)
        return false;
    auto range = area->maximumScrollPosition() - area->minimumScrollPosition();
    // A zoomed page moves in the window even where its own overflow is hidden.
    bool zoomed = scroller.isMainFrame && pageScale() > 1;
    if (axis == ScrollEventAxis::Horizontal)
        return range.width() > 0 && (zoomed || area->allowsHorizontalScrolling());
    return range.height() > 0 && (zoomed || area->allowsVerticalScrolling());
}

// delta is the way the content's position goes: downwards when the finger goes up.
bool TouchPage::moves(const Scroller& scroller, FloatSize delta) const
{
    CheckedPtr area = scroller.area.get();
    if (!area)
        return false;
    auto position = area->scrollPosition();
    if (std::abs(delta.width()) > std::abs(delta.height()))
        return scrolls(scroller, ScrollEventAxis::Horizontal) && (delta.width() > 0 ? position.x() < area->maximumScrollPosition().x() : position.x() > area->minimumScrollPosition().x());
    return scrolls(scroller, ScrollEventAxis::Vertical) && (delta.height() > 0 ? position.y() < area->maximumScrollPosition().y() : position.y() > area->minimumScrollPosition().y());
}

// WM_POINTER reports one contact at a time. WebCore uses the complete
// snapshot to keep touches and targetTouches, including stationary fingers.
bool TouchPage::dispatchTouch(LocalFrame& frame, uint8_t phase, PointerID id, FloatPoint point, OptionSet<WebEventModifier> modifiers)
{
    using namespace SummitTouch;
    using State = WebPlatformTouchPoint::State;
    RefPtr view = frame.view();
    if (!view)
        return false;
    auto index = m_contacts.findIf([&](auto& contact) { return contact.id() == id; });
    if (phase != Began && index == notFound)
        return false;

    auto screen = view->contentsToScreen(IntRect { view->windowToContents(flooredIntPoint(point)), IntSize { } }).location();
    auto state = phase == Began ? State::Pressed : phase == Moved ? State::Moved : phase == Ended ? State::Released : State::Cancelled;
    WebPlatformTouchPoint changed { static_cast<uint32_t>(id), state, DoublePoint { screen }, DoublePoint { point.x(), point.y() }, DoubleSize { 1, 1 }, 0, phase == Ended || phase == Cancelled ? 0.f : 0.5f };
    if (index == notFound) {
        index = m_contacts.size();
        m_contacts.append(changed);
    } else
        m_contacts[index] = changed;
    WebTouchEventData data;
    data.touchPoints = m_contacts;
    if (phase == Ended || phase == Cancelled)
        m_contacts.removeAt(index);
    else
        m_contacts[index] = WebPlatformTouchPoint { changed.id(), State::Stationary, changed.screenPosition(), changed.position(), changed.radius(), 0, changed.force() };

    auto type = phase == Began ? WebEventType::TouchStart : phase == Moved ? WebEventType::TouchMove : phase == Ended ? WebEventType::TouchEnd : WebEventType::TouchCancel;
    Ref event = WebTouchEvent::create({ type, modifiers, MonotonicTime::now() }, WTF::move(data));
    return frame.eventHandler().handleTouchEvent(platform(event.get())).value_or(false);
}

uint8_t TouchPage::pointer(uint8_t phase, PointerID id, bool primary, FloatPoint point, OptionSet<WebEventModifier> modifiers)
{
    using namespace SummitTouch;
    RefPtr page = m_page ? m_page->corePage() : nullptr;
    RefPtr mainFrame = page ? m_page->localMainFrame() : nullptr;
    if (!page || !mainFrame || !mainFrame->view())
        return 0;
    auto& controller = page->pointerCaptureController();

    uint8_t answer = 0;
    if (phase == Began) {
        if (primary) {
            controller.forgetTouchesSummit();
            m_contacts.clear();
            if (m_timer.isActive()) {
                endScroll();
                answer |= StoppedFling;
            }
        }
        m_last = point;
    }

    auto documentPoint = mainFrame->view()->windowToContents(flooredIntPoint(point));
    if (phase == Cancelled) {
        controller.cancelPointer(id, documentPoint);
        dispatchTouch(*mainFrame, phase, id, point, modifiers);
        return 0;
    }

    auto result = hit(point, false);
    RefPtr target = result.targetElement();
    if (phase == Began && target) {
        auto inside = hit(point, true);
        RefPtr node = inside.innerNode();
        for (RefPtr element = target; element; element = element->parentElementInComposedTree()) {
            if (RefPtr html = dynamicDowncast<HTMLElement>(*element); html && html->draggable()) {
                answer |= Draggable;
                break;
            }
        }
        if (inside.scrollbar())
            answer |= MouseNow;
        bool x = true, y = true;
        CheckedPtr<RenderObject> renderer = target->renderer();
        for (RefPtr parent = target; !renderer && parent; parent = parent->parentElementInComposedTree())
            renderer = parent->renderer();
        bool zoom = true;
        if (renderer) {
            auto action = renderer->style().usedTouchAction();
            if (action.isNone())
                x = y = zoom = false;
            else if (auto set = action.tryEnumSet()) {
                x = set->contains(Style::TouchActionValue::PanX);
                y = set->contains(Style::TouchActionValue::PanY);
                zoom = set->contains(Style::TouchActionValue::PinchZoom);
            }
        }
        // A slider keeps the way it slides.
        RefPtr input = dynamicDowncast<HTMLInputElement>(*target);
        if (!input && node)
            input = dynamicDowncast<HTMLInputElement>(node->shadowHost());
        if (input && input->isRangeControl()) {
            if (CheckedPtr box = input->renderBox(); box && box->borderBoxHeight() > box->borderBoxWidth())
                y = false;
            else
                x = false;
        }
        bool scrollsX = false, scrollsY = false;
        for (auto& scroller : scrollers(node ? node.get() : target.get())) {
            scrollsX = scrollsX || scrolls(scroller, ScrollEventAxis::Horizontal);
            scrollsY = scrollsY || scrolls(scroller, ScrollEventAxis::Vertical);
        }
        answer |= (x && scrollsX ? PanX : 0) | (y && scrollsY ? PanY : 0) | (zoom ? Zoom : 0);
    }

    RefPtr document = target ? &target->document() : nullptr;
    if (RefPtr captured = controller.touchTargetSummit(id)) {
        target = captured;
        document = &target->document();
    }
    if (!target || !document) {
        if (phase != Began && dispatchTouch(*mainFrame, phase, id, point, modifiers))
            answer |= TouchPrevented;
        return answer;
    }

    std::optional<UserGestureIndicator> gesture;
    if (phase == Ended)
        gesture.emplace(IsProcessingUserGesture::Yes, document.get());

    auto type = phase == Began ? PlatformEvent::Type::MousePressed : phase == Ended ? PlatformEvent::Type::MouseReleased : PlatformEvent::Type::MouseMoved;
    DoublePoint position { point.x(), point.y() };
    auto onScreen = mainFrame->view()->contentsToScreen(IntRect { documentPoint, IntSize { } }).location();
    PlatformMouseEvent event { position, DoublePoint { onScreen }, MouseButton::Left, type, 0, platform(modifiers), MonotonicTime::now(), phase == Ended ? 0. : 0.5, SyntheticClickType::NoTap, MouseEventInputSource::Touch, id, { point.x() - m_last.x(), point.y() - m_last.y() } };
    event.setButtons(phase == Ended ? 0 : 1);
    m_last = point;
    auto& names = eventNames();
    Ref mouse = MouseEvent::create(phase == Began ? names.mousedownEvent : phase == Ended ? names.mouseupEvent : names.mousemoveEvent, document->windowProxy(), event, { }, { }, 0, nullptr);
    if (controller.dispatchTouchSummit(*target, mouse, id, primary) && phase == Began)
        answer |= Prevented;
    if (dispatchTouch(*mainFrame, phase, id, point, modifiers))
        answer |= TouchPrevented;
    return answer;
}

void TouchPage::moveBy(FloatSize delta)
{
    CheckedPtr area = m_scroller.area.get();
    if (!area)
        return;
    float scale = m_scroller.isMainFrame ? 1 : pageScale();
    m_position = (m_position + delta / scale).constrainedBetween(FloatPoint { area->minimumScrollPosition() }, FloatPoint { area->maximumScrollPosition() });
    if (m_position != area->scrollAnimator().currentPosition())
        area->scrollAnimator().setCurrentPosition(m_position, ScrollAnimator::NotifyScrollableArea::Yes);
}

void TouchPage::scroll(uint8_t phase, FloatPoint point, FloatSize delta, FloatSize velocity)
{
    using namespace SummitTouch;
    if (phase == Began) {
        endScroll();
        m_chain = scrollers(hit(point, true).innerNode());
        m_latched = false;
    }
    // The innermost box that can go this way has the whole gesture. Where
    // none can, a later move may find one.
    if (!m_latched && !delta.isZero()) {
        for (auto& scroller : m_chain) {
            CheckedPtr area = scroller.area.get();
            if (!area)
                continue;
            if (!moves(scroller, delta)) {
                if (area->shouldBlockScrollPropagation(delta) && (scrolls(scroller, ScrollEventAxis::Vertical) || scrolls(scroller, ScrollEventAxis::Horizontal))) {
                    m_chain.clear();
                    break;
                }
                continue;
            }
            m_scroller = scroller;
            m_latched = true;
            area->scrollAnimator().cancelAnimations();
            m_position = area->scrollPosition();
            m_chain.clear();
            break;
        }
    }
    if (m_latched && !delta.isZero())
        moveBy(delta);
    if (phase == Ended)
        settle(velocity);
    else if (phase == Cancelled)
        endScroll();
}

// The finger is gone: glide on, or to the place where the box snaps.
void TouchPage::settle(FloatSize velocity)
{
    CheckedPtr area = m_scroller.area.get();
    if (!m_latched || !area) {
        endScroll();
        return;
    }
    if (!scrolls(m_scroller, ScrollEventAxis::Horizontal))
        velocity.setWidth(0);
    if (!scrolls(m_scroller, ScrollEventAxis::Vertical))
        velocity.setHeight(0);
    if (float speed = velocity.diagonalLength(); speed > kFastestFlick)
        velocity.scale(kFastestFlick / speed);
    float speed = velocity.diagonalLength();
    auto distance = velocity * (speed / (2 * kDeceleration));

    auto& animator = area->scrollAnimator();
    if (animator.usesScrollSnap()) {
        auto offset = FloatPoint { area->scrollOffset() };
        auto end = (offset + distance).constrainedBetween(FloatPoint { }, FloatPoint { area->maximumScrollOffset() });
        auto snapped = animator.scrollOffsetAdjustedForSnapping(end, distance.isZero() ? ScrollSnapPointSelectionMethod::Closest : ScrollSnapPointSelectionMethod::Directional);
        if (snapped != end) {
            bool started = animator.scrollToPositionWithAnimation(area->scrollPositionFromOffset(roundedIntPoint(snapped)));
            if (!started)
                area->scrollDidEnd();
            m_scroller = { };
            m_latched = false;
            return;
        }
    }
    if (speed < 50) {
        endScroll();
        return;
    }
    m_velocity = velocity;
    m_glideStart = m_position;
    m_glideTime = MonotonicTime::now();
    m_timer.startRepeating(8_ms);
}

void TouchPage::glide()
{
    CheckedPtr area = m_scroller.area.get();
    if (!area) {
        endScroll();
        return;
    }
    float speed = m_velocity.diagonalLength();
    float length = speed / kDeceleration;
    float time = std::min<float>((MonotonicTime::now() - m_glideTime).seconds(), length);
    auto way = m_velocity * (time - time * time * kDeceleration / (2 * speed));
    float scale = m_scroller.isMainFrame ? 1 : pageScale();
    auto target = m_glideStart + way / scale;
    auto before = m_position;
    moveBy((target - m_position) * scale);
    if (time >= length || (time > 0.05 && before == m_position))
        endScroll();
}

void TouchPage::endScroll()
{
    m_timer.stop();
    if (CheckedPtr area = std::exchange(m_scroller, { }).area.get(); area && m_latched)
        area->scrollDidEnd();
    m_latched = false;
    m_chain.clear();
}

void TouchPage::zoom(double factor, FloatPoint center)
{
    RefPtr page = m_page ? m_page->corePage() : nullptr;
    RefPtr view = page ? m_page->localMainFrameView() : nullptr;
    if (!page || !view || !(factor > 0) || !std::isfinite(factor))
        return;
    double before = page->pageScaleFactor(), base = m_page->viewScaleFactor();
    double after = std::clamp(before * factor, base, base * kLargestZoom);
    if (after < base * 1.01)
        after = base;
    if (after == before)
        return;
    // The point between the fingers stays there. Scroll positions are in the
    // zoomed page's pixels, as the window's.
    double ratio = after / before;
    auto anchor = FloatPoint { view->scrollPosition() } + toFloatSize(center);
    IntPoint origin(std::lround(anchor.x() * ratio - center.x()), std::lround(anchor.y() * ratio - center.y()));
    m_page->scalePage(after / base, origin);
    if (m_latched && m_scroller.isMainFrame)
        m_position = view->scrollPosition();
}

// A long press selects the word under the finger. The finger can then go on
// to select more. False where there is no word.
bool TouchPage::select(uint8_t phase, FloatPoint point)
{
    using namespace SummitTouch;
    auto result = hit(point, true);
    RefPtr node = result.innerNode();
    RefPtr frame = node ? node->document().frame() : nullptr;
    if (!frame || !frame->view())
        return false;
    auto position = frame->visiblePositionForPoint(frame->view()->windowToContents(flooredIntPoint(point)));
    if (phase == Began) {
        m_word = { };
        if (!node->isTextNode() || !node->canStartSelection() || result.URLElement() || position.isNull())
            return false;
        VisibleSelection word { position };
        word.expandUsingGranularity(TextGranularity::WordGranularity);
        if (!word.isRange())
            return false;
        Ref event = Event::create(eventNames().selectstartEvent, Event::CanBubble::Yes, Event::IsCancelable::Yes);
        node->dispatchEvent(event);
        if (event->defaultPrevented() || !frame->view())
            return false;
        if (RefPtr page = m_page ? m_page->corePage() : nullptr)
            page->focusController().setFocusedFrame(frame.get());
        frame->selection().setSelection(word);
        m_word = word;
        return true;
    }
    if (!m_word.isRange() || position.isNull() || m_word.document() != &node->document())
        return false;
    if (position < m_word.visibleStart())
        frame->selection().setSelection(VisibleSelection { m_word.visibleEnd(), position });
    else if (m_word.visibleEnd() < position)
        frame->selection().setSelection(VisibleSelection { m_word.visibleStart(), position });
    else
        frame->selection().setSelection(m_word);
    return true;
}

} // namespace

void WebPage::touchPointerSummit(uint8_t phase, PointerID id, bool primary, FloatPoint point, OptionSet<WebEventModifier> modifiers, CompletionHandler<void(uint8_t)>&& completionHandler)
{
    Ref protectedThis { *this };
    RefPtr touch = touchPage(*this);
    completionHandler(touch && phase <= SummitTouch::kLastPhase ? touch->pointer(phase, id, primary, point, modifiers) : 0);
}

void WebPage::touchScrollSummit(uint8_t phase, FloatPoint point, FloatSize delta, FloatSize velocity, double zoomFactor, CompletionHandler<void()>&& completionHandler)
{
    Ref protectedThis { *this };
    if (RefPtr touch = touchPage(*this); touch && phase <= SummitTouch::kLastPhase) {
        touch->scroll(phase, point, delta, velocity);
        if (zoomFactor != 1)
            touch->zoom(zoomFactor, point);
    }
    completionHandler();
}

void WebPage::touchSelectSummit(uint8_t phase, FloatPoint point, CompletionHandler<void(bool)>&& completionHandler)
{
    Ref protectedThis { *this };
    RefPtr touch = touchPage(*this);
    completionHandler(touch && phase <= SummitTouch::kLastPhase && touch->select(phase, point));
}

void WebPage::touchDetachSummit()
{
    touchPages().remove(identifier());
}

} // namespace WebKit
