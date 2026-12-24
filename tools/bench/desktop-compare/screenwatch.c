// screenwatch: what a person would see on the screen, and when. A Wayland client of the test desktop that copies the
// output each time the compositor changes it (wlr-screencopy, copy_with_damage) and types keys (virtual-keyboard), so
// that every browser is timed from outside and in the same way: nothing runs in the browser or asks it anything.
//
// On standard output, one JSON object per line. Times are CLOCK_MONOTONIC in ms:
//   {"ev":"ready","w":1280,"h":800}
//   {"ev":"frame","t":T,"changed":C,"colors":{"rrggbb":S,...}}   a frame the compositor showed at T. C: the share of
//       the samples (every 4th pixel both ways) that differ from the frame before; colors: every exact colour that
//       covers at least 5 % of the screen, with its share. The test pages have a colour each.
//   {"ev":"key","t":T}                                           the moment a key of the key command was sent
// On standard input: "key [ctrl+][shift+][alt+]CODE" (an evdev key code, from input-event-codes.h), "type CODE CODE...",
// "quit".
#define _GNU_SOURCE
#include "screencopy.h"
#include "virtual-keyboard.h"

#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

static struct wl_shm* shm;
static struct wl_output* output;
static struct wl_seat* seat;
static struct zwlr_screencopy_manager_v1* copier;
static struct zwp_virtual_keyboard_manager_v1* keyboards;
static struct zwp_virtual_keyboard_v1* keyboard;
static struct wl_buffer* buffer;
static uint8_t* pixels;
static uint32_t *before, *now;
static int stride, columns, rows, pixelSize;
static bool redFirst; // the bytes of a pixel are red, green, blue; else blue, green, red
static bool first = true;

enum { Step = 4, Slots = 4096 };

static double Now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void Capture(void);

static void Look(double when)
{
    static uint32_t key[Slots];
    static int count[Slots];
    memset(count, 0, sizeof count);
    const int total = columns * rows;
    int changed = 0;
    for (int y = 0, i = 0; y < rows; ++y) {
        const uint8_t* p = pixels + (size_t)y * Step * stride;
        for (int x = 0; x < columns; ++x, ++i, p += Step * pixelSize) {
            const uint32_t c = p[redFirst ? 0 : 2] << 16 | p[1] << 8 | p[redFirst ? 2 : 0];
            now[i] = c;
            changed += c != before[i];
            // A full table drops rare colours only: one that covers 5 % comes early and often.
            uint32_t slot = (c * 2654435761u) >> 20;
            for (int probe = 0; probe < 32; ++probe, slot = (slot + 1) % Slots) {
                if (!count[slot])
                    key[slot] = c;
                if (key[slot] == c) {
                    ++count[slot];
                    break;
                }
            }
        }
    }
    uint32_t* swap = before;
    before = now;
    now = swap;
    printf("{\"ev\":\"frame\",\"t\":%.3f,\"changed\":%.4f,\"colors\":{", when, first ? 1.0 : (double)changed / total);
    first = false;
    bool any = false;
    for (int i = 0; i < Slots; ++i)
        if (count[i] * 20 >= total) {
            printf("%s\"%06x\":%.3f", any ? "," : "", key[i], (double)count[i] / total);
            any = true;
        }
    printf("}}\n");
    fflush(stdout);
}

static void OnBuffer(void* data, struct zwlr_screencopy_frame_v1* frame, uint32_t format, uint32_t w, uint32_t h, uint32_t s)
{
    if (buffer)
        return;
    switch (format) {
    case WL_SHM_FORMAT_XRGB8888: case WL_SHM_FORMAT_ARGB8888: pixelSize = 4; break;
    case WL_SHM_FORMAT_XBGR8888: case WL_SHM_FORMAT_ABGR8888: pixelSize = 4, redFirst = true; break;
    case WL_SHM_FORMAT_RGB888: pixelSize = 3; break;
    case WL_SHM_FORMAT_BGR888: pixelSize = 3, redFirst = true; break;
    default:
        fprintf(stderr, "screenwatch: pixel format %x\n", format);
        exit(1);
    }
    stride = s, columns = w / Step, rows = h / Step;
    const int fd = memfd_create("screenwatch", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, (off_t)s * h))
        exit(1);
    pixels = mmap(NULL, (size_t)s * h, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    struct wl_shm_pool* pool = wl_shm_create_pool(shm, fd, s * h);
    buffer = wl_shm_pool_create_buffer(pool, 0, w, h, s, format);
    wl_shm_pool_destroy(pool);
    close(fd);
    before = calloc(columns * rows, 4), now = calloc(columns * rows, 4);
    printf("{\"ev\":\"ready\",\"w\":%d,\"h\":%d,\"format\":\"%x\"}\n", w, h, format);
    fflush(stdout);
}

static void OnBufferDone(void* data, struct zwlr_screencopy_frame_v1* frame)
{
    static bool copied;
    // The first copy at once, then one per change of the output.
    if (!copied)
        zwlr_screencopy_frame_v1_copy(frame, buffer);
    else
        zwlr_screencopy_frame_v1_copy_with_damage(frame, buffer);
    copied = true;
}

static void OnReady(void* data, struct zwlr_screencopy_frame_v1* frame, uint32_t high, uint32_t low, uint32_t ns)
{
    const double when = (((uint64_t)high << 32) | low) * 1e3 + ns / 1e6;
    zwlr_screencopy_frame_v1_destroy(frame);
    Look(when);
    Capture();
}

static void OnFailed(void* data, struct zwlr_screencopy_frame_v1* frame)
{
    static int failures;
    zwlr_screencopy_frame_v1_destroy(frame);
    fprintf(stderr, "screenwatch: a copy failed\n");
    if (++failures > 50)
        exit(1);
    usleep(2000);
    Capture();
}

static void OnFlags(void* d, struct zwlr_screencopy_frame_v1* f, uint32_t flags) { }
static void OnDamage(void* d, struct zwlr_screencopy_frame_v1* f, uint32_t x, uint32_t y, uint32_t w, uint32_t h) { }
static void OnDmabuf(void* d, struct zwlr_screencopy_frame_v1* f, uint32_t format, uint32_t w, uint32_t h) { }

static const struct zwlr_screencopy_frame_v1_listener frameListener = {
    .buffer = OnBuffer, .flags = OnFlags, .ready = OnReady, .failed = OnFailed, .damage = OnDamage,
    .linux_dmabuf = OnDmabuf, .buffer_done = OnBufferDone,
};

static void Capture(void)
{
    zwlr_screencopy_frame_v1_add_listener(zwlr_screencopy_manager_v1_capture_output(copier, 0, output), &frameListener, NULL);
}

static void OnGlobal(void* data, struct wl_registry* registry, uint32_t name, const char* interface, uint32_t version)
{
    if (!strcmp(interface, wl_shm_interface.name))
        shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    else if (!strcmp(interface, wl_output_interface.name) && !output)
        output = wl_registry_bind(registry, name, &wl_output_interface, 1);
    else if (!strcmp(interface, wl_seat_interface.name) && !seat)
        seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
    else if (!strcmp(interface, zwlr_screencopy_manager_v1_interface.name))
        copier = wl_registry_bind(registry, name, &zwlr_screencopy_manager_v1_interface, 3);
    else if (!strcmp(interface, zwp_virtual_keyboard_manager_v1_interface.name))
        keyboards = wl_registry_bind(registry, name, &zwp_virtual_keyboard_manager_v1_interface, 1);
}

static void OnGlobalRemove(void* data, struct wl_registry* registry, uint32_t name) { }
static const struct wl_registry_listener registryListener = { .global = OnGlobal, .global_remove = OnGlobalRemove };

static void MakeKeyboard(void)
{
    struct xkb_context* context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_rule_names names = { .layout = "us" };
    struct xkb_keymap* map = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    char* text = xkb_keymap_get_as_string(map, XKB_KEYMAP_FORMAT_TEXT_V1);
    const size_t size = strlen(text) + 1;
    const int fd = memfd_create("keymap", MFD_CLOEXEC);
    if (fd < 0 || write(fd, text, size) != (ssize_t)size)
        exit(1);
    keyboard = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(keyboards, seat);
    zwp_virtual_keyboard_v1_keymap(keyboard, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, size);
    close(fd);
    free(text);
    xkb_keymap_unref(map);
    xkb_context_unref(context);
}

static void Key(char* what)
{
    uint32_t held[3], modifiers = 0;
    int count = 0;
    for (;; what = strchr(what, '+') + 1) {
        if (!strncmp(what, "ctrl+", 5))
            held[count++] = 29, modifiers |= 4;
        else if (!strncmp(what, "shift+", 6))
            held[count++] = 42, modifiers |= 1;
        else if (!strncmp(what, "alt+", 4))
            held[count++] = 56, modifiers |= 8;
        else
            break;
    }
    const uint32_t code = atoi(what), stamp = (uint32_t)Now();
    for (int i = 0; i < count; ++i)
        zwp_virtual_keyboard_v1_key(keyboard, stamp, held[i], 1);
    zwp_virtual_keyboard_v1_modifiers(keyboard, modifiers, 0, 0, 0);
    printf("{\"ev\":\"key\",\"t\":%.3f}\n", Now());
    fflush(stdout);
    zwp_virtual_keyboard_v1_key(keyboard, stamp, code, 1);
    zwp_virtual_keyboard_v1_key(keyboard, stamp + 1, code, 0);
    for (int i = count; i--;)
        zwp_virtual_keyboard_v1_key(keyboard, stamp + 2, held[i], 0);
    zwp_virtual_keyboard_v1_modifiers(keyboard, 0, 0, 0, 0);
}

int main(void)
{
    struct wl_display* display = wl_display_connect(NULL);
    if (!display) {
        fprintf(stderr, "screenwatch: no Wayland display\n");
        return 1;
    }
    wl_registry_add_listener(wl_display_get_registry(display), &registryListener, NULL);
    wl_display_roundtrip(display);
    if (!shm || !output || !seat || !copier || !keyboards) {
        fprintf(stderr, "screenwatch: the compositor lacks a protocol\n");
        return 1;
    }
    MakeKeyboard();
    Capture();
    static char input[4096];
    size_t used = 0;
    for (;;) {
        while (wl_display_prepare_read(display))
            wl_display_dispatch_pending(display);
        wl_display_flush(display);
        struct pollfd fds[2] = { { wl_display_get_fd(display), POLLIN, 0 }, { 0, POLLIN, 0 } };
        if (poll(fds, 2, -1) < 0 && errno != EINTR)
            return 1;
        if (fds[0].revents & POLLIN)
            wl_display_read_events(display);
        else
            wl_display_cancel_read(display);
        if (wl_display_dispatch_pending(display) < 0 || (fds[0].revents & (POLLHUP | POLLERR)))
            return 1;
        if (!(fds[1].revents & (POLLIN | POLLHUP)))
            continue;
        const ssize_t got = read(0, input + used, sizeof input - used - 1);
        if (got <= 0)
            return 0;
        used += got;
        input[used] = 0;
        for (char* end; (end = strchr(input, '\n'));) {
            *end = 0;
            if (!strncmp(input, "key ", 4))
                Key(input + 4);
            else if (!strncmp(input, "type ", 5))
                for (char* word = strtok(input + 5, " "); word; word = strtok(NULL, " "))
                    Key(word);
            else if (!strcmp(input, "quit"))
                return 0;
            used -= end + 1 - input;
            memmove(input, end + 1, used + 1);
        }
    }
}
