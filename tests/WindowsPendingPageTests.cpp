// The engine's saved back list without the page on its way: windows/PendingPage.
#include "core/DevToolsFormat.h"
#include "../windows/PendingPage.h"
#include <cstdint>
#include <iostream>

using namespace summit;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

// As the engine wrote them (Summit for Windows, 1 Jan 2027).
// At /p?t=Ordinaryone, nothing on its way:
const char kArrived[] =
    "AACVCwAAAAAAAAAAAAAAAAEAAAAAAAAAJQAAAAFodHRwOi8vMTI3LjAuMC4xOjg5NzcvcD90PU9yZGluYXJ5b25lAAAlAAAAAWh0dHA6Ly8xMj"
    "cuMC4wLjE6ODk3Ny9wP3Q9T3JkaW5hcnlvbmUAAP//////////AQAAAAAAAAACAAAAAQAAAAAAAAAAAAAAPJZO5fljBgA7lk7l+WMGAAEAAAAA"
    "AAAAZ07ZQS1lREErewet4t+siwAAAAAAAAAAAQAAAAAAAAAAAAAAAAAAAAoAAAAAAAAABgAAAAAAAAAAAAAAAAAAAAsAAAAAAAAABgAAAAAAAA"
    "ALAAAAAU9yZGluYXJ5b25lAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQAAAAAAAAACAAAAAQAAAAEAAAAAAAAACgAAAAAAAAD/////";
// At /p?t=Firstpage, with /hang?t=Nextpage on its way:
const char kLeaving[] =
    "AACVCwAAAAAAAAAAAAAAAAEAAAAAAAAAIwAAAAFodHRwOi8vMTI3LjAuMC4xOjg5NzcvcD90PUZpcnN0cGFnZSMAAAABaHR0cDovLzEyNy4wLj"
    "AuMTo4OTc3L3A/dD1GaXJzdHBhZ2X//////////wEAAAAAAAAABAAAAAEAAAAAAAAAAAAAAHgMxOX5YwYAdwzE5fljBgABAAAAAAAAAK9Jy1GW"
    "UOJoThSurvt38b8AAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAKAAAAAAAAAAoAAAAAAAAAAAAAAAAAAAALAAAAAAAAAAoAAAAAAAAACQAAAAFGaX"
    "JzdHBhZ2UBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAAAAAAAABAAAAAEAAAABAAAAAAAAAAoAAAAAAAAAJQAAAAFodHRwOi8vbG9jYWxo"
    "b3N0Ojg5NzcvaGFuZz90PU5leHRwYWdl";
// A new tab, with /hang?t=Waitpage on its way:
const char kWaiting[] =
    "AACVCwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAAAAAAAAACUAAAABaHR0cDovL2xvY2FsaG9zdDo4OTc3L2hhbmc/dD1XYWl0cGFnZQ"
    "==";

const std::string kNone(4, char(0xff));

std::string Decoded(const char* text)
{
    std::string data;
    Expect(devtools::DecodeBase64(text, data), "the sample decodes");
    return data;
}

std::string Number(uint32_t value)
{
    return { reinterpret_cast<const char*>(&value), sizeof(value) };
}

std::string Latin1(const std::string& text) { return Number(uint32_t(text.size())) + char(1) + text; }

std::string UTF16(const std::u16string& text)
{
    return Number(uint32_t(text.size())) + std::string(2, '\0') + std::string(reinterpret_cast<const char*>(text.data()), text.size() * 2);
}
}

int main()
{
    const auto arrived = Decoded(kArrived), leaving = Decoded(kLeaving), waiting = Decoded(kWaiting);

    Expect(arrived.ends_with(kNone) && SessionStateWithoutPendingPage(arrived) == arrived, "a state without a page on its way stays as it is");
    const auto listed = SessionStateWithoutPendingPage(leaving);
    Expect(leaving.find("Nextpage") != std::string::npos, "control: the engine's state names the page on its way");
    Expect(listed.find("Nextpage") == std::string::npos && listed.find("hang") == std::string::npos, "the page on its way is gone");
    Expect(listed.find("Firstpage") != std::string::npos && listed.ends_with(kNone) && leaving.starts_with(listed.substr(0, listed.size() - 4)), "the list is the same");
    const auto fresh = SessionStateWithoutPendingPage(waiting);
    Expect(fresh.size() == 44 && fresh.find("http") == std::string::npos, "a new tab's state names nothing");

    // Both forms of a text, after the real list.
    const auto list = arrived.substr(0, arrived.size() - 4);
    Expect(SessionStateWithoutPendingPage(list + Latin1("https://example.com/a?b=c")) == arrived, "Latin-1");
    Expect(SessionStateWithoutPendingPage(list + UTF16(u"https://example.com/\u65e5\u672c")) == arrived, "UTF-16");
    Expect(SessionStateWithoutPendingPage(list + Latin1("")) == arrived, "an empty text");

    // The size of a small page's render tree looks like a text that ends there.
    const auto sized = [&](uint32_t size) { return list.substr(0, list.size() - 8) + Number(size) + Number(0); };
    Expect(SessionStateWithoutPendingPage(sized(3) + kNone) == sized(3) + kNone, "a small page without one on its way");
    const auto pending = Latin1("https://example.com/a?b=c");
    const auto fits = sized(uint32_t(8 + pending.size() - 6) / 2);
    Expect(pending.size() % 2 == 0 && SessionStateWithoutPendingPage(fits + pending) == fits + kNone, "a size that fits the address");

    // Anything else: nothing at all, never the state as it was.
    const auto address = Latin1("https://example.com/a?b=c"), wide = UTF16(u"https://example.com/\u65e5");
    for (const auto& tail : { address, wide })
        for (size_t cut = 1; cut < tail.size(); ++cut)
            Expect(SessionStateWithoutPendingPage(list + tail.substr(0, tail.size() - cut)).find("example") == std::string::npos, "cut by " + std::to_string(cut));
    Expect(SessionStateWithoutPendingPage(list + address + '!').empty(), "a byte more");
    Expect(SessionStateWithoutPendingPage(list + wide + '!').empty(), "a byte more, UTF-16");
    Expect(SessionStateWithoutPendingPage(list + Number(25) + char(2) + "https://example.com/a?b=c").empty(), "another form of text");
    Expect(SessionStateWithoutPendingPage(list + Number(0xfffffffe) + char(1) + "https://example.com/a?b=c").empty(), "a length past the end");
    Expect(SessionStateWithoutPendingPage(list + std::string(4, 'x') + address).empty(), "not at a multiple of 8");
    Expect(SessionStateWithoutPendingPage({}).empty() && SessionStateWithoutPendingPage("http").empty() && SessionStateWithoutPendingPage(kNone).empty(), "too short");
    Expect(SessionStateWithoutPendingPage(std::string(39, '\0')).empty(), "only a header");

    if (!failures) std::cout << "Pending page tests passed\n";
    return failures ? 1 : 0;
}
