#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace summit {
// The three kinds of windows. What a person answers in one of them ("Continue",
// "Visit This Site Anyway", "Allow") counts in windows of that kind only.
// Off the record tabs belong with the private windows.
enum class BrowsingKind : uint8_t { Ordinary, Private, Tor };
inline constexpr std::array kBrowsingKinds { BrowsingKind::Ordinary, BrowsingKind::Private, BrowsingKind::Tor };

constexpr BrowsingKind BrowsingKindOf(bool isPrivate, bool isTor)
{
    return isTor ? BrowsingKind::Tor : isPrivate ? BrowsingKind::Private : BrowsingKind::Ordinary;
}

// Answers kept in memory, a container for each kind. There is no way to them
// without saying which kind is meant. Not locked: one thread, or the caller's lock.
template<typename Answers> class PerBrowsingKind {
public:
    Answers& operator[](BrowsingKind kind) { return fAnswers[static_cast<size_t>(kind)]; }
    const Answers& operator[](BrowsingKind kind) const { return fAnswers[static_cast<size_t>(kind)]; }
    // The last window of the kind closed. What was answered in ordinary
    // windows stays until Summit quits.
    void WindowsClosed(BrowsingKind kind)
    {
        if (kind != BrowsingKind::Ordinary) (*this)[kind].clear();
    }

private:
    std::array<Answers, kBrowsingKinds.size()> fAnswers;
};
}
