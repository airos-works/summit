// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "CanvasReadbacksSummit.h"

#include <cstdio>

using Counts = WebCore::CanvasReadbacksSummit;

static constexpr unsigned canvasPixels = 800 * 480;

enum class Move { Never, AfterTenFrames, Unexpected };

static Move workload(unsigned readsPerFrame, unsigned transfers, bool simple, bool write, unsigned area = canvasPixels)
{
    Counts counts;
    for (unsigned frame = 0; frame <= 10; ++frame) {
        for (unsigned i = 0; i < readsPerFrame; ++i) {
            if (counts.counting) {
                counts.draws += 50;
                if (simple && counts.wholeReads)
                    counts.simpleFills += 50;
                counts.area += 50 * 40 * 40;
            }
            if (counts.recordRead(frame, area, i < transfers))
                return frame == 10 && !i ? Move::AfterTenFrames : Move::Unexpected;
            if (write) {
                ++counts.draws;
                counts.area += area;
            }
        }
    }
    return Move::Never;
}

static bool frequency()
{
    Counts counts;
    // One read a frame always stays on the GPU, even on a large canvas.
    for (unsigned frame = 0; frame < 1500; ++frame) {
        if (counts.recordRead(frame, 3840 * 2160, true))
            return false;
    }
    // Small reads keep the existing cost rule. Seven transfers and
    // five partial reads do not qualify for the full transfer estimate.
    return workload(7, 7, true, false) == Move::Never && workload(12, 7, true, false) == Move::Never
        && workload(12, 0, true, false) == Move::Never && workload(8, 8, false, false) == Move::Never
        && workload(8, 8, true, false) == Move::AfterTenFrames && workload(8, 8, true, true) == Move::AfterTenFrames
        && workload(12, 12, true, false) == Move::AfterTenFrames && workload(8, 8, true, false, 32 * 32) == Move::Never;
}

static bool consecutive(unsigned lightReads)
{
    Counts counts;
    for (unsigned frame = 1; frame <= 21; ++frame) {
        // An idle or a light frame after nine heavy ones must
        // reset the counter. All reads on one tick count together.
        unsigned reads = frame == 10 ? lightReads : 100;
        for (unsigned i = 0; i < reads; ++i) {
            if (counts.recordRead(frame, canvasPixels, false))
                return frame == 21 && !i;
        }
    }
    return false;
}

static bool breakEven()
{
    Counts counts;
    // For eight small reads the estimated wait is 2,000 us. A
    // migration needs more than twice the extra cost of drawing.
    counts.reads = 8;
    counts.draws = 50;
    if (counts.readsOutweighDrawing(canvasPixels))
        return false;
    --counts.draws;
    if (!counts.readsOutweighDrawing(canvasPixels))
        return false;
    counts.area = 20000;
    return !counts.readsOutweighDrawing(canvasPixels);
}

static bool burst()
{
    Counts reads, drawing;
    for (unsigned i = 1; i <= 1000; ++i) {
        if (reads.recordRead(0, canvasPixels, false) != (i == 1000))
            return false;
        if (drawing.recordRead(0, canvasPixels, false))
            return false;
        drawing.draws += 20;
        drawing.area += 20 * 500 * 240;
    }
    return true;
}

int main()
{
    if (!frequency() || !consecutive(0) || !consecutive(7) || !breakEven() || !burst()) {
        std::fprintf(stderr, "Canvas readback cost or frame threshold changed\n");
        return 1;
    }
    return 0;
}
