#include "Browser.h"
#include "PictureInPicture.h"
#include "Script.h"
#include "core/MediaControls.h"
#include <nlohmann/json.hpp>

// What plays behind the tab on show, as a card at the foot of the vertical
// tabs (#1044). docs/browser-ui.md, "Media and call cards".
namespace summit::win {
namespace {
constexpr ULONGLONG kHeard = 1000; // a message's short sound shows no card
constexpr int kCardHeight = 92;

double numberOf(const nlohmann::json& data, const char* name)
{
    const auto found = data.find(name);
    return found != data.end() && found->is_number() ? found->get<double>() : -1;
}
bool flagOf(const nlohmann::json& data, const char* name)
{
    const auto found = data.find(name);
    return found != data.end() && found->is_boolean() && found->get<bool>();
}
}

// The tab that began to play last, paused or not, and is not looked at.
Tab* Window::sideMediaTab() const
{
    if (!vertical() || app.profile.verticalTabsCollapsed || fullscreen || closing) return nullptr;
    Tab* found = nullptr;
    for (const auto& item : tabs) {
        const auto& media = item->media;
        if (!item->page || item->failed || item->lockedAway() || !media.heard || media.heard == media.dismissed || !(item->audible || media.known)) continue;
        if (GetTickCount64() - media.heard < kHeard) continue;
        if (!found || media.heard > found->media.heard) found = item.get();
    }
    return found && !onScreen(*found) && found != tab() && !found->popped ? found : nullptr;
}

int Window::sideMediaHeight() const { return sideMediaTab() ? px(kCardHeight) : 0; }

void Window::sideMediaAsk(Tab& item, const char* command)
{
    if (!item.page) return;
    // Only fixed command names enter the script. In a world of its own: the
    // system's controls note there which picture they have.
    const auto script = std::string("JSON.stringify(") + kSystemMediaControls + "(" + kMediaControls + ",'" + command + "',0,false))";
    askWorld(item, L"summit-card", script, [visit = item.visit](Tab& answered, std::optional<std::string> answer) {
        if (answered.visit != visit || !answer) return;
        const auto data = nlohmann::json::parse(*answer, nullptr, false);
        if (!data.is_object()) return;
        const auto text = [&](const char* name) {
            const auto found = data.find(name);
            return found != data.end() && found->is_string() ? wide(DisplayText(found->get<std::string>(), 200)) : std::wstring();
        };
        auto& media = answered.media;
        media.known = data.contains("volume");
        media.title = text("title");
        media.artist = text("artist");
        media.paused = media.known ? flagOf(data, "paused") : !answered.audible;
        media.video = flagOf(data, "video");
        media.steered = flagOf(data, "play") || flagOf(data, "pause");
        media.next = flagOf(data, "next");
        media.previous = flagOf(data, "previous");
        media.time = numberOf(data, "time");
        media.duration = numberOf(data, "duration");
        answered.window.sideMediaChanged();
    });
}

std::wstring Window::sideMediaLook() const
{
    const auto* item = sideMediaTab();
    if (!item) return {};
    const auto& media = item->media;
    return std::to_wstring(item->id) + (media.paused ? L"p" : L"") + (media.steered ? L"s" : L"") + (media.next ? L"n" : L"") + (media.previous ? L"b" : L"")
        + (media.video ? L"v" : L"") + (item->muted ? L"m" : L"") + media.title + L"|" + media.artist + L"|" + label(*item);
}

void Window::sideMediaWatch()
{
    if (!sideMediaTicks && vertical() && std::ranges::any_of(tabs, [](const auto& item) { return item->audible; }))
        sideMediaTicks = SetTimer(hwnd, sideMediaTimer, 1000, nullptr) != 0;
}

// Laid out anew only when it comes, goes or has other buttons or words.
void Window::sideMediaChanged()
{
    if (closing) return;
    sideMediaWatch();
    if (sideMediaLook() != sideMediaShown) {
        layout();
        invalidate();
    } else if (!IsRectEmpty(&sideMediaRect)) InvalidateRect(hwnd, &sideMediaRect, FALSE);
}

// Once a second while something plays behind the tab on show.
void Window::sideMediaTick()
{
    if (minimized || closing) return;
    bool waits = false;
    for (const auto& item : tabs) waits = waits || (item->audible && GetTickCount64() - item->media.heard < 2 * kHeard);
    auto* item = sideMediaTab();
    if (item && !item->media.paused) sideMediaAsk(*item);
    else if (!waits) {
        KillTimer(hwnd, sideMediaTimer);
        sideMediaTicks = false;
    }
    sideMediaChanged();
}

void Window::layoutSideMedia(RECT area, const std::function<void(Button)>& place)
{
    const bool was = !sideMediaShown.empty();
    sideMediaShown = sideMediaLook();
    sideMediaRect = {};
    sideMediaWatch();
    auto* item = sideMediaTab();
    if (IsRectEmpty(&area) || !item) return;
    if (!was) sideMediaAsk(*item);
    const auto& media = item->media;
    sideMediaRect = { area.left + px(8), area.top + px(4), area.right - px(7), area.bottom - px(4) };
    const auto& card = sideMediaRect;
    sideMediaTexts.clear();
    const auto add = [&](unsigned id, RECT rect, const wchar_t* glyph, std::wstring text) {
        sideMediaTexts.push_back(std::move(text));
        place({ id, rect, glyph, sideMediaTexts.back().c_str() });
    };
    const auto title = media.title.empty() ? label(*item) : media.title;
    add(MediaCard, { card.left, card.top, card.right - px(30), card.top + px(44) }, nullptr, L"Show tab: " + title);
    const int size = px(30), top = card.bottom - px(4) - size;
    int x = card.left + px(4);
    const auto next = [&](unsigned id, const wchar_t* glyph, std::wstring text) {
        add(id, { x, top, x + size, top + size }, glyph, std::move(text));
        x += size + px(2);
    };
    if (media.previous) next(MediaCardPrevious, L"\uE892", L"Previous track");
    if (media.steered || media.known) next(MediaCardPlay, media.paused ? L"\uE768" : L"\uE769", media.paused ? L"Play" : L"Pause");
    if (media.next) next(MediaCardNext, L"\uE893", L"Next track");
    next(MediaCardMute, item->muted ? L"\uE74F" : L"\uE767", item->muted ? L"Unmute tab" : L"Mute tab");
    if (media.video) next(MediaCardPicture, L"\uE8A7", L"Picture in Picture");
    add(MediaCardClose, { card.right - px(30), card.top + px(4), card.right - px(4), card.top + px(30) }, L"\uE711", L"Hide until it plays again");
}

void Window::paintSideMedia(const Painter& paint, const Colors& color)
{
    auto* item = sideMediaTab();
    if (IsRectEmpty(&sideMediaRect) || !item) return;
    const auto& card = sideMediaRect;
    const auto& media = item->media;
    const auto behind = highContrast ? color.strip : hover == MediaCard ? mix(color.bar, color.ink, 6) : color.bar;
    paint.fill(card, highContrast ? color.ink : behind, px(8));
    if (highContrast) paint.fill({ card.left + px(1), card.top + px(1), card.right - px(1), card.bottom - px(1) }, behind, px(7));
    const int side = px(16);
    if (auto picture = icon(*item, side)) paint.icon(picture, side, card.left + px(10), card.top + px(14));
    else paint.text({ card.left + px(8), card.top + px(12), card.left + px(28), card.top + px(32) }, icons, color.soft, L"\uE80F"); // as its tab
    const int left = card.left + px(34), right = card.right - px(32);
    const auto title = media.title.empty() ? label(*item) : media.title;
    const auto below = media.title.empty() || media.artist.empty() ? wide(AddressHost(item->record.url)) : media.artist;
    paint.text({ left, card.top + px(5), right, card.top + px(24) }, smallFont, color.ink, title.c_str(), DT_LEFT);
    paint.text({ left, card.top + px(23), right, card.top + px(41) }, smallFont, color.soft, below.c_str(), DT_LEFT);
    // A stream that is live has no end.
    if (media.duration <= 0 || media.time < 0) return;
    const RECT line { card.left + px(10), card.top + px(44), card.right - px(10), card.top + px(47) };
    paint.fill(line, mix(behind, color.ink, 25));
    paint.fill({ line.left, line.top, line.left + LONG((line.right - line.left) * std::clamp(media.time / media.duration, 0., 1.)), line.bottom }, color.accent);
}

void Window::sideMediaCommand(unsigned id)
{
    auto* item = sideMediaTab();
    if (!item) return;
    switch (id) {
    case MediaCard: selectTab(item->id); break;
    case MediaCardPrevious: sideMediaAsk(*item, "previous"); break;
    case MediaCardPlay: sideMediaAsk(*item, item->media.paused ? "play" : "pause"); break;
    case MediaCardNext: sideMediaAsk(*item, "next"); break;
    case MediaCardMute: mute(*item, !item->muted); break;
    case MediaCardPicture:
        // The page must be on screen to go.
        selectTab(item->id);
        app.pip->toggle(*item);
        break;
    case MediaCardClose:
        item->media.dismissed = item->media.heard;
        if (focusKey == MediaCardClose) focusKey = NewTab;
        layout();
        invalidate();
        break;
    }
}
}
