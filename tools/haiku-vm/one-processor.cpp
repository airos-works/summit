// Turns every processor of a Haiku test machine off but the first (as root):
//   g++ one-processor.cpp -o one-processor && ./one-processor
// On some of GitHub's machines the processors' clocks differ by 0.1 to 3 ms.
// Haiku R1/beta6 stamps TCP segments with them, and drops one that seems older
// than the last, so connections to the same machine are lost or hang for 75 s.
#include <OS.h>
#include <cstdio>
#include <cstring>

extern "C" status_t _kern_set_cpu_enabled(int32 processor, bool enabled);

int main()
{
    system_info info;
    if (get_system_info(&info) != B_OK) return 1;
    for (uint32 processor = 1; processor < info.cpu_count; ++processor) {
        if (const status_t status = _kern_set_cpu_enabled(processor, false); status != B_OK) {
            std::fprintf(stderr, "processor %d stays on: %s\n", int(processor), std::strerror(status));
            return 1;
        }
    }
    return 0;
}
