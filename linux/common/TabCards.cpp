// Summit for Linux: tab cards and the tab switcher (#713, #714); see
// TabCards.h.
#include "TabCards.h"

#include "Look.h"
#include "TaskManager.h"
#include "core/Address.h"
#include "core/EnergySaver.h"
#include "core/Shortcuts.h"

#include <glib.h>
#include <wpe/webkit.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace summit::desktop {

namespace {

constexpr int64_t kSecond = G_USEC_PER_SEC;

// The picture's top left part of the card's shape, averaged down: BGRA
// premultiplied, as the engine gives it. Off the main loop.
std::shared_ptr<Icon> ScaledPicture(const uint8_t* pixels, size_t size, int width, int height, int stride)
{
    if (width < 16 || height < 16 || stride < width * 4 || size < static_cast<size_t>(stride) * height)
        return nullptr;
    const double scale = std::max(1.0, static_cast<double>(width) / TabCards::kPictureWidth);
    auto picture = std::make_shared<Icon>();
    picture->width = std::min(TabCards::kPictureWidth, static_cast<int>(width / scale));
    picture->height = std::min(TabCards::kPictureHeight, static_cast<int>(height / scale));
    picture->stride = picture->width * 4;
    picture->pixels.resize(static_cast<size_t>(picture->stride) * picture->height);
    std::vector<uint32_t> sums(static_cast<size_t>(picture->width) * 4);
    std::vector<int> columns(picture->width + 1);
    for (int x = 0; x <= picture->width; ++x)
        columns[x] = std::min(width, static_cast<int>(x * scale));
    for (int y = 0; y < picture->height; ++y) {
        const int top = static_cast<int>(y * scale), bottom = std::clamp(static_cast<int>((y + 1) * scale), top + 1, height);
        std::fill(sums.begin(), sums.end(), 0);
        for (int row = top; row < bottom; ++row) {
            const uint8_t* line = pixels + static_cast<size_t>(row) * stride;
            for (int x = 0; x < picture->width; ++x)
                for (int column = columns[x]; column < std::max(columns[x] + 1, columns[x + 1]); ++column)
                    for (int channel = 0; channel < 4; ++channel)
                        sums[x * 4 + channel] += line[column * 4 + channel];
        }
        uint8_t* out = &picture->pixels[static_cast<size_t>(y) * picture->stride];
        for (int x = 0; x < picture->width; ++x) {
            const uint32_t count = static_cast<uint32_t>(bottom - top) * std::max(1, columns[x + 1] - columns[x]);
            for (int channel = 0; channel < 4; ++channel)
                out[x * 4 + channel] = static_cast<uint8_t>(sums[x * 4 + channel] / count);
        }
    }
    return picture;
}

// "4:05", "1:02:03".
std::string PlayedText(double seconds)
{
    const auto whole = static_cast<long long>(seconds);
    char text[40];
    if (whole >= 3600)
        g_snprintf(text, sizeof text, "%lld:%02lld:%02lld", whole / 3600, whole / 60 % 60, whole % 60);
    else
        g_snprintf(text, sizeof text, "%lld:%02lld", whole / 60, whole % 60);
    return text;
}

} // namespace

TabCards::~TabCards()
{
    if (fWatchSource)
        g_source_remove(fWatchSource);
}

Tab* TabCards::find(uint64_t id) const
{
    for (const auto& window : fBrowser.windows())
        if (Tab* tab = window->find(id); tab && !tab->mirror())
            return tab;
    return nullptr;
}

void TabCards::changed(Tab& tab)
{
    if (auto* delegate = tab.window().delegate())
        delegate->tabCardChanged(tab);
}

bool TabCards::allowed(const Tab& tab) const
{
    const auto& prefs = fBrowser.profile().tabPreferences;
    return !tab.unrecorded() && !tab.isTor() && (prefs.hoverCards || prefs.switcherCards || prefs.shareAcrossWindows);
}

TabCard TabCards::card(const Tab& tab) const
{
    TabCard card;
    card.tab = tab.id();
    card.title = tab.displayTitle();
    card.address = summit::DisplayAddress(tab.url());
    if (card.title.empty())
        card.title = card.address.empty() ? "New Tab" : card.address;
    card.pinned = tab.pinned();
    card.muted = tab.muted();
    card.canPin = !tab.offTheRecord() && tab.window().type() == "normal";
    if (auto picture = fPictures.find(tab.id()); picture != fPictures.end() && picture->second.url == tab.url() && allowed(tab))
        card.picture = picture->second.image;
    card.pictured = card.picture || (allowed(tab) && tab.view() && !tab.loading() && !tab.crashed() && !tab.url().empty());

    const auto plays = fBrowser.look().playing(tab);
    card.media = plays.any;
    card.paused = plays.paused;
    card.seekable = plays.seekable;
    if (plays.time >= 0 && plays.duration > 0) {
        card.time = std::min(plays.time, plays.duration);
        card.duration = plays.duration;
        card.played = PlayedText(card.time) + " / " + PlayedText(card.duration);
    }

    std::vector<std::string> state;
    if (tab.unloaded() && !tab.url().empty())
        state.push_back("Unloaded");
    if (tab.capture(Capture::Camera) == WEBKIT_MEDIA_CAPTURE_STATE_ACTIVE)
        state.push_back("Uses the camera");
    else if (tab.capture(Capture::Microphone) == WEBKIT_MEDIA_CAPTURE_STATE_ACTIVE)
        state.push_back("Uses the microphone");
    else if (tab.capture(Capture::Display) == WEBKIT_MEDIA_CAPTURE_STATE_ACTIVE)
        state.push_back("Shares the screen");
    if (tab.playingAudio())
        state.push_back(tab.muted() ? "Playing, muted" : "Playing sound");
    else if (tab.muted())
        state.push_back("Muted");
    if (const int pid = taskmanager::WebProcessOf(tab)) {
        if (auto memory = fMemory.find(pid); memory != fMemory.end() && memory->second.bytes > 0) {
            int sharing = 0;
            for (const auto& window : fBrowser.windows())
                for (const auto& other : window->tabs())
                    if (other.get() != &tab && taskmanager::WebProcessOf(*other) == pid)
                        ++sharing;
            state.push_back("Memory: " + summit::energy::MemoryText(memory->second.bytes)
                + (sharing ? " with " + std::to_string(sharing) + (sharing == 1 ? " other tab" : " other tabs") : ""));
        }
    }
    for (const auto& part : state)
        card.state += (card.state.empty() ? "" : " · ") + part;
    return card;
}

void TabCards::refresh(Tab& tab, bool picture, bool memory)
{
    if (picture && allowed(tab))
        takePicture(tab);
    if (memory)
        readMemory(tab);
}

void TabCards::watch(uint64_t id)
{
    fWatched = id;
    fBrowser.look().watch(id);
    if (!id || fWatchSource)
        return;
    fWatchSource = g_timeout_add_seconds(2, [](gpointer data) -> gboolean {
        auto* self = static_cast<TabCards*>(data);
        Tab* tab = self->fWatched ? self->find(self->fWatched) : nullptr;
        if (!tab) {
            self->fWatchSource = 0;
            return G_SOURCE_REMOVE;
        }
        self->readMemory(*tab);
        return G_SOURCE_CONTINUE;
    }, this);
}

void TabCards::takePicture(Tab& tab)
{
    if (!tab.view() || tab.loading() || tab.crashed() || tab.url().empty())
        return;
    auto& picture = fPictures[tab.id()];
    const int64_t now = g_get_monotonic_time();
    const bool same = picture.url == tab.url();
    // One at a time, and a new one only after a while.
    if (same && ((picture.asked > picture.taken && now - picture.asked < 5 * kSecond) || (picture.image && now - picture.taken < 5 * kSecond)))
        return;
    if (!same)
        picture = { };
    picture.url = tab.url();
    picture.asked = now;
    struct Ask {
        TabCards* cards;
        uint64_t tab;
        std::string url;
        std::shared_ptr<Icon> scaled;
    };
    webkit_web_view_get_snapshot(tab.view(), WEBKIT_SNAPSHOT_REGION_VISIBLE, WEBKIT_SNAPSHOT_OPTIONS_NONE, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Ask> ask(static_cast<Ask*>(data));
            WebKitImage* image = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (!image)
                return;
            // Scaled in a thread; the full picture goes with the task.
            GTask* task = g_task_new(image, nullptr, [](GObject*, GAsyncResult* result, gpointer) {
                auto* ask = static_cast<Ask*>(g_task_get_task_data(G_TASK(result)));
                if (ask->scaled)
                    ask->cards->pictureTaken(ask->tab, ask->url, std::move(ask->scaled));
            }, nullptr);
            g_task_set_task_data(task, ask.release(), [](gpointer data) { delete static_cast<Ask*>(data); });
            g_task_run_in_thread(task, [](GTask* task, gpointer source, gpointer data, GCancellable*) {
                auto* image = static_cast<WebKitImage*>(source);
                gsize size = 0;
                const auto* pixels = static_cast<const uint8_t*>(g_bytes_get_data(webkit_image_as_bytes(image), &size));
                if (pixels)
                    static_cast<Ask*>(data)->scaled = ScaledPicture(pixels, size, webkit_image_get_width(image), webkit_image_get_height(image),
                        static_cast<int>(webkit_image_get_stride(image)));
                g_task_return_boolean(task, TRUE);
            });
            g_object_unref(task);
            g_object_unref(image);
        }, new Ask { this, tab.id(), tab.url(), nullptr });
}

void TabCards::pictureTaken(uint64_t id, const std::string& url, std::shared_ptr<const Icon> image)
{
    Tab* tab = find(id);
    auto found = fPictures.find(id);
    // The page went elsewhere meanwhile, or the pictures were forgotten.
    if (!tab || found == fPictures.end() || found->second.url != url || tab->url() != url || !allowed(*tab))
        return;
    fBrowser.updatePictures(*tab, image.get());
    found->second.image = std::move(image);
    found->second.taken = g_get_monotonic_time();
    // Those of closed tabs, then the oldest.
    std::erase_if(fPictures, [&](const auto& entry) { return !find(entry.first); });
    size_t bytes = 0;
    for (const auto& entry : fPictures)
        bytes += entry.second.image ? entry.second.image->pixels.size() : 0;
    while (bytes > kPictureBudget) {
        auto oldest = std::min_element(fPictures.begin(), fPictures.end(), [](const auto& a, const auto& b) { return a.second.taken < b.second.taken; });
        bytes -= oldest->second.image ? oldest->second.image->pixels.size() : 0;
        fPictures.erase(oldest);
    }
    changed(*tab);
}

void TabCards::readMemory(Tab& tab)
{
    const int pid = taskmanager::WebProcessOf(tab);
    if (pid <= 0)
        return;
    const int64_t now = g_get_monotonic_time();
    // Those not looked at for a minute: a process may be gone, its number new.
    std::erase_if(fMemory, [&](const auto& entry) { return !entry.second.reading && now - entry.second.read > 60 * kSecond; });
    auto& memory = fMemory[pid];
    if (memory.reading || (memory.bytes && now - memory.read < kSecond))
        return;
    memory.reading = true;
    struct Read {
        TabCards* cards;
        uint64_t tab;
        int pid;
        int64_t bytes;
    };
    // The kernel adds up every mapping of the process: not in the main loop.
    GTask* task = g_task_new(nullptr, nullptr, [](GObject*, GAsyncResult* result, gpointer) {
        auto* read = static_cast<Read*>(g_task_get_task_data(G_TASK(result)));
        read->cards->fMemory[read->pid] = { read->bytes, g_get_monotonic_time(), false };
        if (Tab* tab = read->cards->find(read->tab))
            changed(*tab);
    }, nullptr);
    g_task_set_task_data(task, new Read { this, tab.id(), pid, 0 }, [](gpointer data) { delete static_cast<Read*>(data); });
    g_task_run_in_thread(task, [](GTask* task, gpointer, gpointer data, GCancellable*) {
        auto* read = static_cast<Read*>(data);
        read->bytes = taskmanager::ProportionalBytes(read->pid);
        g_task_return_boolean(task, TRUE);
    });
    g_object_unref(task);
}

// ---------------------------------------------------------------- the switcher (#714)

// The tabs Ctrl+Tab goes through from the selected one on: the most recently
// used first, or in the strip's order.
std::vector<uint64_t> Window::cycleIDs() const
{
    auto ids = recentIDs();
    if (fBrowser->fProfile.recentTabOrder || !fSelected)
        return ids;
    ids.clear();
    // Of the space on show (#685).
    for (const Tab* tab : stripTabs())
        ids.push_back(tab->fId);
    std::rotate(ids.begin(), std::find(ids.begin(), ids.end(), fSelected->fId), ids.end());
    return ids;
}

bool Window::cyclesTabs(bool reverse) const
{
    if (fTabCycle.Active())
        return true;
    if (!fBrowser->fProfile.recentTabOrder && !(fBrowser->fProfile.tabPreferences.switcherCards && fType == "normal"))
        return false;
    const auto command = summit::shortcuts::CommandWith(fBrowser->fProfile.shortcuts, reverse ? "Mod+Shift+Tab" : "Mod+Tab");
    return command.empty() || command == "next-tab" || command == "previous-tab";
}

bool Window::cycleTab(bool reverse)
{
    if (!cyclesTabs(reverse))
        return false;
    const bool cards = fBrowser->fProfile.tabPreferences.switcherCards && fType == "normal";
    fTabCycle.Step(cycleIDs(), reverse);
    if (!cards || fTabCycle.Order().size() < 2)
        return true;
    if (fSwitcherShown)
        switcherChanged();
    else if (!fSwitcherSource) {
        // A quick press shows none.
        fSwitcherSource = g_timeout_add(TabCards::kSwitcherDelay, [](gpointer id) -> gboolean {
            for (const auto& window : Browser::shared().windows()) {
                if (window->id() != GPOINTER_TO_SIZE(id))
                    continue;
                window->fSwitcherSource = 0;
                if (window->fTabCycle.Active()) {
                    window->fSwitcherShown = true;
                    window->switcherChanged();
                }
                break;
            }
            return G_SOURCE_REMOVE;
        }, GSIZE_TO_POINTER(fId));
    }
    return true;
}

bool Window::endCycle(bool cancel)
{
    if (fSwitcherSource)
        g_source_remove(std::exchange(fSwitcherSource, 0));
    if (!fTabCycle.Active())
        return false;
    Tab* tab = nullptr;
    if (cancel)
        fTabCycle.Cancel();
    else
        tab = find(fTabCycle.Finish(cycleIDs()));
    if (std::exchange(fSwitcherShown, false))
        switcherChanged();
    if (tab)
        select(*tab);
    return true;
}

void Window::pickInSwitcher(uint64_t id)
{
    endCycle(true);
    if (Tab* tab = find(id))
        select(*tab);
}

void Window::switcherChanged()
{
    if (fDelegate)
        fDelegate->tabSwitcherChanged();
}

std::vector<TabCard> Window::switcherCards(size_t limit, size_t& current, size_t& first, size_t& total) const
{
    std::vector<TabCard> cards;
    current = first = total = 0;
    if (!fSwitcherShown || !limit)
        return cards;
    std::vector<Tab*> tabs;
    for (uint64_t id : fTabCycle.Order())
        if (Tab* tab = find(id)) {
            if (id == fTabCycle.Current())
                current = tabs.size();
            tabs.push_back(tab);
        }
    total = tabs.size();
    first = current / limit * limit;
    for (size_t i = first; i < std::min(total, first + limit); ++i) {
        fBrowser->tabCards().refresh(*tabs[i], true, false);
        cards.push_back(fBrowser->tabCards().card(*tabs[i]));
    }
    current -= first;
    return cards;
}

} // namespace summit::desktop
