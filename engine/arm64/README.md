# arm64 engine cross-build (Linux host)

These are the scripts, CMake toolchain and patches that built Summit's arm64
WebKit engine and its third-party libraries on the Linux workstation
(`/mnt/HaikuWork/build/summit-arm64`), committed so nothing the arm64 build
depends on lives outside git. They still assume the workstation layout
(`/mnt/HaikuWork/...`). The air/OS CI builds the engine's dependencies
with [its own recipes](https://github.com/airos-works/airos-ci/blob/main/summit/build-deps.sh).

For the manual build, unpack the OpenSSL, nghttp2 and curl archives from
`dependency-sources.txt` in `depbuild/`. Apply `patches/deps-haiku-arm64.patch`
with `patch -p1` from that directory before running either build script.
This supplies the OpenSSL target and keeps curl compatible with the older
Pi kernels that require `fcntl` to set nonblocking mode.

| File | What it is |
|---|---|
| `build-deps.sh` | cross-builds curl, OpenSSL, nghttp2, ICU, libxml2 and the other engine libraries into `deps/` |
| `dependency-sources.txt` | the source tarballs `build-deps.sh` used (versions and URLs) |
| `patches/deps-haiku-arm64.patch` | OpenSSL armcap SIGBUS fix and Haiku OS header; curl `SOCK_NONBLOCK` |
| `patches/webkit-arm64-haiku.patch` | the arm64 change still on top of `engine/patches/0001-haiku-port.patch`: WebExtensionContextAPITabsHaiku.cpp without Skia (the JavaScriptCore changes for ARM64Assembler.h, offlineasm/arm64.rb and MachineContext.h moved into the main patch on 8 October) |
| `execinfo/` | the small `backtrace()` library WebKit links on Haiku arm64 |
| `haiku-arm64.cmake` | CMake toolchain file for the cross build |
| `build-engine.sh`, `run-engine-build.sh` | memory-capped ninja runs of the engine build |
| `build-app.sh` | cross-builds the Summit browser against the engine |
| `hosttools-env.sh` | PATH for the host ninja/cmake/patchelf the scripts use |
| `rpi4-gl/haiku-arm64-gl.cmake`, `rpi4-gl/init-cache-rtc.cmake` | the Raspberry Pi GL + WebRTC engine configuration (Skia, GL compositing, WebGL, MEDIA_STREAM / WEB_RTC / MEDIA_RECORDER / WEB_AUDIO, FULLSCREEN_API and PDFJS **on**). Use this cache, not the summit-gl one, which turns WebRTC off. CI configures every architecture's released engine from it, and its values override OptionsHaiku.cmake's defaults: `tests/EngineOptions.cmake` (ctest `summit_engine_options`) checks that the options Summit needs stay on. |
