#include "PagePictures.h"

#include "Browser.h"
#include "WorldScripts.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <fstream>
#include <zlib.h>

namespace summit::desktop {

namespace capture = summit::pagecapture;

namespace {

using SnapshotFunction = void (*)(WebKitWebView*, const guint8* pixels, int width, int height, int stride, gpointer);
using TakeSnapshot = void (*)(WebKitWebView*, int x, int y, int width, int height, SnapshotFunction, gpointer);

// The engine's own call for a part of the page (null: an engine without it).
TakeSnapshot PartOfPage()
{
    static const auto function = reinterpret_cast<TakeSnapshot>(dlsym(RTLD_DEFAULT, "webkit_summit_web_view_take_snapshot"));
    return function;
}

void Chunk(std::string& out, const char* type, const uint8_t* data, size_t size)
{
    auto number = [&out](uint32_t value) {
        for (int shift : { 24, 16, 8, 0 })
            out += static_cast<char>(value >> shift);
    };
    number(static_cast<uint32_t>(size));
    const size_t start = out.size();
    out.append(type, 4);
    out.append(reinterpret_cast<const char*>(data), size);
    number(crc32(0, reinterpret_cast<const Bytef*>(out.data()) + start, static_cast<uInt>(size + 4)));
}

// Premultiplied BGRA rows without gaps to an opaque PNG, with nothing in it
// but the picture. Row by row: a page can be 400 MB.
std::string Png(const std::vector<uint8_t>& pixels, int width, int height)
{
    std::string out("\x89PNG\r\n\x1a\n", 8);
    uint8_t header[13] = {};
    for (int i = 0; i < 4; ++i) {
        header[i] = static_cast<uint8_t>(width >> (24 - 8 * i));
        header[4 + i] = static_cast<uint8_t>(height >> (24 - 8 * i));
    }
    header[8] = 8; // bits
    header[9] = 2; // RGB
    Chunk(out, "IHDR", header, sizeof(header));
    z_stream stream {};
    if (deflateInit(&stream, 5) != Z_OK)
        return {};
    const size_t bytes = static_cast<size_t>(width) * 3;
    std::vector<uint8_t> above(bytes), row(bytes), line(bytes + 1), packed(256 * 1024);
    stream.next_out = packed.data();
    stream.avail_out = static_cast<uInt>(packed.size());
    auto flush = [&] {
        Chunk(out, "IDAT", packed.data(), packed.size() - stream.avail_out);
        stream.next_out = packed.data();
        stream.avail_out = static_cast<uInt>(packed.size());
    };
    for (int y = 0; y < height; ++y) {
        const uint8_t* in = pixels.data() + static_cast<size_t>(y) * width * 4;
        for (int x = 0; x < width; ++x, in += 4) {
            const int white = 255 - in[3];
            for (int c = 0; c < 3; ++c)
                row[static_cast<size_t>(x) * 3 + c] = static_cast<uint8_t>(std::min(255, in[2 - c] + white));
        }
        line[0] = 2; // the difference to the row above
        for (size_t i = 0; i < bytes; ++i)
            line[i + 1] = static_cast<uint8_t>(row[i] - above[i]);
        std::swap(row, above);
        stream.next_in = line.data();
        stream.avail_in = static_cast<uInt>(line.size());
        while (stream.avail_in) {
            deflate(&stream, Z_NO_FLUSH);
            if (!stream.avail_out)
                flush();
        }
    }
    while (deflate(&stream, Z_FINISH) != Z_STREAM_END)
        flush();
    flush();
    deflateEnd(&stream);
    Chunk(out, "IEND", nullptr, 0);
    return out;
}

void Later(unsigned milliseconds, std::function<void()> run)
{
    g_timeout_add_full(G_PRIORITY_DEFAULT, milliseconds, [](gpointer data) -> gboolean {
        (*static_cast<std::function<void()>*>(data))();
        return G_SOURCE_REMOVE;
    }, new std::function<void()>(std::move(run)), [](gpointer data) { delete static_cast<std::function<void()>*>(data); });
}

} // namespace

struct PagePictures::Job {
    uint64_t tab = 0;
    Kind kind = Kind::Visible;
    bool prepared = false; // the page has to be put back
    bool picking = false;
    bool unrecorded = false; // the tab keeps no record
    std::string shown; // in the message bar
    capture::Metrics metrics;
    capture::Display display;
    capture::Area area;
    capture::Plan plan;
    std::vector<uint8_t> pixels; // BGRA, premultiplied
    std::string png, name;
};

Tab* PagePictures::tabOf(const JobPointer& job) const
{
    if (job != fJob)
        return nullptr;
    Tab* tab = fBrowser.findTab(job->tab);
    return tab && tab->view() ? tab : nullptr;
}

void PagePictures::message(const JobPointer& job, const std::string& text, bool cancel)
{
    Tab* tab = fBrowser.findTab(job->tab);
    auto* delegate = tab ? tab->window().delegate() : nullptr;
    if (!delegate)
        return;
    if (!job->shown.empty())
        delegate->dismissNotice(job->shown);
    job->shown = text;
    if (cancel)
        delegate->actionNotice(text, { { "Cancel", [this, job] {
            if (job == fJob)
                this->cancel();
        } } });
}

void PagePictures::end(const JobPointer& job, const std::string& notice)
{
    Tab* tab = fBrowser.findTab(job->tab);
    if (tab && tab->view()) {
        if (job->prepared)
            EvaluateText(tab->view(), capture::kRestoreScript, capture::kWorldName);
        if (job->picking)
            EvaluateText(tab->view(), capture::kAreaStopScript, capture::kWorldName);
    }
    job->prepared = job->picking = false;
    message(job, {}, false);
    if (!notice.empty() && tab && tab->window().delegate())
        tab->window().delegate()->notice(notice);
    if (job == fJob)
        fJob.reset();
}

void PagePictures::cancel()
{
    if (fJob)
        end(JobPointer(fJob), {});
}

void PagePictures::left(const Tab& tab)
{
    if (fJob && fJob->tab == tab.id())
        cancel();
}

void PagePictures::evaluate(const JobPointer& job, const char* script, Step next)
{
    Tab* tab = tabOf(job);
    if (!tab)
        return;
    EvaluateText(tab->view(), script, capture::kWorldName, [this, job, next = std::move(next)](std::optional<std::string> answer) {
        if (!tabOf(job))
            return;
        if (answer)
            next(*answer);
        else
            end(job, "The page could not be captured.");
    });
}

void PagePictures::start(Tab& tab, Kind kind)
{
    cancel();
    if (!tab.view())
        return;
    auto job = fJob = std::make_shared<Job>();
    job->tab = tab.id();
    job->kind = kind;
    std::tm local {};
    const std::time_t now = std::time(nullptr);
    localtime_r(&now, &local);
    job->name = capture::FileName(tab.title(), tab.url(), local);
    job->unrecorded = tab.unrecorded();
    switch (kind) {
    case Kind::Visible:
        measure(job);
        break;
    case Kind::Page:
        job->prepared = true;
        message(job, "Capturing page…", true);
        prepare(job);
        break;
    case Kind::Area:
        job->picking = true;
        message(job, capture::kAreaHint, true);
        if (auto* delegate = tab.window().delegate())
            delegate->focusPage();
        evaluate(job, capture::kAreaStartScript, [this, job](const std::string&) { pollArea(job); });
        break;
    }
}

void PagePictures::prepare(const JobPointer& job)
{
    evaluate(job, capture::kPrepareScript, [this, job](const std::string& more) {
        if (more == "true")
            Later(60, [this, job] { prepare(job); });
        else
            evaluate(job, capture::kHideFixedScript, [this, job](const std::string&) { measure(job); });
    });
}

void PagePictures::pollArea(const JobPointer& job)
{
    evaluate(job, capture::kAreaScript, [this, job](const std::string& answer) {
        job->area = capture::ParseArea(answer);
        switch (job->area.state) {
        case capture::Area::State::Picking:
            Later(100, [this, job] { pollArea(job); });
            break;
        case capture::Area::State::Taken:
            job->picking = false;
            measure(job);
            break;
        case capture::Area::State::Cancelled:
            end(job, {});
            break;
        }
    });
}

void PagePictures::measure(const JobPointer& job)
{
    evaluate(job, capture::kMetricsScript, [this, job](const std::string& answer) {
        const auto metrics = capture::ParseMetrics(answer);
        Tab* tab = tabOf(job);
        auto* view = metrics && tab ? webkit_web_view_get_wpe_view(tab->view()) : nullptr;
        if (!view) {
            end(job, "The page could not be captured.");
            return;
        }
        job->metrics = *metrics;
        job->display = { tab->zoom(), wpe_view_get_scale(view) };
        if (job->kind == Kind::Page && !metrics->scrollsInside) {
            capture::Limits limits;
            // One picture of the whole page, twice in memory.
            if (!PartOfPage())
                limits.pixels = 40'000'000;
            job->plan = capture::PlanFullPage(*metrics, job->display, limits);
        } else {
            const auto tile = job->kind == Kind::Area ? capture::AreaTile(job->area, *metrics, job->display)
                                                      : capture::VisibleTile(*metrics, job->display);
            job->plan.tiles = { tile };
            job->plan.pixelWidth = static_cast<int>(std::lround(tile.width * job->display.scale));
            job->plan.pixelHeight = static_cast<int>(std::lround(tile.height * job->display.scale));
        }
        if (job->plan.tiles.empty() || job->plan.pixelWidth <= 0 || job->plan.pixelHeight <= 0) {
            end(job, "This page cannot be captured.");
            return;
        }
        if (!job->plan.tooTall) {
            take(job);
            return;
        }
        auto* delegate = tab->window().delegate();
        if (!delegate) {
            end(job, {});
            return;
        }
        message(job, {}, false);
        job->shown = capture::Message(job->plan);
        delegate->actionNotice(job->shown, { { "Capture First Part", [this, job] {
            if (tabOf(job)) {
                message(job, "Capturing page…", true);
                take(job);
            }
        } }, { "Cancel", [this, job] {
            if (job == fJob)
                cancel();
        } } });
    });
}

void PagePictures::take(const JobPointer& job)
{
    job->pixels.assign(static_cast<size_t>(job->plan.pixelWidth) * job->plan.pixelHeight * 4, 0xff);
    takeTile(job, 0);
}

void PagePictures::takeTile(const JobPointer& job, size_t index)
{
    Tab* tab = tabOf(job);
    if (!tab)
        return;
    struct Request {
        PagePictures* self;
        JobPointer job;
        size_t index;
        bool visible;
    };
    const auto& tile = job->plan.tiles[index];
    if (auto takeSnapshot = PartOfPage()) {
        takeSnapshot(tab->view(), tile.x, tile.y, tile.width, tile.height,
            [](WebKitWebView*, const guint8* pixels, int width, int height, int stride, gpointer data) {
                std::unique_ptr<Request> request(static_cast<Request*>(data));
                request->self->taken(request->job, request->index, pixels, width, height, stride, 0, 0);
            }, new Request { this, job, index, false });
        return;
    }
    // An older engine: what is seen, or the whole page, cut to the size.
    const auto seen = capture::VisibleTile(job->metrics, job->display);
    const bool visible = job->kind != Kind::Page && tile.x >= seen.x && tile.y >= seen.y && tile.x + tile.width <= seen.x + seen.width
        && tile.y + tile.height <= seen.y + seen.height;
    webkit_web_view_get_snapshot(tab->view(), visible || job->metrics.scrollsInside ? WEBKIT_SNAPSHOT_REGION_VISIBLE : WEBKIT_SNAPSHOT_REGION_FULL_DOCUMENT,
        WEBKIT_SNAPSHOT_OPTIONS_NONE, nullptr, [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Request> request(static_cast<Request*>(data));
            const auto& job = request->job;
            g_autoptr(WebKitImage) image = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            gsize size = 0;
            const auto* pixels = image ? static_cast<const uint8_t*>(g_bytes_get_data(webkit_image_as_bytes(image), &size)) : nullptr;
            const int width = image ? webkit_image_get_width(image) : 0, height = image ? webkit_image_get_height(image) : 0;
            const int stride = image ? static_cast<int>(webkit_image_get_stride(image)) : 0;
            if (size < static_cast<gsize>(stride) * height)
                pixels = nullptr;
            const auto seen = capture::VisibleTile(job->metrics, job->display);
            const double scale = job->display.scale;
            // All tiles are in this one picture.
            for (size_t i = 0; pixels && i < job->plan.tiles.size(); ++i) {
                const auto& tile = job->plan.tiles[i];
                request->self->taken(job, i, pixels, width, height, stride, static_cast<int>(std::lround((tile.x - (request->visible ? seen.x : 0)) * scale)),
                    static_cast<int>(std::lround((tile.y - (request->visible ? seen.y : 0)) * scale)));
            }
            if (!pixels)
                request->self->taken(job, 0, nullptr, 0, 0, 0, 0, 0);
        }, new Request { this, job, index, visible || job->metrics.scrollsInside });
}

void PagePictures::taken(const JobPointer& job, size_t index, const uint8_t* pixels, int width, int height, int stride, int x, int y)
{
    if (!tabOf(job))
        return;
    if (!pixels) {
        end(job, "The page could not be captured.");
        return;
    }
    const auto& tile = job->plan.tiles[index];
    const int rows = std::min({ height - y, job->plan.pixelHeight - tile.pixelY, static_cast<int>(std::lround(tile.height * job->display.scale)) });
    const int columns = std::min(width - x, job->plan.pixelWidth);
    for (int row = 0; row < rows && columns > 0; ++row)
        memcpy(job->pixels.data() + static_cast<size_t>(tile.pixelY + row) * job->plan.pixelWidth * 4,
            pixels + static_cast<size_t>(y + row) * stride + static_cast<size_t>(x) * 4, static_cast<size_t>(columns) * 4);
    if (index + 1 == job->plan.tiles.size())
        encode(job);
    else if (PartOfPage())
        takeTile(job, index + 1);
}

void PagePictures::encode(const JobPointer& job)
{
    // The page is itself again while the file is made.
    if (Tab* tab = tabOf(job); tab && job->prepared)
        EvaluateText(tab->view(), capture::kRestoreScript, capture::kWorldName);
    job->prepared = false;
    struct Work {
        PagePictures* self;
        JobPointer job;
    };
    GTask* task = g_task_new(nullptr, nullptr, [](GObject*, GAsyncResult* result, gpointer) {
        auto* work = static_cast<Work*>(g_task_get_task_data(G_TASK(result)));
        work->self->done(work->job);
    }, nullptr);
    g_task_set_task_data(task, new Work { this, job }, [](gpointer data) { delete static_cast<Work*>(data); });
    g_task_run_in_thread(task, [](GTask* task, gpointer, gpointer data, GCancellable*) {
        auto& job = *static_cast<Work*>(data)->job;
        job.png = Png(job.pixels, job.plan.pixelWidth, job.plan.pixelHeight);
        std::vector<uint8_t>().swap(job.pixels);
        g_task_return_boolean(task, TRUE);
    });
    g_object_unref(task);
}

void PagePictures::done(const JobPointer& job)
{
    Tab* tab = tabOf(job);
    auto* delegate = tab ? tab->window().delegate() : nullptr;
    if (!delegate || job->png.empty()) {
        end(job, "The page could not be captured.");
        return;
    }
    const uint64_t window = tab->window().id();
    end(job, {});
    auto live = [this, window]() -> WindowDelegate* {
        for (const auto& each : fBrowser.windows())
            if (each->id() == window)
                return each->delegate();
        return nullptr;
    };
    delegate->actionNotice("Captured " + std::to_string(job->plan.pixelWidth) + " × " + std::to_string(job->plan.pixelHeight) + " pixels.",
        { { "Copy", [job, live] {
            if (auto* delegate = live()) {
                delegate->copyPicture(job->png);
                delegate->notice("Copied the picture.");
            }
        } }, { "Save…", [job, live] {
            auto* delegate = live();
            if (!delegate)
                return;
            delegate->chooseFile("Save Picture", true, job->name, [job, live](const std::string& path) {
                if (path.empty())
                    return;
                std::ofstream file(path, std::ios::binary | std::ios::trunc);
                file << job->png;
                const bool written = bool(file.flush());
                const std::string why = written ? std::string() : std::strerror(errno);
                if (auto* delegate = live())
                    delegate->notice(written ? "Saved the picture to " + path + "." : "Could not write " + path + ": " + why);
            }, job->unrecorded);
        } } });
}

} // namespace summit::desktop
