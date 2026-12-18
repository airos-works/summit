#pragma once

#include <cstdint>
#include <cstdlib>

namespace summit {

// Freezing hidden tabs (#617; docs/tab-discarding.md): a tab out of sight for
// a while has its page frozen by the engine (its tasks, timers, animation
// frames, workers and silent media stop; the process and the page's
// connections stay). It wakes for a few seconds now and then, so mail and
// chat pages can update their titles, and at once when it is shown. The
// engine refuses pages that play sound, capture, load or keep a connection
// open; the browser leaves out those its own state rules out (Facts::exempt).
// Times are milliseconds of a monotonic clock. Air/OS and Linux share it.
struct FreezeTimings {
    int64_t afterMs = 5 * 60 * 1000;     // hidden this long before the first freeze
    int64_t wakeEveryMs = 5 * 60 * 1000; // frozen this long before a wake
    int64_t wakeForMs = 10 * 1000;       // awake this long, then frozen again
    int64_t retryMs = 60 * 1000;         // after the engine refused (a blocker)
    int64_t answerMs = 10 * 1000;        // an answer that takes longer never comes

    // SUMMIT_FREEZE_AFTER_S, SUMMIT_FREEZE_WAKE_EVERY_S, SUMMIT_FREEZE_WAKE_FOR_S
    // (0 for the first turns freezing off; 0 for the second, no wakes).
    static FreezeTimings FromEnvironment()
    {
        FreezeTimings timings;
        auto read = [](const char* name, int64_t& value) {
            if (const char* text = std::getenv(name); text && *text) value = std::atoll(text) * 1000;
        };
        read("SUMMIT_FREEZE_AFTER_S", timings.afterMs);
        read("SUMMIT_FREEZE_WAKE_EVERY_S", timings.wakeEveryMs);
        read("SUMMIT_FREEZE_WAKE_FOR_S", timings.wakeForMs);
        return timings;
    }
};

enum class FreezeAction { None, Freeze, Thaw };

// One per tab.
class TabFreezer {
public:
    // What the browser knows of the tab now. exempt: it must stay awake
    // (playing sound, capturing, Developer Tools, Split View, an extension's
    // or Summit's own page, a site allowed to send notifications, Picture in
    // Picture, a waiting dialog, no page loaded).
    struct Facts {
        bool enabled = true;
        bool shown = false;
        bool exempt = false;
    };

    // Called when the facts may have changed and at NextCheck(): what to ask
    // the engine for. Its answer goes to Answered().
    FreezeAction Update(const Facts& facts, int64_t now, const FreezeTimings& timings)
    {
        fNextCheck = 0;
        if (!facts.enabled || facts.shown || facts.exempt || timings.afterMs <= 0) {
            fHiddenSince = facts.shown ? 0 : (fHiddenSince ? fHiddenSince : now);
            fNextFreeze = 0;
            if (fFrozen || fAsked == Asked::Freeze) return Ask(Asked::Thaw, now, timings);
            return FreezeAction::None;
        }
        if (!fHiddenSince) fHiddenSince = now;
        if (fAsked != Asked::Nothing) {
            if (now - fAskedAt < timings.answerMs) {
                fNextCheck = fAskedAt + timings.answerMs;
                return FreezeAction::None;
            }
            // The answer never came (the page's process went away).
            fAsked = Asked::Nothing;
        }
        if (fFrozen) {
            if (timings.wakeEveryMs <= 0) return FreezeAction::None;
            if (now - fFrozenSince < timings.wakeEveryMs) {
                fNextCheck = fFrozenSince + timings.wakeEveryMs;
                return FreezeAction::None;
            }
            fNextFreeze = now + timings.wakeForMs;
            ++fWakes;
            return Ask(Asked::Thaw, now, timings);
        }
        if (!fNextFreeze) fNextFreeze = fHiddenSince + timings.afterMs;
        if (now < fNextFreeze) {
            fNextCheck = fNextFreeze;
            return FreezeAction::None;
        }
        return Ask(Asked::Freeze, now, timings);
    }

    // The engine's answer (B_WEBKIT_FREEZE_CHANGED, the WPE callback).
    // refused: it was asked to freeze and something kept the page awake.
    void Answered(bool frozen, bool refused, int64_t now, const FreezeTimings& timings)
    {
        fAsked = Asked::Nothing;
        if (frozen && !fFrozen) fFrozenSince = now;
        fFrozen = frozen;
        if (refused) fNextFreeze = now + timings.retryMs;
    }

    // The page went away (closed, unloaded, crashed, replaced).
    void Reset() { *this = TabFreezer(); }

    bool Frozen() const { return fFrozen; }
    unsigned Wakes() const { return fWakes; }
    // When Update() has something to do next by itself (0: nothing, until
    // the facts change).
    int64_t NextCheck() const { return fNextCheck; }

private:
    enum class Asked { Nothing, Freeze, Thaw };
    FreezeAction Ask(Asked asked, int64_t now, const FreezeTimings& timings)
    {
        fAsked = asked;
        fAskedAt = now;
        fNextCheck = now + timings.answerMs;
        return asked == Asked::Freeze ? FreezeAction::Freeze : FreezeAction::Thaw;
    }

    int64_t fHiddenSince = 0, fNextFreeze = 0, fFrozenSince = 0, fAskedAt = 0, fNextCheck = 0;
    Asked fAsked = Asked::Nothing;
    bool fFrozen = false;
    unsigned fWakes = 0;
};

} // namespace summit
