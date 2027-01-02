// Exercise one compact-heap layout per process, so every run gets a fresh
// reservation. Use the same libpas code as JavaScriptCore.
#include "pas_config.h"
#include "pas_compact_heap_reservation.h"
#include "pas_heap_lock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static size_t committed_bytes(void)
{
    uintptr_t first = pas_compact_heap_reservation_instance.base + pas_compact_heap_reservation_instance.guard_size;
    size_t total = 0;
    MEMORY_BASIC_INFORMATION info;
    for (uintptr_t p = first; p < first + pas_compact_heap_reservation_instance.size; p += info.RegionSize) {
        if (!VirtualQuery((void*)p, &info, sizeof(info)) || (uintptr_t)info.AllocationBase != first)
            return SIZE_MAX;
        if (info.State == MEM_COMMIT)
            total += info.RegionSize;
    }
    return total;
}

static size_t alignment_for(unsigned layout, unsigned index)
{
    switch (layout) {
    case 1: return 8; // grow from the bottom
    case 2: return 16; // grow from the top
    case 3: return index % 2 ? 65536 : 8; // alternate, including large alignment gaps
    default: return (size_t)8 << ((index * 13) % 12);
    }
}

static int exercise(unsigned layout)
{
    unsigned count = 0;
    for (;;) {
        size_t alignment = alignment_for(layout, count);
        size_t size = count ? (count * 7919) % 12043 + 1 : 8;
        pas_aligned_allocation_result r = pas_compact_heap_reservation_try_allocate(size, alignment);
        if (!r.result) break;
        if ((uintptr_t)r.result % alignment || size != r.result_size) return 3;
        if (!count && committed_bytes() != 65536) return 4;
        // Bootstrap free lists can reuse the returned alignment padding.
        if (r.left_padding_size)
            memset(r.left_padding, 0x5a, r.left_padding_size);
        memset(r.result, 0x65, size);
        if (r.right_padding_size)
            memset(r.right_padding, 0x7f, r.right_padding_size);
        ++count;
    }
    while (pas_compact_heap_reservation_try_allocate(8, 8).result) ++count;
    size_t committed = committed_bytes();
    printf("Layout %u, 64 KiB initially, %zu KiB at capacity, %u allocations\n", layout, committed / 1024, count);
    return committed == pas_compact_heap_reservation_instance.size && count > 1000 ? 0 : 5;
}

int main(int argc, char** argv)
{
    if (argc != 2 || strlen(argv[1]) != 1 || argv[1][0] < '0' || argv[1][0] > '3') return 2;
    pas_heap_lock_lock();
    int result = exercise(argv[1][0] - '0');
    pas_heap_lock_unlock();
    return result;
}
