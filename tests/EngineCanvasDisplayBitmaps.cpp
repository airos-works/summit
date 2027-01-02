// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "CanvasDisplayBitmapsSummit.h"

#include <array>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

namespace {

constexpr size_t MiB = 1024 * 1024;

struct Bitmap : public std::enable_shared_from_this<Bitmap> {
    explicit Bitmap(size_t bytes = 8 * MiB)
        : bytes(bytes) { }

    size_t sizeInBytes() const { return bytes; }
    bool hasOneRef() const { return weak_from_this().use_count() == 1; }
    size_t bytes;
};

using History = WebKit::CanvasDisplayBitmapsSummit<std::shared_ptr<Bitmap>>;

bool retirement()
{
    History history;
    auto first = std::make_shared<Bitmap>();
    auto* address = first.get();
    if (!history.remember(1, first) || history.takeReleased().bitmap)
        return false;
    first.reset();
    auto held = std::make_shared<Bitmap>();
    if (!history.remember(2, held) || history.takeReleased().bitmap)
        return false;
    if (!history.remember(3, std::make_shared<Bitmap>()))
        return false;
    auto released = history.takeReleased();
    if (released.version != 1 || released.bitmap.get() != address || history.takeReleased().bitmap)
        return false;
    // A retained script image or a late layer on either side prevents reuse.
    if (!history.remember(4, released.bitmap) || history.takeReleased().version)
        return false;
    if (!held->hasOneRef())
        return false;
    held.reset();
    if (history.takeReleased().bitmap)
        return false;
    if (!history.remember(5, std::make_shared<Bitmap>()) || history.takeReleased().version != 3)
        return false;
    history.clear();
    return !history.takeReleased().bitmap && released.bitmap->hasOneRef();
}

bool matchingReleases()
{
    // An offer from the other process cannot release a newer frame or
    // a frame still in use by the compositor on this side.
    History history;
    for (unsigned i = 1; i <= 3; ++i) {
        if (!history.remember(i, std::make_shared<Bitmap>()))
            return false;
    }
    if (history.takeIfReleased(2) || history.takeIfReleased(1))
        return false;
    auto held = std::make_shared<Bitmap>();
    if (!history.remember(4, held) || !history.takeIfReleased(2) || history.takeIfReleased(2))
        return false;
    if (!history.remember(5, std::make_shared<Bitmap>()) || history.takeIfReleased(0) || history.takeIfReleased(3))
        return false;
    if (!history.remember(6, std::make_shared<Bitmap>()) || history.takeIfReleased(4))
        return false;
    held.reset();
    return !history.takeIfReleased(4);
}

bool interruptions()
{
    History history;
    for (uint64_t version : { 1, 2, 4, 4, 5, 9, 10 }) {
        if (!history.remember(version, std::make_shared<Bitmap>()) || history.takeReleased().version)
            return false;
    }
    if (history.remember(11, nullptr) || history.takeReleased().version)
        return false;
    if (!history.remember(12, std::make_shared<Bitmap>()) || history.takeReleased().bitmap)
        return false;
    if (history.remember(0, std::make_shared<Bitmap>()) || history.remember(1, std::make_shared<Bitmap>(0)))
        return false;
    // A new sequence can start at any version after configuration or a lost reply.
    constexpr uint64_t last = std::numeric_limits<uint64_t>::max();
    for (auto version : { last - 2, last - 1, last }) {
        if (!history.remember(version, std::make_shared<Bitmap>()))
            return false;
    }
    if (history.takeReleased().version != last - 2)
        return false;
    if (!history.remember(1, std::make_shared<Bitmap>()) || history.takeReleased().bitmap)
        return false;
    if (!history.remember(2, std::make_shared<Bitmap>()) || !history.remember(3, std::make_shared<Bitmap>(4 * MiB)))
        return false;
    return !history.takeReleased().bitmap;
}

bool capacity()
{
    History next;
    if (next.remember(1, std::make_shared<Bitmap>(16 * MiB + 1)))
        return false;
    {
        std::array<History, 4> canvases;
        for (auto& canvas : canvases) {
            for (uint64_t version = 1; version <= 10; ++version) {
                if (!canvas.remember(version, std::make_shared<Bitmap>(16 * MiB)))
                    return false;
            }
        }
        if (next.remember(1, std::make_shared<Bitmap>(1)))
            return false;
        canvases[0].clear();
        if (!next.remember(2, std::make_shared<Bitmap>(16 * MiB)))
            return false;
    }
    next.clear();
    // Tiny canvases also occupy shared memory handles.
    std::vector<History> tiny(256);
    for (auto& canvas : tiny) {
        if (!canvas.remember(1, std::make_shared<Bitmap>(4)))
            return false;
    }
    if (next.remember(1, std::make_shared<Bitmap>(4)))
        return false;
    tiny.clear();
    return next.remember(2, std::make_shared<Bitmap>(16 * MiB));
}

bool workerRetirement()
{
    // A worker hands off to a placeholder on another thread. The page
    // can still be using the third frame when the worker submits again.
    History history;
    auto first = std::make_shared<Bitmap>();
    auto* storage = first.get();
    if (!history.remember(1, first, true))
        return false;
    first.reset();
    auto held = std::make_shared<Bitmap>();
    if (!history.remember(2, held, true) || !history.remember(3, std::make_shared<Bitmap>(), true) || history.takeReleased().bitmap)
        return false;
    if (!history.remember(4, std::make_shared<Bitmap>(), true))
        return false;
    auto released = history.takeIfReleased(1);
    if (!released || released.get() != storage)
        return false;
    if (!history.remember(5, released, true) || history.takeIfReleased(2) || !held->hasOneRef())
        return false;
    if (!history.remember(6, std::make_shared<Bitmap>(), true) || history.takeIfReleased(4) || history.takeIfReleased(3))
        return false;
    if (!history.remember(7, std::make_shared<Bitmap>(), true) || !history.takeIfReleased(4))
        return false;
    // The total reservation is unchanged but the ring length changes.
    if (!history.remember(8, std::make_shared<Bitmap>(16 * MiB)) || history.takeReleased().bitmap)
        return false;
    if (!history.remember(9, std::make_shared<Bitmap>(), true) || history.takeReleased().bitmap)
        return false;
    return !history.remember(10, nullptr, true) && released->hasOneRef();
}

bool sharedWorkerCapacity()
{
    History worker;
    History second;
    History page;
    if (!worker.remember(1, std::make_shared<Bitmap>(16 * MiB), true)
        || !page.remember(1, std::make_shared<Bitmap>(16 * MiB))
        || second.remember(1, std::make_shared<Bitmap>(16 * MiB), true))
        return false;
    if (!second.remember(2, std::make_shared<Bitmap>(8 * MiB), true))
        return false;
    History extra;
    if (extra.remember(1, std::make_shared<Bitmap>(1)))
        return false;
    worker.clear();
    if (!extra.remember(2, std::make_shared<Bitmap>(16 * MiB), true))
        return false;
    return !worker.remember(1, std::make_shared<Bitmap>(1), true);
}

bool localComposition()
{
    // Unlike the remote compositor there is no registry holding two
    // bitmaps already. All three local mappings count against the cap.
    History local;
    History other;
    History extra;
    auto frame = [] { return std::make_shared<Bitmap>(16 * MiB); };
    auto held = frame();
    if (!local.remember(1, held, false, true) || !local.remember(2, frame(), false, true)
        || local.takeReleased().bitmap || !local.remember(3, frame(), false, true))
        return false;
    if (local.takeIfReleased(1) || !held->hasOneRef())
        return false;
    if (!local.remember(4, frame(), false, true) || !local.takeIfReleased(2))
        return false;
    if (other.remember(1, frame(), false, true) || !other.remember(2, frame()))
        return false;
    if (extra.remember(1, std::make_shared<Bitmap>(4)))
        return false;
    local.clear();
    return extra.remember(2, frame(), false, true);
}

bool concurrentCapacity()
{
    // Independent connections race to reserve a fourth and final slot.
    // Hold all the reservations until everyone has tried to get one.
    constexpr unsigned count = 8;
    std::atomic<unsigned> admitted { 0 };
    bool passed = true;
    std::barrier start(count);
    std::barrier finish(count, [&]() noexcept {
        if (admitted.exchange(0) != 4)
            passed = false;
    });
    {
        std::array<std::jthread, count> connections;
        for (auto& connection : connections) {
            connection = std::jthread([&] {
                for (unsigned i = 0; i < 256; ++i) {
                    History history;
                    auto bitmap = std::make_shared<Bitmap>(16 * MiB);
                    start.arrive_and_wait();
                    if (history.remember(1, bitmap))
                        ++admitted;
                    finish.arrive_and_wait();
                }
            });
        }
    }
    return passed;
}

} // namespace

int main()
{
    if (retirement() && matchingReleases() && interruptions() && capacity() && workerRetirement() && sharedWorkerCapacity() && localComposition() && concurrentCapacity())
        return 0;
    std::fprintf(stderr, "Canvas display bitmap retirement or budget failed\n");
    return 1;
}
