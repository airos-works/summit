#!/usr/bin/env python3
"""Emit an offscreen GLES test using the producer from the locked WebKit patch.

Compile the output for x86_64 Haiku with C++17, EGL and GLESv2. Run with
the same EGL vendor manifest and libraries as the WebKit process.
Use --expect-unsupported to check that a different driver declines imports.
"""
import hashlib
import json
from pathlib import Path

root = Path(__file__).resolve().parents[1]
lock = json.loads((root / 'engine/sources.lock.json').read_text())['patch']
patch = (root / lock['path']).read_bytes()
if hashlib.sha256(patch).hexdigest() != lock['sha256']:
    raise SystemExit('The WebKit patch does not match the lock')
source = patch.decode()
start = source.index('+struct HaikuMesaSharedTarget {')
end = source.index('+static const SharedTargetFunctionsHaiku&', start)
producer = '\n'.join(line[1:] for line in source[start:end].splitlines() if line.startswith('+'))

print(r"""
#define USE(feature) 1
#include <OS.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <initializer_list>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "FAIL line %d %s\n", __LINE__, #test); exit(1); } } while (0)
""")
print(producer)
print(r"""
int main(int argc, char** argv)
{
    constexpr int w = 1916, h = 1080;
    EGLDisplay display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    CHECK(eglInitialize(display, nullptr, nullptr));
    EGLint configAttributes[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
        EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
    EGLConfig config;
    EGLint count;
    CHECK(eglChooseConfig(display, configAttributes, &config, 1, &count) && count);
    EGLint size[] = { EGL_WIDTH, w, EGL_HEIGHT, h, EGL_NONE };
    EGLint attributes[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    auto surface = eglCreatePbufferSurface(display, config, size);
    auto context = eglCreateContext(display, config, EGL_NO_CONTEXT, attributes);
    CHECK(eglMakeCurrent(display, surface, surface, context));
    auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    CHECK(renderer);
    printf("Renderer %s\n", renderer);

    int32_t full[] = { 0, 0, w, h };
    int32_t partial[] = { 13, 4, 59, 71, 128, 130, 12, 19, w - 7, h - 13, 7, 13 };
    int32_t invalid[] = { w - 7, 10, 9, 4 };
    HaikuMesaSharedTarget transient = { };
    if (argc == 2 && !strcmp(argv[1], "--expect-unsupported")) {
        CHECK(PinnedFrameHaiku::create(w, h, &transient) < 0);
        CHECK(!PinnedFrameHaiku::pinnedBytes);
        puts("PASS untested renderer declined");
        return 0;
    }
    CHECK(argc == 1);
    CHECK(PinnedFrameHaiku::create(0, h, &transient) < 0);
    CHECK(PinnedFrameHaiku::create(w, h, &transient) == 0);
    CHECK(PinnedFrameHaiku::copy(transient.handle, 0, nullptr, 0) == 0);
    for (unsigned i = 0; i < 24; ++i)
        CHECK(PinnedFrameHaiku::copy(transient.handle, 0, partial, 3) == 0);
    CHECK(!PinnedFrameHaiku::pinnedBytes);

    // A valid PBO that does not write through must fail the first-pixel
    // check and reread into the UI area before the frame is published.
    auto& wrong = *static_cast<PinnedFrameHaiku*>(transient.handle);
    glGenBuffers(1, &wrong.buffer);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, wrong.buffer);
    glBufferData(GL_PIXEL_PACK_BUFFER, wrong.bytes, nullptr, GL_STREAM_READ);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    CHECK(wrong.buffer && glGetError() == GL_NO_ERROR);
    glClearColor(1, 0, .5, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(PinnedFrameHaiku::copy(transient.handle, 0, partial, 3) == 0);
    CHECK(!wrong.verified && !wrong.buffer);
    CHECK(static_cast<uint32_t*>(wrong.bits)[4 * w + 13] == 0xffff0080u);
    CHECK(static_cast<uint32_t*>(wrong.bits)[w * h - 1] == 0xffff0080u);
    GLint value;
    for (GLenum state : { GL_PIXEL_PACK_BUFFER_BINDING, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_PIXELS, GL_PACK_SKIP_ROWS }) {
        glGetIntegerv(state, &value);
        CHECK(!value);
    }

    PinnedFrameHaiku::destroy(transient.handle);
    area_info retired;
    CHECK(get_area_info(transient.area, &retired) != B_OK);

    for (int loop = 0; loop < 4; ++loop) {
        HaikuMesaSharedTarget target = { };
        CHECK(PinnedFrameHaiku::create(8192, 8192, &target) < 0);
        CHECK(PinnedFrameHaiku::create(w, h, &target) == 0);
        void* bits = nullptr;
        area_id clone = clone_area("Summit UI frame", &bits, B_ANY_ADDRESS,
            B_READ_AREA | B_WRITE_AREA | B_CLONEABLE_AREA, target.area);
        CHECK(clone >= 0);
        auto* pixels = static_cast<const uint32_t*>(bits);
        auto& frame = *static_cast<PinnedFrameHaiku*>(target.handle);
        // RADV keeps the ordinary merging policy for separated damage.
        CHECK(frame.keepSparse == (strstr(renderer, "Iris") != nullptr));
        CHECK(PinnedFrameHaiku::copy(target.handle, 0, invalid, 1) < 0);
        for (int i = 0; i < 27; ++i) {
            glClearColor((i + 1) / 255.f, 0, .5, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            if (i == 26 && loop % 2) {
                // Exercise ordinary reads into the same shared area.
                glDeleteBuffers(1, &frame.buffer);
                frame.buffer = 0;
            }
            bool part = i % 2;
            CHECK(PinnedFrameHaiku::copy(target.handle, 0, part ? partial : full, part ? 3 : 1) == 0);
            if (i < 22)
                CHECK(!frame.imported && !frame.buffer);
            else if (i < 26 || !(loop % 2))
                CHECK(frame.verified && frame.buffer);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    bool changed = !part || (x >= 13 && x < 72 && y >= 4 && y < 75)
                        || (x >= 128 && x < 140 && y >= 130 && y < 149) || (x >= w - 7 && y >= h - 13);
                    CHECK(pixels[y * w + x] == (0xff000080u | ((i + changed) << 16)));
                }
            }
        }
        size_t charged = (loop + 1) * frame.bytes;
        PinnedFrameHaiku::destroy(target.handle);
        CHECK(PinnedFrameHaiku::pinnedBytes == charged && pixels[0] == 0xff1b0080u);
        area_info info;
        CHECK(get_area_info(target.area, &info) == B_OK && info.size == charged / (loop + 1));
        CHECK(PinnedFrameHaiku::create(8192, 4096, &target) < 0);
        CHECK(PinnedFrameHaiku::pinnedBytes == charged);
        CHECK(delete_area(clone) == B_OK);
    }
    CHECK(PinnedFrameHaiku::create(w, h, &transient) < 0);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
    puts("PASS 108 shared frames, damage, lifetime, bounds, budget and fallback");
}
""")
