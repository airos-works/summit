#include "SoftwareFrameDamage.h"

#include <climits>
#include <cstdio>

struct Rect {
    int x, y, width, height;
};

static int failures;

static void check(const char* name, SoftwareFrameDamage::Bounds actual, SoftwareFrameDamage::Bounds expected)
{
    if (actual.left != expected.left || actual.top != expected.top
        || actual.right != expected.right || actual.bottom != expected.bottom) {
        std::fprintf(stderr, "%s: got (%d,%d)-(%d,%d), expected (%d,%d)-(%d,%d)\n", name,
            actual.left, actual.top, actual.right, actual.bottom,
            expected.left, expected.top, expected.right, expected.bottom);
        ++failures;
    }
}

int main()
{
    SoftwareFrameDamage history {};
    constexpr SoftwareFrameDamage::Bounds full { 0, 0, 100, 80 };
    constexpr Rect first { 0, 0, 10, 12 };
    constexpr Rect second[] { { 80, 70, 20, 10 }, { 17, 25, 4, 6 } };
    constexpr Rect third { 41, 32, 5, 7 };

    history.record(100, 80, &first, 1);
    check("fresh allocation", history.since(0), full);
    auto a = history.frame;
    history.record(100, 80, second, 2);
    auto b = history.frame;
    history.record(100, 80, &third, 1);
    check("slot A missed both updates", history.since(a), { 17, 25, 100, 80 });
    check("slot B missed one", history.since(b), { 41, 32, 46, 39 });
    check("replacement after busy fence", history.since(0), full);

    for (unsigned i = 2; i < SoftwareFrameDamage::capacity; ++i)
        history.record(100, 80, &third, 1);
    check("oldest usable slot", history.since(a), { 17, 25, 100, 80 });
    history.record(100, 80, &third, 1);
    check("expired slot", history.since(a), full);
    check("ring wrapped", history.since(b), { 41, 32, 46, 39 });

    auto prior = history.frame;
    history.invalidate();
    history.record(100, 80, &first, 1);
    check("dropped frame", history.since(prior), full);
    prior = history.frame;
    history.record(60, 40, &first, 1);
    check("resized", history.since(prior), { 0, 0, 60, 40 });
    history.record(100, 80, &third, 1);
    check("original size again", history.since(prior), full);

    constexpr Rect invalid[] { { -1, 3, 4, 5 }, { 1, 1, 0, 1 }, { 1, 1, 8, -1 },
        { INT_MAX, 2, 3, 4 }, { 1, 3, INT_MAX, 4 }, { 1, 5, 4, INT_MAX }, { 1, 79, 1, 2 } };
    for (const auto& rect : invalid) {
        prior = history.frame;
        history.record(100, 80, &rect, 1);
        history.record(100, 80, &third, 1);
        check("invalid damage in intervening frame", history.since(prior), full);
    }
    prior = history.frame;
    history.record<Rect>(100, 80, nullptr, 0);
    check("unspecified damage", history.since(prior), full);
    return failures ? 1 : 0;
}
