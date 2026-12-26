// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include <wtf/SummitFootprintPolicy.h>

#include <cstdio>

using WTF::SummitFootprintPolicy;
constexpr auto GiB = SummitFootprintPolicy::gibibyte;

static_assert(SummitFootprintPolicy::base(3 * GiB, 4 * GiB, true) == 3 * GiB);
static_assert(SummitFootprintPolicy::base(3 * GiB, 32 * GiB, true) == 8 * GiB);
static_assert(SummitFootprintPolicy::base(3 * GiB, 128 * GiB, true) == 16 * GiB);
static_assert(SummitFootprintPolicy::base(3 * GiB, 128 * GiB, false) == 3 * GiB);
static_assert(SummitFootprintPolicy::base(2 * GiB, 128 * GiB, true) == 2 * GiB);

int main()
{
    SummitFootprintPolicy policy;
    unsigned failures = 0;
    auto check = [&](uint64_t size, unsigned severity, double time, bool expected) {
        if (policy.shouldRelease(size, severity, time) != expected) {
            std::fprintf(stderr, "Unexpected release decision at %.1f s\n", time);
            ++failures;
        }
    };
    check(1000, 1, 0, true);
    check(1000, 1, 30, false);
    check(1099, 1, 60, false);
    check(1100, 1, 90, true);
    check(1101, 2, 120, true); // Escalation always triggers critical cleanup.
    check(1211, 2, 150, false);
    check(1212, 2, 180, true);
    check(1212, 2, 779.9, false);
    check(1212, 2, 780, true);
    check(1000, 1, 810, false);
    check(500, 0, 840, false);
    check(1000, 1, 870, true); // A new episode after an unrestricted poll.
    return failures ? 1 : 0;
}
