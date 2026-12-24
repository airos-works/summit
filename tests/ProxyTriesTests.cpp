// One request tries a proxy's name and password, the others wait (#882).
#include "core/ProxyTries.h"
#include <atomic>
#include <iostream>
#include <thread>
#include <vector>

using summit::network::ProxyTries;
using namespace std::chrono_literals;

namespace {
int failures = 0;

void Expect(bool condition, const char* what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

// How many of eight that start together may send it, when it goes like this.
int Sent(ProxyTries& tries, ProxyTries::Outcome outcome)
{
    std::atomic<int> sent = 0;
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i)
        threads.emplace_back([&] {
            if (!tries.Enter("a")) return;
            ++sent;
            std::this_thread::sleep_for(50ms);
            tries.Done("a", outcome);
        });
    for (auto& thread : threads) thread.join();
    return sent;
}
}

int main()
{
    ProxyTries tries;
    Expect(Sent(tries, ProxyTries::Outcome::Refused) == 1, "a wrong one goes out once");
    Expect(!tries.Enter("a") && !tries.Works("a"), "and not later");
    Expect(tries.Enter("b"), "another one may");
    Expect(!tries.Enter("b", 20ms), "no outcome in time: it is not sent");
    tries.Done("b", ProxyTries::Outcome::Unclear);
    Expect(tries.Enter("b"), "the proxy could not be reached: the next one tries");
    tries.Done("b", ProxyTries::Outcome::Works);
    Expect(tries.Enter("b") && tries.Enter("b") && tries.Works("b"), "a right one goes out with all");
    tries.Done("b", ProxyTries::Outcome::Unclear);
    Expect(tries.Works("b"), "a later failure of the network says nothing about it");
    tries.Done("b", ProxyTries::Outcome::Refused);
    Expect(!tries.Enter("b"), "changed at the proxy since");
    tries.Forget();
    Expect(Sent(tries, ProxyTries::Outcome::Works) == 8, "typed again: all go once it works");
    if (!failures) std::cout << "proxy tries: all passed\n";
    return failures ? 1 : 0;
}
