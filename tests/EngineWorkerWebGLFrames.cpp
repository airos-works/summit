// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "WorkerWebGLFrameBudgetSummit.h"

#include <cstdio>
#include <vector>

using Frame = WebKit::WorkerWebGLFrameChargeSummit;

static bool versions()
{
    std::vector<Frame> held { { 4, 1, 7, 9 }, { 4, 1, 8, 9 } };
    Frame next { 4, 1, 9, 9 };
    if (held[0].canRetain(held) || !next.canRetain(held))
        return false;
    held.push_back(next);
    Frame fourth { 4, 1, 10, 9 };
    if (fourth.canRetain(held) || !Frame { 5, 1, 7, 9 }.canRetain(held) || !Frame { 4, 2, 7, 9 }.canRetain(held))
        return false;
    held.erase(held.begin());
    return fourth.canRetain(held) && !next.canRetain(held);
}

static bool budgets()
{
    constexpr uint64_t maxFrame = 16 * 1024 * 1024;
    std::vector<Frame> held;
    if (Frame { 1, 1, 1, 0 }.canRetain(held) || Frame { 1, 1, 1, maxFrame + 1 }.canRetain(held))
        return false;
    for (uint64_t owner : { 1, 2 }) {
        for (uint64_t context : { 1, 2 }) {
            Frame next { owner, context, 1, maxFrame };
            if (!next.canRetain(held))
                return false;
            held.push_back(next);
        }
        if (Frame { owner, 3, 1, 1 }.canRetain(held))
            return false;
    }
    if (Frame { 3, 1, 1, 1 }.canRetain(held))
        return false;
    held.pop_back();
    if (!Frame { 3, 1, 1, maxFrame }.canRetain(held))
        return false;
    held.clear();
    for (uint64_t context = 1; context <= 256; ++context) {
        Frame next { 4, context, 1, 1 };
        if (!next.canRetain(held))
            return false;
        held.push_back(next);
    }
    return !Frame { 5, 1, 1, 1 }.canRetain(held);
}

int main()
{
    if (!versions() || !budgets()) {
        std::fprintf(stderr, "Worker WebGL frame retention failed\n");
        return 1;
    }
    return 0;
}
