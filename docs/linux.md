# Summit for Linux

Summit for Linux is the same browser as on air/OS and Android: the same
engine (WebKit with Summit's patches, `engine/`), the same profile format and
browser logic (`src/core`), on WPE WebKit with an interface of its own for
each desktop:

- **GNOME** (and other GTK desktops): `summit-gnome`, GTK 4 and libadwaita
  (`linux/gnome`).
- **KDE Plasma** (and other Qt desktops): `summit-kde`, Qt 6 widgets
  (`linux/kde`).

Both share `linux/common` (windows, tabs, sessions, permissions, downloads,
zoom, the engine's settings) and use one engine build per architecture.

## Systems

| | Debian, Ubuntu | Fedora | Other distributions |
|---|---|---|---|
| Versions | Debian 13, Ubuntu 24.04 and later | Fedora 42 and later | glibc 2.39 and later (Arch, openSUSE Tumbleweed...) |
| Architectures | amd64, arm64 | x86_64, aarch64 | x86_64, aarch64 |
| Packages | `.deb` | `.rpm` | AppImage |

Everything is built on Ubuntu 24.04 (the oldest of these systems) in a
container, so what Summit links is never newer than any of them has.

There are three packages:

- `summit-browser`: the engine in `/opt/summit` (its processes, the libraries
  it brings, the `summit` launcher in `/usr/bin`), the desktop entry
  `works.airos.Summit`, icons and AppStream data;
- `summit-browser-gnome` and `summit-browser-kde`: the interfaces. Install one
  or both. With one installed, `summit` uses that interface everywhere.
  With both, it starts KDE on Plasma and LXQt and GNOME elsewhere.
  Quit Summit before switching interfaces with `SUMMIT_SHELL=gnome` or
  `SUMMIT_SHELL=kde`. An existing instance handles new windows.

The `summit` launcher first runs `/opt/summit/libexec/summit-open`
(`linux/launcher/OpenInRunning.cpp`, #748). When Summit already runs, this
small program hands it the addresses, `--new-window`, `--private-window` or
`--app=ID` over D-Bus (`org.freedesktop.Application`), with the desktop's
activation token. Loading the engine and the toolkit just to send that
message took about 90 ms. With anything else on the command line, or when
Summit does not run, it exits with status 3 and the interface starts as
usual, 10-15 ms later than without it.

Choose one command for your distribution and desktop. These examples
assume one x86-64 release in the current directory.

```sh
# Debian or Ubuntu with GNOME
sudo apt install ./summit-browser_*_amd64.deb ./summit-browser-gnome_*_amd64.deb
# Fedora Workstation with GNOME
sudo dnf install ./summit-browser-[0-9]*.x86_64.rpm ./summit-browser-gnome-*.x86_64.rpm
# Fedora KDE Plasma
sudo dnf install ./summit-browser-[0-9]*.x86_64.rpm ./summit-browser-kde-*.x86_64.rpm
# Fedora with both interfaces
sudo dnf install ./summit-browser-[0-9]*.x86_64.rpm ./summit-browser-gnome-*.x86_64.rpm ./summit-browser-kde-*.x86_64.rpm
```

The latest builds are on the [latest-linux release](https://github.com/airos-works/summit/releases/tag/latest-linux),
in the README and on the [download page of summitbrowser.works](https://summitbrowser.works/download/#linux),
which CI updates after every Linux build (`.github/workflows/linux.yml`, "Update the
website's download links").

### AppImage (other distributions)

For distributions without `.deb` or `.rpm` packages (Arch, openSUSE and the
others), each build also makes an **AppImage** per architecture,
`Summit-VERSION-x86_64.AppImage` and `Summit-VERSION-aarch64.AppImage`, on the
same latest-linux release: one file with the engine and both interfaces
(`summit` picks one as the packages' launcher does), started where it is:

```sh
chmod +x Summit-*-x86_64.AppImage && ./Summit-*-x86_64.AppImage
```

`tools/linux/appimage.sh` makes it after `package.sh`, from the same staged
tree, with what the packages take from the distribution instead taken from
Ubuntu 24.04's packages (unpacked for the architecture under
`$SUMMIT_LINUX_ROOT/appimage`): GTK 4.14 and libadwaita 1.5 (with GTK's
settings schemas, the Adwaita icons, gdk-pixbuf's loaders), Qt 6.4 with its
Wayland and X11 plugins (`bin/qt.conf`), bubblewrap and xdg-dbus-proxy, GIO's
TLS module and shared-mime-info's database for systems without them.
GStreamer 1.28, OpenH264, libde265 and PipeWire's plugin are built from source instead
(`tools/linux/build-media.sh`, into `/opt/summit-deps/media`, where the engine's
build does not look: the engine is built against Ubuntu 24.04's GStreamer, which
the .deb and .rpm use). They come with the plugins
Summit plays, captures and records with (VA-API, V4L2, VP8/VP9, AV1 with
libaom, libde265 for software HEVC playback (#1248), OpenH264 and FAAD2 for
H.264 and AAC, VisualOn's encoder for recording AAC, Opus, Vorbis, FLAC, MP3,
PulseAudio, PipeWire and ALSA). The AppImage omits gst-libav because FFmpeg
would pull in hundreds of libraries. PipeWire's plugin
is PipeWire 1.6's, built against 1.0.5: the library is the system's, and Ubuntu
24.04's plugin crashes or stops with some cameras. `AppRun`
(`linux/data/AppRun`) points GStreamer, GTK and gdk-pixbuf at them.

`appimage-plugins.py` stops the build when a GStreamer plugin is left out that
the engine or another plugin asks for by name (`LEFT_OUT` has the exceptions,
with their reasons). The AppImage start test records picture and sound
(#1129), checks HEVC playback without a graphics card and checks that a
truncated MP4 reports an error. Both decodebin and parsebin must forward
errors received during setup (#1271).
`check-bundled.py` reads the versions of GStreamer, OpenH264, libde265,
PipeWire's plugin and libjxl out of the finished tree and stops the build when one is not what the
scripts name. The packages' licences and notices are in
`share/doc/summit/packages`, the licences they refer to in
`share/doc/summit/common-licenses`, those of what was built from source in
`share/doc/summit/built`.

The system provides (the script's `HOST_LIBS`) glibc 2.39 or later and GCC
14's libstdc++ (as Ubuntu 24.04), GLib 2.80 or later, the graphics drivers
(Mesa's or NVIDIA's GL, EGL, GBM, Vulkan, VA-API), X11's and Wayland's client
libraries, fontconfig, FreeType, HarfBuzz, D-Bus, the sound servers' client
libraries and GnuTLS: what must match the system's drivers, servers and
configuration. libxkbcommon comes with Summit, because the libxkbcommon-x11 it
carries reads that library's private structures: beside a newer one from the
system the KDE interface ended at once on X11 (#926). Nettle and libglvnd's
libOpenGL come from the system where it has them (Debian's GnuTLS needs its own
Nettle 3.10) and from the AppImage otherwise (`lib/compat/SONAME`, which AppRun
adds to `LD_LIBRARY_PATH`).
Mounting needs FUSE 3 (`fusermount3`); without it,
`--appimage-extract-and-run`.

The engine is built for `/opt/summit` and finds its processes, its injected
bundle, the inspector and the sandbox's helpers below the folder it was loaded
from instead when it runs from elsewhere (`WTF::relocatedInstallPath`,
`Source/WTF/wtf/glib/Sandbox.cpp`); a copy of `/opt/summit` anywhere counts as
installed for the testing switches (`GateSandboxSwitches`). Web pages run in
the system's bubblewrap, or the AppImage's own, which needs unprivileged user
namespaces; Ubuntu's AppArmor allows them only to programs with a profile
(the `.deb` installs one), so on Ubuntu use the `.deb` (AppRun says so).

The AppImage carries its update information
(`gh-releases-zsync|airos-works|summit|latest-linux|Summit-*-ARCH.AppImage.zsync`,
the `.zsync` files are on the release): AppImageUpdate and Gear Lever update
it in place. Tested in Arch Linux and openSUSE Tumbleweed containers (both
interfaces, headless cage, WebGL 2, HTTPS without the system's
glib-networking, H.264, AAC, VP9, AV1 and Opus playable).

### Package repositories

Since 12 Dec 2026 (#481) the packages are also a **signed apt and dnf
repository**, so Summit updates with the system (`apt upgrade`, `dnf
upgrade`, GNOME Software, Discover). Installing `summit-browser` from a file
adds the repository and its key, as Chrome's packages do:

- `.deb`: `/etc/apt/sources.list.d/summit-browser.sources` (a conffile) and
  the keyring `/usr/share/keyrings/summit-browser.gpg`;
- `.rpm`: `/etc/yum.repos.d/summit-browser.repo` (`%config(noreplace)`,
  `gpgcheck=1`, `repo_gpgcheck=1`) and the key
  `/etc/pki/rpm-gpg/RPM-GPG-KEY-summit-browser`.

To add the repository before the first install:

```sh
# Debian, Ubuntu
sudo curl -fsSLo /usr/share/keyrings/summit-browser.gpg \
    https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser.gpg
sudo tee /etc/apt/sources.list.d/summit-browser.sources <<'EOF'
Types: deb
URIs: https://github.com/airos-works/summit/releases/download/latest-linux/
Suites: ./
Signed-By: /usr/share/keyrings/summit-browser.gpg
EOF
sudo apt update && sudo apt install summit-browser summit-browser-gnome

# Fedora
sudo curl -fsSLo /etc/pki/rpm-gpg/RPM-GPG-KEY-summit-browser \
    https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser.asc
sudo curl -fsSLo /etc/yum.repos.d/summit-browser.repo \
    https://raw.githubusercontent.com/airos-works/summit/main/linux/data/summit-browser.repo
# Choose one
sudo dnf install summit-browser summit-browser-gnome  # Fedora Workstation
sudo dnf install summit-browser summit-browser-kde    # KDE Plasma
sudo dnf install summit-browser summit-browser-gnome summit-browser-kde  # Both
```

(These files are the ones the packages install, `linux/data/summit-browser.*`,
so the package takes them over without a question.) Check the key's
fingerprint: **`EA93 3DAB BCC2 0A07 9F3A 13D2 33E7 7FEF F242 1CEF`**
(RSA 4096, "Summit Browser Linux packages (airos-works/summit)").

**Hosting.** GitHub release assets, which need no server of our own:

- apt reads a "flat" repository: `InRelease` (signed), `Release`,
  `Release.gpg`, `Packages(.xz)` sit in the `latest-linux` release beside the
  `.deb` files (`deb URL/latest-linux/ ./`).
- dnf needs its metadata in a `repodata/` folder under the base URL, so the
  base URL is `https://github.com/airos-works/summit/releases/download/` and
  the metadata is the release **`repodata`** (`repomd.xml`, signed as
  `repomd.xml.asc`); its package entries are `latest-linux/NAME.rpm`. Every
  `.rpm` is signed too.
- Checked on 12 Dec 2026 in containers on airos-summit against the live
  GitHub URLs: Ubuntu 24.04 and Debian 13 (`apt update`, `apt-get install
  --download-only`), Fedora 42 (dnf5 `makecache`, `download`, `rpm -K`:
  "digests signatures OK"); apt with another key refused the repository
  (`NO_PUBKEY 33E77FEFF2421CEF`).
- The repository holds the latest build only. While CI recreates
  `latest-linux` (a few minutes after each Linux build) `apt update` or `dnf`
  may fail once; the next try works. GitHub Pages (summitbrowser.works) was
  not used: apt can only fetch packages from the repository's own URL, Pages
  allows 100 MB a file and 1 GB a site, and the packages are 300 MB a build.
  A host of our own (e.g. `packages.summitbrowser.works`) would give nicer
  URLs and old versions; nothing else needs it.

**How CI makes it.** `tools/linux/ci-publish.sh` runs
`tools/linux/sign-repo.sh` on the build server (with `SUMMIT_SIGNING_DIR`, set
in `.github/workflows/linux.yml`): `rpmsign` signs the `.rpm` files,
`apt-ftparchive` writes `Packages` and `Release` (signed with gpg as
`InRelease` and `Release.gpg`), `createrepo_c` writes the dnf metadata
(`repomd.xml.asc`), and `SHA256SUMS` of everything is signed with Summit's
release key (`SHA256SUMS.minisig`, docs/updates.md › Signed releases). The
tools are on the server (airos-ci `server/setup-summit-server.sh`).

**The key.** In the key store on airos-summit.local,
`/data2/signing/` (mode 0700, the runner's user `ghrunner`; its `README`
says what each file is): `summit-linux-repo.secret.asc` (the secret key,
no passphrase: CI signs unattended), `summit-linux-repo.pub.asc` and
`summit-linux-repo.gpg` (public), `summit-linux-repo.revoke.asc` (the
revocation certificate). `sign-repo.sh` imports the secret key into a GnuPG
home of its own run, deleted when it ends. **Changing the key:** make a new
one there, commit its public half as `linux/data/summit-browser.{asc,gpg}`,
and sign with both for a while (installed systems trust the old key until a
package with the new one is installed; apt accepts `InRelease` signed by
either key in the keyring once both are in it).

The profile lives in the XDG folders: `~/.config/summit/profile.json` (the same
format as air/OS's and Android's: bookmarks, history, settings, sessions),
`~/.local/share/summit` (cookies, website data) and `~/.cache/summit`.
An older version of Summit opens a newer one's profile, but drops the settings
it does not know yet when it saves; they are back at their defaults after the
next update.

## Hardware acceleration

As on air/OS, pages, canvases and WebGL render on the GPU and video decodes in
hardware where the machine can:

- **Rendering**: the engine draws through EGL into DMA-BUF buffers (GBM) and
  the interfaces show them without a copy: GTK 4 as `GdkDmabufTexture` in a
  `GtkGraphicsOffload` (direct scan-out where the compositor can), Qt as an
  EGL image in its OpenGL context. Mesa (Intel, AMD, NVIDIA's nouveau/NVK,
  Arm's Panfrost and V3D, Qualcomm's Freedreno) and NVIDIA's own driver
  (with GBM, 495 and later) work. Without a GPU, pages render on the CPU into
  shared memory.
- **Only pages on screen have an OpenGL surface (KDE)**: a Qt OpenGL widget
  has a context, a picture and a depth buffer of its own for as long as it
  lives. So the page's widget (`WebViewWidget`) is a plain one that takes a
  canvas (`PageCanvas`) as it is shown and gives it back as it is hidden, and
  a window keeps one unused canvas for the next tab. Before, each tab that had
  been shown kept its own: with software drawing (Mesa's llvmpipe, Fedora 45,
  1280 × 800) the browser process had 546 MB with nine tabs and has 257 MB now,
  as with one. With a GPU most of it is graphics memory: 117 MB with nine tabs
  before and 50 MB now, as with one (Tesla P4, NVIDIA 580, `nvidia-smi`).
  GTK has one context for a window.
- **A new web process's empty first frame (KDE)**: when a tab moves to another
  site, the first frame of the new process can be all transparent. The canvas
  keeps its content and draws each frame over it, so the page before stays
  until there is something to show. It was black for a moment.
- **Loading keeps the page's size (KDE)**: the line of a loading page lies over
  the page's top edge (`LoadingLinePlace`). In the layout it took 2 pixels, and
  each page was laid out again as its load began and as it ended.
- **Painting with NVIDIA's driver**: pages are painted on the CPU and
  composited on the GPU. On the Tesla P4, MotionMark scored higher with CPU
  painting in 8 of 9 paired runs (medians 1729 against 1429), and scrolling
  was the same. `WEBKIT_SKIA_ENABLE_CPU_RENDERING=0` paints on the GPU.
  NVIDIA's 580 driver leaks a file descriptor each time one context waits
  again on the same EGL fence. GPU painting waited on an image atlas once for
  each tile drawn from it, so after 1024 descriptors the web process hung
  (MotionMark Images, #687). The engine now waits once per context.
- **When NVIDIA's driver runs out of contexts** (#755): the driver has a
  limited number of channels for the whole card (about 400 on a Tesla P4 with
  the 580 driver) and gives three to every thread that draws. A page's process
  takes six, so 60 to 70 pages with some other programs use them up. After
  that it still makes contexts, without an error, and crashes at the first
  larger drawing, fence or pixel buffer. So each process asks a new context
  before it uses it (`GLContext::currentContextDrawsSummit()`: a 16-byte buffer
  and one pixel, on NVIDIA's driver only). If the answer is no, the process
  keeps what it has and makes no more contexts on the card:
  - a page draws in software, with Mesa's `EGL_MESA_device_software`, when its
    compositor got such a context, at the start or when it makes a new one;
  - WebGL is refused (`webglcontextcreationerror`, or `webglcontextlost` when
    the GPU process refuses it), video frames go through memory, and canvases
    are painted on the CPU.

  An open page changes to software only when it loses its context (below) and
  gets no other one on the card. A playing video then gets new elements, and it
  asks for the change itself when it is the video that gets no context. The
  software renderer cannot read every picture in the card's memory. Such a
  layer, a WebGL canvas or a paused video, is left out: Skia would drop the
  whole frame. A WebGL canvas stays empty then, also when it draws again, the
  page is not always told, and after a reload it is refused WebGL. A page stays
  in software until its process ends. The log says "Summit GL: the graphics driver made a
  context that does not draw" once for each process. Tests:
  `SUMMIT_TEST_GL_BROKEN=N` treats a process's Nth context as such a one, on any
  driver; `SUMMIT_TEST_GL_BROKEN_GPU_PROCESS=N` sets another N for the GPU
  process.

  A Summit that is *started* when nothing is left crashed in GTK or Qt, before
  its first window. A crash in the first ten seconds, only with NVIDIA's
  driver, now starts Summit
  once more, with the same command line (`linux/common/StartGuard.cpp`). That
  start first asks the driver for six contexts, in a process of its own. If they
  do not work, everything draws in software until Summit is started again; if
  they do, it starts as usual. It happens once for each start, nothing is
  remembered, and the system still records the crash. The log says what was
  done. Test: `SUMMIT_TEST_START_BROKEN=1`, with `--testing`, lets that check
  fail; then send SIGSEGV to a Summit that is starting.
- **A paused video shows where it was moved to** (#898). Each jump queues a task
  for the compositor's thread that replaces the shown picture with a copy
  (`CoordinatedPlatformLayer::replaceCurrentContentsBufferWithCopy()`). When the
  compositor was busy, the task came after the jump's own picture and threw it
  away: the video went on showing the old one. After two jumps the second task
  replaced the first one's copy with nothing, and the place was empty. The task
  now knows which picture was the newest when it was queued, and leaves a newer
  one and an existing copy alone. This is WebKit's own code and needs no lost
  context, but one made it frequent.
- **A crash shows at once** (#845). The kernel closes a crashed process's
  connections when its core dump is written. With `systemd-coredump` that took
  64 seconds for a small page (Ubuntu 24.04, 4 processors): the tab looked
  frozen, and so did the window after a crash of Summit itself (63 seconds).
  - Reserved memory stays out of the dump (`OSAllocatorPOSIX.cpp`). JavaScriptCore
    reserves 4 GB for structures and 1 GB for the JIT and uses a few MB; the dump
    had 5.6 GB, nearly all of it zeros. `SUMMIT_FULL_CORE_DUMPS=1` leaves all
    of it in, for debugging JIT code or structures.
  - A crashing process makes a copy of itself that ends its connections as soon
    as the kernel has begun the dump (`AuxiliaryProcessMain.cpp`, and
    `linux/common/StartGuard.cpp` for Summit itself). Ended earlier, they made
    Qt exit before there was a dump. The dump goes on behind, with the stacks of
    all threads, and `coredumpctl` and the `crash_reports` tool have it as before.

  Not covered: a stack that overflows leaves no room for the handler. That
  crash shows when the dump is written.
  - Before that, a page's process that crashes writes a note for Summit's report
    (#956): the signal, code addresses and the list of loaded files, as Summit
    itself does (`core/CrashReport`). Its sandbox lets it write nowhere, so it
    gets a memory file of fixed size from the launcher (`--crash-note`). Summit
    reads it when the process has ended
    (`webkit_summit_take_web_process_crash_note`) and asks, in a bar, whether to
    send the report. Private and Tor windows never ask, nor do pages that are
    kept out of the history.
- **After a lost GL context** (#852; a GPU reset, or a driver that fails): the
  compositor makes a new context and paints the page again, as
  [on Android](android.md) (#402). On Linux the page stayed black with
  NVIDIA's driver, and only a part came back with Reload; with Mesa a playing
  video turned green. Textures of the lost context were used again by their
  numbers, which meant nothing in the new one, or another texture. Now:
  - the texture pool drops a lost context's textures and gives none to another
    context's group, and imported DMA-BUFs are imported again;
  - GStreamer gets a new GL display and context. A playing video goes on
    through new `glupload` and `glcolorconvert` elements, before its next frame
    or the format of its first one; a paused one decodes its frame again;
  - a WebGL canvas that does not draw again keeps its last picture. Without a
    graphics card WebGL shares its textures with the compositor instead of
    DMA-BUFs: it gets `webglcontextlost`, also when it does not draw again, and
    its old context no longer deletes the new one's textures. What the page draws
    once, in its `webglcontextrestored` handler, is shown; that first picture
    could be dropped before;
  - a 2D canvas loses its pixels, and the page is told (#867): `isContextLost()`,
    `contextlost` and `contextrestored`, also in workers and for an
    OffscreenCanvas. A page that draws in `contextrestored` has its picture back;
    one that prevents the default of `contextlost` keeps a lost canvas. A canvas
    made with `willReadFrequently` is not on the graphics card and keeps its pixels.

  Set `SUMMIT_KEEP_STILL_CANVASES=1` to keep a copy of a still 2D canvas
  on the raster thread (#933). After a second without drawing, that thread
  reads the pixels back once. A new drawing discards the copy. A successful
  restore leaves the pixels in place without a loss event. Recent drawings,
  failed readbacks and canvases without a copy keep the event behaviour above.

  This option is off by default because each copy costs a GPU readback and
  memory. Copies are limited to 8 MiB each and 32 MiB or 256 copies per
  process. Memory pressure clears them. To check recovery, open
  [canvas-still-loss.html](../tests/fixtures/canvas-still-loss.html) in a
  fresh process with the option and `SUMMIT_CANVAS_RASTER_LOSE_AFTER=40`.
  Look for the forced loss in the log and PASS on the page.

  A context that is lost while a frame is being drawn (a canvas's raster thread
  shares its objects) starts the repair right after that frame (#867). Before,
  the frame was never finished, and the page stood still for good. The
  compositor alone replaces its context: `skiaGLContext()` gives a new one to
  every other thread whose context is lost. When it did so here too, tiles
  could show a canvas's picture, and a 2D canvas could stand still until
  something else on the page changed.
  Tiles that are painted ahead, just out of sight, wait until there is a new
  context: without that the page's process ended when the driver refused the
  first new one.

  A paused video is decoded again where the page's last jump went (#898), also
  when that jump has no picture yet: the player's position is 0 until then, and
  the repair undid the jump. A context lost during a jump is repaired after it.

  Not repaired: a video that has ended stays empty until it is played again.

  Test: `SUMMIT_TEST_CONTEXT_LOSS_AFTER_FRAMES=N`, with
  `SUMMIT_TEST_CONTEXT_LOSS_MODE=refuse-once` to let the first new context fail,
  or `after-paint` for a loss after the Nth frame is painted, before it is shown.
- **The windows after a lost graphics device** (#899, `linux/gnome/GraphicsLoss.cpp`):
  GTK's Vulkan renderer only writes a warning then, and its windows stand still
  for good. Summit has GTK draw them with OpenGL from then on; an open menu
  closes. Tried with a simulated loss and software rendering only. Lost OpenGL
  contexts of the windows are not noticed, on neither desktop.
- **Painting without a GPU**: OpenGL then runs on the CPU as well. Skia paints
  the pages itself; only compositing goes through OpenGL. Each web process
  has one GL context fewer and compiles fewer shaders (#753).
  `WEBKIT_SKIA_ENABLE_CPU_RENDERING=0` paints through OpenGL.
- **Video**: GStreamer, with the system's hardware decoders: VA-API (`va`
  elements: Intel, AMD), NVDEC (`nvcodec`, with NVIDIA's driver), V4L2 (ARM
  boards' stateful and stateless decoders). Decoded frames reach the
  compositor as DMA-BUFs. A plain `<video src>` plays through GStreamer's
  playbin, which shows a decoder's output to the video sink only after the
  decoder has chosen its format, and until then answers the decoder's
  questions about the sink's formats but not about its buffers. V4L2
  stateless and VA-API decoders that chose DMA-BUFs then refused to go on
  without being told that frames may carry their own layout (`GstVideoMeta`),
  and H.264, HEVC, AV1 and MPEG-2 videos failed to load. The engine now says
  so for the sink, which reads it (MSE, through playbin3, was not affected).
  The `summit` launcher enables WebKit's HLS and DASH demuxers and selects
  playbin for regular playback even on GStreamer 1.28 and later (#700).
  Direct streams need the `hls` and `dash` plugins from gst-plugins-bad.
  The AppImage carries both. Media Source, blobs and MediaStream still
  use playbin3. See the [direct streaming test](streaming-media.md#direct-streaming-test).
  FFmpeg's decoders (gst-libav) hold back the last pictures they are given,
  so the engine empties them when no new video arrives. That also costs them
  the pictures the next ones build on. The engine now does it only when the
  video it has is about to run out, and then has the pictures since the last
  key frame decoded again, unseen. Before, live streams that come in small
  pieces (Twitch) ended with "Failed to send data for decoding" (#895).
  Fedora's own Mesa leaves out H.264 and HEVC in
  VA-API (on Fedora 45 the workstation's GeForce offers only MPEG-2): for
  them install `mesa-va-drivers-freeworld` from RPM Fusion. Intel's driver
  comes with Fedora (`libva-intel-media-driver`, built without Intel's
  non-free kernels; RPM Fusion's `intel-media-driver` is the full build).
  On the CPU, Fedora decodes H.264 with `gstreamer1-plugin-openh264`,
  which comes with a stub library (`noopenh264`) that decodes nothing.
  GStreamer lists its decoder all the same, so sites were told that Summit
  plays H.264: on a Framework laptop (Fedora 45, Radeon 840M) Reddit's
  videos ran over a black picture. Summit asks the library for a decoder
  when it starts (`OpenH264IsStandIn`, `linux/common/VideoDrivers.cpp`)
  and leaves a stub out, so sites that also have VP9 or AV1 send those. What
  is still missing is said, and can be installed: [Video codecs](#video-codecs).
- **Video on nouveau** (NVIDIA cards without NVIDIA's driver): frames reach
  the engine in GL memory, not as DMA-BUFs, because software-decoded frames in
  system-memory DMA-BUFs (GStreamer's udmabuf) show as garbage, seconds late.
  Video is decoded on the CPU by default: the VA-API decoders (H.264, MPEG-2
  and VC-1 on Kepler and older, with NVIDIA's extracted firmware; VP9 and AV1
  are always decoded on the CPU) need fixes that no distribution ships yet,
  and without them they fault the GPU and crash the process that decodes. With
  the fixes, `SUMMIT_NOUVEAU_VIDEO=1` uses them
  (`linux/common/VideoDrivers.h`):
  - Linux: 0820004c342a ("drm/nouveau/fifo: map Kepler video engine contexts
    non-privileged", Linux 7.4) and the pre-GA100 non-stall event fix, not
    upstream (airos-works/linux-drm d39d06f0d). Without the second, decoding
    stalls 30 s on its first CPU wait and fails.
  - Mesa 26.1, and ad784a5ac2f and f6f4f55b302 (nv50/nvc0 clears, on Mesa's
    main branch, in no release yet).
- **Video with NVIDIA's driver**: GStreamer's NVDEC decoders (`nvcodec`, in
  `gstreamer1.0-plugins-bad` and Fedora's `gstreamer1-plugins-bad-free`)
  decode what the card can (Pascal: H.264, HEVC and VP9; AV1 from Ampere on)
  through CUDA. CUDA needs `/dev/nvidia-uvm`, which the web process sandbox
  now includes; without it video decodes on the CPU. Frames reach the engine
  through system memory: NVDEC hands frames over in GL memory only to desktop
  OpenGL contexts, and the engine draws with OpenGL ES. Summit keeps its own
  GStreamer registry (`~/.cache/summit/gstreamer-1.0`). GStreamer records
  there what each plug-in offers, and keeps a plug-in that found no hardware
  empty until the plug-in's file changes. Builds before the sandbox fix
  scanned NVDEC in the sandbox and recorded that in the registry that every
  GStreamer application shares; if other applications no longer decode on an
  NVIDIA card, delete `~/.cache/gstreamer-1.0` and GStreamer rebuilds it.
  Measured on a Tesla P4 (driver 580): 1080p30 H.264, HEVC and VP9 take 0.18
  to 0.21 of a core in the web process, against 0.7 to 1.3 decoded on the
  CPU. nvidia-vaapi-driver (VA-API on NVDEC) does not avoid the copy either:
  GStreamer's `va` decoders use it only with `GST_VA_ALL_DRIVERS=1`, then
  decode at about 200 fps, but offer system memory only (the driver reports
  no DRM PRIME surfaces), so Summit leaves VA off on NVIDIA's driver.
  VP9 with 10 bits (profile 2, HDR videos) is decoded on the CPU on Pascal
  cards: NVDEC gives wrong colours for it there, in GStreamer alone too
  (Tesla P4, driver 580, GStreamer 1.28.2). VP9 with 8 bits stays on the
  card. Newer cards were not tried and use NVDEC for both;
  `SUMMIT_NVIDIA_VP9_8BIT_ONLY=1` puts 10 bits on the CPU there too, `=0`
  uses NVDEC on Pascal.
- **WebRTC** uses the same encoders and decoders, and PipeWire for cameras and
  screen sharing (through the desktop portal). A call or recording that uses
  `canvas.captureStream()` still gets frames when the page stops painting
  in the background, as long as the page keeps drawing. To check this, serve
  `tests/fixtures/canvas-background-call.html` on localhost, wait for the
  two peers to connect and switch tabs. Repeat with `?webgl` (#1095).
- **MediaRecorder** writes the duration of a completed MP4 or WebM into its
  header before delivering the recording in one piece. The duration excludes
  pauses. If a timeslice or `requestData()` already delivered the header,
  the player can still discover the duration in stages (#1110).

## Privacy

The protections are air/OS's, on the WPE engine (#483,
`linux/common/Protections.cpp`, `Browser.cpp`): the built-in ad and tracker
blocker, fingerprinting protection, link tracking protection (Brave's lists,
fetched again weekly into `~/.local/share/summit/link-privacy`, the built-in
copies until then), Global Privacy Control, hardened mode, HTTPS-Only,
certificate exceptions and bounce tracking protection.

- **Log messages** say what happened, not where: `[site]`, `[address]` and
  `[not shown]` stand for names. `SUMMIT_LOG_NAMES=1` writes the names and a
  few more messages; an installed Summit needs `--testing` with it. In the
  code every text in a message is marked as a name or as plain words
  (`core/LogText.h`); `tools/test_log_names.py` fails for one that is not.
- **Off-the-record visits** (#345, as air/OS's; docs/off-the-record.md): a
  site that asks for it (Brave's list, `~/.config/summit/request-otr.json`, or
  `Request-OTR: 1` on https) shows *Visit Off the Record?* first; *Visit Off
  the Record* puts the tab in an ephemeral session of its own for that site,
  recorded nowhere, until it leaves the site or closes; *Visit Normally* does
  not ask again for the host until Summit quits. Reload Off the Record (tab
  and page menus) does the same for any site. An off-the-record tab shows an
  *Off the Record* button whose menu ends the visit.
- **Blend in** (#472, as air/OS's; Preferences › Privacy, off by default):
  pages fingerprinting protection covers get Safari's user agent on macOS
  (`navigator.platform` MacIntel, as `navigator.vendor` is already Apple's:
  `NavigatorBase` follows the agent, as on air/OS), and the whole normal or
  private session gets English (US) as its only language
  (`navigator.languages` and `Accept-Language: en-US,en;q=0.9`, the network
  settings' `"blendIn"`), a site with protection off included, so the
  language does not change from site to site. Protected pages also
  [match a known VPN or manual proxy time zone](vpn.md#match-the-exit-time-zone-520).
  Pages told they run on a Mac
  get Control as `metaKey` and Super as `ctrlKey` (`WebPage::keyEvent`,
  `SummitMacModifiersWPE.h`), so web apps' Mac shortcuts come from Ctrl, and
  editing keys still work (Ctrl+A, Ctrl+B: the editor swaps them back). A
  user agent preset you chose wins over it; Tor windows have their own. Super
  with a letter types nothing on any page, as other Linux browsers. Test:
  `kit/ui/steps/blend.txt` (2026-12-14, GNOME and KDE: Safari agent, MacIntel,
  en-US in `navigator.languages`, page and `fetch()` headers; Ctrl+K reaches
  the page as metaKey, Ctrl+A then Ctrl+B bolds; with the site's protection
  off its own agent and still en-US; with Blend in off nothing changes).
- **The shield** (a button left of the bookmark star, with the count of
  trackers and ads stopped on the page) opens a panel for the page's site, as
  air/OS's: shields for this site (off: nothing blocked or changed there), the
  blocker's level, cross-site cookies (Block or Allow), fingerprinting
  protection, hiding cookie notices, removing tracking parameters, Block
  scripts, Only HTTPS (with what the page's connection is under it), hardened
  mode, what happens when its tabs close (below) and **Forget This Site**
  (its cookies, storage and cache, history, downloads list entries and every
  choice the profile keeps for it; saved passwords stay; its open tabs start
  anew, and so do its frames in other pages, as far as the page they are in
  can reach them). That is the whole site
  with every host under it, as its data is kept: from mail.example.com the
  question names example.com. **Compatibility
  mode for this site** (#628, at the top) turns the site's protections and
  extensions off at once (extensions through the engine's
  `setExtensionsOffForSite`: no content scripts, webRequest or rules there),
  with Reset to undo it ([content-blocker.md](content-blocker.md#compatibility-mode-628)).
  Changes are saved in
  the profile (`siteShields` and the lists beside it) and the site's pages
  load again. The shield also lists [what scripts read](fingerprinting.md#the-access-ledger-471)
  by script site. A possible fingerprinting attempt counts once in the
  Privacy Report for each script site that reads three different features
  on a normal page (#545). Private windows show the counts but their site's choices are
  made in a normal window. Block scripts gives the site's pages a second
  `WebKitSettings` with JavaScript off, swapped in as a main-frame navigation
  to the site is decided (`Browser::applySitePolicies`): the page's own
  scripts do not run and its `<noscript>` content shows, while Summit's script
  worlds and extensions' content scripts still run (as Safari's
  `allowsContentJavaScript` on air/OS). **Cross-site cookies: Allow** (and
  shields down) exempts the site from "Prevent cross-site tracking"'s
  third-party cookie blocking: what its pages embed keeps its cookies, in
  requests and `document.cookie`, and `requestStorageAccess()` resolves at
  once. Other sites still block them. The normal session gets the sites from
  the profile (`crossSiteCookieSites`, `Browser::applyCrossSiteCookies`)
  through the engine's `webkit_summit_network_session_set_cross_site_cookie_sites`,
  which makes them the data store's persisted sites as air/OS does
  (`WebsiteDataStore::setPersistedSiteURLs`); private windows do not take
  them (#463). Forget This Site removes the exception.
- **Private windows** (#463, #758): private windows, off-the-record visits and
  Tor windows always prevent cross-site tracking and protect against
  fingerprinting, and block trackers at least at Standard, whatever
  Preferences says. `core/ExtensionPrivacy.h` (`...InForce`) decides what is in
  force, as on air/OS; code that gives a session its protections asks it and
  does not read the profile's field.
- **Block Element…** (#320, the page's context menu; `linux/common/ElementPicker.cpp`)
  runs the blocker's picker (`resources/content-blocker/picker.js`) in the
  page's isolated world `summit-picker`: an overlay outlines what is under the
  pointer, a click or Enter picks it, ↑ and ↓ choose a larger or smaller
  element, Esc cancels. A dialog then offers the candidates as
  `host##selector` rules (most specific first, with how many elements each
  matches), to choose, edit, Preview (hides what the rule matches) and
  Create, which adds the rule to **My filters**
  (`~/.local/share/summit/content-blocker/my-filters.txt`; Preferences ›
  Privacy › My filters edits them, naming the lines Summit cannot apply). The
  lists are converted and compiled again (some 12 seconds); until then the
  picker keeps a rule for the page's site hiding its elements there. The
  engine drops a named script world nothing refers to between evaluations,
  so each page's content manager registers a handler in the picker's (and
  translation's) world to keep it.
- **Forgetting sites** (#328, #952, Preferences › Privacy › History and Data;
  `linux/common/SiteForgetting.cpp`, `linux/gnome/SiteDataPreferences.cpp`,
  `linux/kde/SiteDataPreferences.cpp`): with "Forget sites when their last tab
  closes" on, or "Forget this site" chosen in a site's shield, its cookies,
  storage and cache go 30 seconds after its last tab closed (or went to
  another site). Pinned tabs count as open, and so do those of the session
  that the next start opens again, or that Safe Mode keeps until it is
  restored. Private and off-the-record tabs count for nothing. Quitting forgets the others at once;
  `sites-to-forget.json` beside the profile notes them while they are open, so
  that the next start forgets them after a crash. "Sites to keep" (the
  shield's "Keep it") are never forgotten and keep their cookies when Summit
  clears data as it quits. A choice counts for the site's whole data, which
  is one registrable domain's. "Site data" lists the sites that have
  something stored, containers' included, with a button to remove it; sizes
  are the cache's, as the engine measures no others.
- **Filter lists** (#939, Preferences › Privacy; `linux/gnome/FilterLists.cpp`,
  `linux/kde/FilterLists.cpp`, their texts from `core/FilterListText`): every
  list Summit offers with its number of rules, its last update and a switch,
  Update for one or all of them, and lists of your own from an address or a
  file, which can be removed again. A list that cannot be fetched says why,
  and the copy from before stays in use. Above it are the switches for cookie
  notices, chat widgets, social buttons and newsletter pop-ups, which turn the
  lists for these on and off. A change is converted and compiled in the
  background; open pages have it after Reload. Downloads are Summit's own
  connections: they go through the proxy, and none is made while Filter list
  updates are off there.
- **HTTPS-First** (#160) is the engine's, always on as on air/OS
  (`SummitWebPagePreferences`; `SUMMIT_HTTPS_FIRST=0` turns it off). http
  addresses are tried over HTTPS first and loaded over http when that fails.
  **HTTPS-Only** (#343; Preferences › Privacy › Security "Always use HTTPS",
  or for one site with the shield's Only HTTPS, which can also turn it off
  for one site) sends a main-frame navigation to an http address (a redirect
  to one too) to its https address instead (`Browser::httpsOnlyAddress`, core/HttpsOnly.h).
  That load has no fallback. When it fails, a page explains it and offers
  **Continue to the http Page**, which lets that host's http pages through
  until Summit quits; other hosts of the site ask for themselves. A form sent over http is stopped at that page, and so
  is a site whose https address keeps redirecting to http. Tor
  windows are always HTTPS-Only ([tor-windows.md](tor-windows.md)). The
  engine's own `upgrade-to-https-policy` is not used: with HTTPS-First on,
  WebKit falls back to http even under its error-on-failure mode. HTTPS-Only
  leaves this computer, the local network (single-label names, `.local`,
  `.lan`, `.home.arpa`, `.internal`, addresses) and onion sites alone.
- **Certificate exceptions** (#409): a page whose certificate fails
  verification shows why ("it is not signed by an authority Summit trusts",
  "it has expired", ...) and offers **Continue to host**. In a normal window
  the certificate (its SHA-256) is kept in the profile for a week
  (`trustedCertificates`) and applies to private windows too. A private
  window's choice lasts as long as its session. When the host later shows
  another certificate, the page says that the site's identity has changed.
  A kept certificate is given to the engine
  (`webkit_network_session_allow_tls_certificate_for_host`) the first time a
  page meets it in a run. Preferences › Site Permissions › Accepted
  certificates lists them (site, when, subject) with Remove and Remove All.
  The engine cannot take back a certificate it was given, so a removed one is
  refused again from Summit's next start. Forget This Site removes the site's
  certificates too.
- **View Certificate…** (the shield panel of an https page), as air/OS's
  Connection security window: whether the connection is verified (or the
  certificate was accepted with an exception, and why it failed), who it is
  issued to and by, the names it is valid for, its dates (UTC) and its SHA-256
  fingerprint (`Browser::certificateSummary`). Test: `kit/ui/steps/cert.txt`.
- **Certificate Transparency and revocation** (#408): a certificate from a
  public root must carry SCTs from known logs as Chrome's policy says
  (air/OS's check; the list is built in and written to `ct-logs.cnf` in the
  profile's data folder). One that does not gets the same page, with "it was
  not publicly logged as browsers require (Certificate Transparency)", and
  can be continued past like the others. GnuTLS checks a stapled OCSP
  response itself ("it has been revoked") and refuses a must-staple
  certificate without one. See link-and-network-privacy.md.
- **Authorities added to this computer** (#1058; Preferences › Privacy
  "Trust certificate authorities added to this computer", off by default):
  Summit trusts its own list (`resources/ct/roots.pem`). With the switch on,
  the authorities in the folders where the distributions keep added ones
  (`/usr/local/share/ca-certificates` and those of Fedora, openSUSE and
  Arch) are trusted too, if the computer's own list has them
  (`common/LocalAuthorities.cpp`). Summit's list and theirs go into
  `tls-roots-local.pem`, which the network process reads once: a change
  counts from the next start. Private windows trust them too. Tor windows
  never do: their network process (#515) gets `tls-roots.pem`, and no other
  session's settings. The certificate's page names such an authority.
  Certificate Transparency isn't asked of them; cut-off dates and blocked
  certificates hold for all.
- **Bounce tracking** (#326; Preferences › Privacy "Forget sites that pages
  only bounce through", on by default): as air/OS's, with the reports made
  by the application (`Protections::navigationDecided`). A main-frame
  navigation that a server redirect, or a page moving on by itself, takes
  across sites marks the site it left as a bounce. A click or key press in
  the site's pages, a link followed or a form sent from it, or an address
  typed to it marks it as acted on (remembered for 45 days). Every ten
  minutes, sites bounced through at least an hour earlier lose their
  cookies, storage and cache, unless one of their tabs is open or they are
  kept signed in. The WPE engine cannot say whether tracking prevention saw
  the user interact with a site (air/OS asks it). Instead, the first run
  counts the sites of the last 45 days' history as acted on, so that a
  sign-in provider a page redirects through is not forgotten at once. The
  state is in `~/.local/share/summit/bounce-sites.json`. It is cleared with
  the history and the website data (`Browser::clearBounces`).
- **Clear History and Website Data** (Preferences › Privacy, Ctrl+Shift+Delete)
  clears the browsing history, cookies and website data, the cache
  and the downloads list of a time range or of all time, in normal windows;
  Preferences can also clear them when Summit quits. A time range goes by site
  (#1007, `src/core/SiteForgetting.h`): a site first used within it loses its
  cookies, its data, its sign-ins and its permissions; a site used before keeps
  all of them, so nobody stays signed in with half of a site's data. The history
  and the dates of the cookies say when a site was first used, third parties'
  sites included; where nothing is known, the site counts as used before. "Also
  for sites you already used before" clears the cookies and data of those used
  within the range too, except on sites kept signed in. Clearing all time
  signs out even those. The names and passwords typed for a site's sign-in
  questions go with its cookies, those typed for proxies whatever the range,
  except those remembered in the keyring. Forget This Site and
  clearing one site's data forget those of that site's hosts. From the cache goes
  what was stored in the time range. Clearing the
  history, also a time range, empties the Back and Forward lists of the open and the
  sleeping tabs; the pages that show stay (#915). Forget This Site does so in tabs whose
  list leads to the site. What is cleared from the
  history, Forget This Site and a removed certificate exception also leave
  the profile's backup copies (`profile.json.1` and the daily
  `profile-backup-*.json` ones), and its damaged copies are deleted: the
  profile is saved first, then the copies are scrubbed
  (`Browser::saveAndScrub`, as air/OS's `SharedProfile`). One page removed from
  the history and a deleted container leave `profile.json.1` only; the daily copies
  have them until they go, after three days. The copies also get the tabs open now
  in place of those open when they were made. The engine's store of site icons
  (`icondatabase` in the cache folder, the profile's and each container's) keeps
  every page's address beside its icon, so it is emptied whole with any of these,
  its write-ahead log too; the icons come back with their pages. The mark
  `summit-cleared` in the folder says that nothing cleared is left: without it,
  after a sudden stop or once after an update, the folder is deleted at the
  start, before the engine opens it (`linux/common/SiteIconStore.h`).
- **Containers** (#528, as air/OS's and Firefox's; docs/webextensions-containers.md).
  A container's tabs keep their own data, apart from the profile's and from
  each other's: cookies, site storage (local storage, IndexedDB, service
  workers, caches), the HTTP cache and HSTS. A new profile has Firefox's four
  containers (Personal, Work, Banking, Shopping).
  - **Opening tabs in one.** GNOME's main menu and KDE's File menu have **New
    Container Tab ▸**, and a link's menu has the containers under
    **Open Link in ▸**.
  - **What stays in the container.** Links, pop-ups, Open Link in New Tab,
    Duplicate Tab and tiled tabs stay in the page's container, and the
    session restores each tab into its container.
  - **How a container tab looks.** GNOME marks the tab with a dot of the
    container's colour and KDE with a line along the tab's bottom. Both
    show the container's name before the address field. A temporary
    container's tab has a ring (GNOME) or a dashed line (KDE), and its chip
    is dashed.
  - **Temporary containers** (#634, as air/OS's): **New Temporary
    Container** in New Container Tab ▸, the + button's right-click menu
    (which also has New Tab Without Container, the containers and Manage
    Containers…), a link's **Open Link in ▸ New Temporary Container** and the
    tab menu's **Reopen in ▸**. Each gets a new container with a random name
    and colour; it and its data go a few seconds after its last tab and the
    closed tabs that remember it are gone (closed tabs keep it two minutes).
    At the next start the last run's temporary containers are removed; a
    restored session's tabs get new, empty ones (`Browser::newTemporaryContainer`,
    `linux/common/Containers.cpp`).
  - **New tabs open in** (Preferences › Containers): no container, a new
    temporary container, or a container, for New Tab, Ctrl+T and the + button
    only; links keep their page's container.
  - **Website rules** (#635): the tab menu's **Always Open This Site in ▸**
    or a container's Sites in Preferences. A main-frame navigation to the
    site (and its subdomains) opens in a new tab of its container, once: the
    moved tab's loads and redirects stay there until the user navigates in
    it. A form's navigation is not sent again; a notice bar offers the
    address in the container. Reload, back/forward and session restore are
    not moved.
  - **Preferences › Containers** makes, renames, recolours and deletes
    containers, edits their sites, shows and clears each one's website data,
    with no extension installed.
  - **Own history** (#1318, Preferences › Containers, off at first). The pages
    visited in the container's tabs, their suggestions in the address field,
    where typed addresses led and what is typed into forms are then the
    container's alone, and the shared ones don't show there. Spaces that use
    the same container share them. It begins empty. Turning it off asks
    whether its pages go to the shared history or are deleted. The History page
    then has a choice (all, the shared one, or one container's), and the
    containers' pages have its name and a dot of its color. Clear History clears all of
    them unless one is chosen; clearing on quit and Forget This Site always
    cover all, and deleting the container deletes its history.
    Closed tabs, bookmarks, zoom, permissions and downloads stay shared. It is
    not synced, and neither are the open tabs of such a container. Extensions
    with the history permission see the shared history only; one that clears
    the history clears all. Hardened mode for unfamiliar sites counts visits in
    the shared history only. The files are `own.json` and `form-history.json`
    in the container's data folder, and `containers/own-history.json` notes
    which containers have one (`src/core/ContainerHistory.h`,
    `linux/common/ContainerHistory.cpp`). An older version of Summit leaves
    them alone and writes the pages it visits there to the shared history.
  - **Private and Tor windows** have no containers, and their menus don't
    offer them.
  - **Shared on purpose, as in Firefox.** Saved passwords, bookmarks,
    history (unless the container has its own), Preferences, per-site shields
    and permissions, certificate exceptions and the extensions are the
    profile's and serve every container. A container separates sites' data; it
    doesn't hide its open tabs from the others or from extensions. It is
    not a separate profile (that's `--profile`, below) and not a private
    window.
  - **In the code.** `Browser::session(isPrivate, tor, container)` makes a
    persistent `WebKitNetworkSession` for each container on first use, in
    `<data>/containers/<id>` (cache in `<cache>/containers/<id>`). The list
    is `<data>/containers/containers.json`, in air/OS's format. One that can't
    be read (#1381) is kept as `containers.json.unreadable`, a notice says so
    once, and Summit goes on with its last copy or the containers it begins with.
    `profileSessions()` (the normal session and each open container's) is what
    settings, the content blocker's and fingerprinting's site table
    (Protections), hardened mode, cross-site cookie sites, the proxy,
    and Secure DNS go through. Clearing data, clearing on quit and Forget
    This Site also open containers that have data from a previous run
    (`sessionsForClearing()`).
    Extensions' `browsingData` without a store clears every container's
    data, as Firefox's does. The engine attaches a container's session to
    the extensions
    (`webkit_summit_extensions_attach_container_session`), so content
    scripts, webRequest and the action buttons work in its tabs.
    `SUMMIT_CONTAINERS=0` starts without containers.
  - Extensions' `contextualIdentities` and `cookieStoreId`, as air/OS's: the
    engine keeps the list (its `ContextualIdentitiesHaiku`, over
    `<data>/containers`, given by `webkit_summit_extensions_set_containers`)
    and asks the browser for a container's session, which
    `webkit_summit_network_session_new_for_container` makes with the
    session "firefox-container-<id>" names. So container tabs report their
    `cookieStoreId`, `tabs.create` and `windows.create` open tabs in a
    container, `cookies` reach each container's store, and extensions make,
    rename, move and remove containers (Multi-Account Containers manages
    them too). The browser's own changes go through the engine's
    `createContainer`, `updateContainer` and `removeContainer` ops, so
    extensions get `contextualIdentities` events for them.
    The browser reads the list again on each change (`wxct`); a removed
    container's tabs close and its data goes. Test: `kit/ui/steps/ctx.txt`
    (fixture `www/ctx.zip`).
- **Copy Clean Link** (Ctrl+Shift+Alt+L; menu › Print, Save and Share on GNOME, Edit on KDE) copies the
  address without its tracking parameters. Every other copy is clean too
  while Remove tracking parameters is on; a link's or the page's context menu
  then has Copy Original Link or Copy Original Address where they differ, and
  Copy Clean Link while the setting is off (#822,
  `docs/link-and-network-privacy.md`).
- **Copy Address** (Ctrl+Shift+C), **Copy as Markdown** (Ctrl+Shift+Alt+C)
  and **Copy Link with Highlight** (also in the selection's context menu),
  beside Copy Clean Link, as air/OS's (#644,
  `docs/link-and-network-privacy.md`).
- **Questions before something is lost for good** (#834, as #806's): deleting a
  profile, a container or a bookmarks folder, clearing a container's data, a
  site's form history or the shortcuts, removing a password, a passkey or an
  extension, stopping a page's change tracking and replacing the agent server's
  access token ask first. Cancel is the default button and what Escape does, so
  Return alone never deletes (`linux/gnome/ConfirmLoss.h`,
  `linux/kde/ConfirmLoss.h`). A single bookmark goes without a question.
- **When Summit quits, clear** (Preferences › Privacy): history, cookies and
  website data, cache, the downloads list. Quitting waits up to two seconds for
  the network process. `clear-on-quit.json` beside the profile notes the choices
  while Summit runs, so what was not cleared, after a crash or a kill all of it
  (#819, `src/core/QuitClearing.h`), goes at the next start: pages wait for
  that, ten seconds at most. Logging out (SIGTERM), SIGINT and SIGHUP quit as Quit
  does.
- **Logging out of GNOME** (#842, `linux/common/SessionEnd.cpp`): the display
  can be gone before SIGTERM comes, and changes are saved up to two seconds
  after they are made. So both interfaces register with
  `org.gnome.SessionManager` where one is running. They save when it asks
  whether the session may end (the answer is always yes, at once), and quit
  when it ends, answering when all is saved or after two seconds. A logout that
  is called off changes nothing.
- **Saved passwords** (#487, `linux/common/Passwords.cpp`): a helper in a
  script world of Summit's own (`resources/autofill/summit-autofill.js`, the
  one Android uses; pages cannot reach it) reports the focused login form of
  every frame with the frame's own origin. After a sign-in Summit asks "Save
  the password for site?"; Save puts it in the desktop keyring through
  libsecret (loaded at run time, as the extension secrets are; schema
  `works.airos.Summit.FormPassword`, one entry per origin). With a login form
  focused and accounts saved for its origin, a key appears at the end of the
  address field; choosing an account fills that form's frame only. Private
  windows fill but never save. Without a keyring (no Secret Service) nothing
  is saved or offered. In a field for a new password (marked
  `autocomplete="new-password"`, or a password and its repetition) the same
  key offers **Use a Strong Password** (#953, `src/core/PasswordSuggestion`):
  20 characters, or what the site's `passwordrules`, `minlength` and
  `maxlength` allow. It fills the field and its repetition and is saved
  without a question when the form is sent; not in private windows, without a
  keyring, or where saving is off. Preferences switches it off (**Suggest
  strong passwords**). The offer also has **Never for This Site** (the
  profile's `passwordNever`, as air/OS's). Preferences › Passwords and AutoFill ›
  Passwords, as air/OS's Preferences › Browsing › Passwords: "Offer to save
  passwords", the saved accounts with Show Password and Remove, the sites
  saving was refused for, **Import…** (Firefox and Chrome CSV exports),
  **Export…** (warned first; `url,username,password`, written 0600) and
  **Check Passwords…** (weak and reused passwords here, and on request Have I
  Been Pwned's range API: 5 characters of each SHA-1 leave the computer;
  `src/core/PasswordHealth.cpp`). Listing needs libsecret 0.19 or later.
  The keyring is the protection at rest: Linux has no primary password of
  Summit's own. As on air/OS (#421), Show Password and Export ask for a
  finger first where fprintd knows one ("Touch the fingerprint reader to
  show the password"); a confirmation lasts five minutes
  (`Fingerprint::confirmationNeeded`). Tests `pw-finger.txt`,
  `pw-finger-kde.txt`. Passkeys and security keys are air/OS's (next item). Tests:
  `kit/ui/steps/pw1.txt`, `pw2.txt`, `pw-kde.txt` (image
  `summit-uitest:keyring`, with gnome-keyring and secret-tool).
- **TLS client certificates** (#486). For the selected tab's own HTTPS
  origin, both desktops ask before opening a file chooser. Use a PEM file
  containing the certificate and its unencrypted private key. Cancel to
  continue without a certificate. Requests from other origins cannot open
  the chooser. The UI passes a nonpersistent WebKit credential to the
  sandboxed network process. The TLS session can resume without prompting
  again. Summit saves neither the path nor the credential and never
  consults the password keyring for this request. Hardware tokens and PIN
  prompts for TLS are unsupported. Run `python3 linux/tests/client-certificate.py`
  for a loopback test with disposable certificates.
- **Passkeys and security keys** (#111, 15 December 2026, as air/OS's; see
  webauthn-passkeys.md, "On Linux"). The engine is built with
  `ENABLE_WEB_AUTHN` (build-engine.sh; the option was off in CI's cached
  configuration, so `OPTIONS_VERSION` in the stamp forces a reconfigure) and
  `USE(SUMMIT_PASSKEYS)`: air/OS's authenticator itself
  (`UIProcess/WebAuthentication/haiku/*`) over a small shim of the Haiku
  classes it uses (`wpe/PasskeyShimWPE.h`), security keys through hidraw
  (`wpe/HIDDeviceLinux.cpp`). `linux/common/Passkeys.cpp` keeps the records
  in the keyring (schema `works.airos.Summit.Passkey`; the record is the
  engine's, base64), fetches related origins (`/.well-known/webauthn`, https
  only, through Preferences' proxy, never from a Tor window) and asks: the
  window's passkey prompt (create, sign in with an account menu, "no
  passkey", a security key's touch, PIN, new PIN and account, with the
  key's progress), the passkeys in a sign-in field's AutoFill list
  (conditional mediation), a passkey without a prompt right after a sign-in
  with a saved password (conditional create), and the notices when a site
  changes its passkeys or nobody answered. Preferences › Passwords and AutoFill ›
  Passwords lists them ("Passkey: *account*") with Remove. Where fprintd
  knows a finger of the user, the finger confirms, as air/OS's fingerprint
  reader does (15 December; `linux/common/Fingerprint.cpp`, user
  verification for the site; docs/webauthn-passkeys.md, On Linux).
  A security key needs the desktop's udev rule that gives the session's
  user its hidraw node (systemd's `60-fido-id.rules`, present on current
  distributions). Tests: `kit/ui/steps/passkey.txt` (`www/passkey.html`;
  image `summit-uitest:keyring`, `SUMMIT_WEBAUTHN_SOFT_KEY=1`).
- **VPN button and network lock** (#333, #419, 15 December 2026, as
  air/OS's; `linux/common/Vpn.cpp`). air/OS drives its own Proton VPN app;
  on Linux Proton's app, like every VPN, is a NetworkManager connection, so
  Summit follows NetworkManager over D-Bus: the toolbar's button (left of
  the shield; only on a computer that has Proton VPN, its app or a saved
  connection) shows whether a VPN or WireGuard connection is up, Proton's
  first ("Connected to NL#42", its address), and its menu disconnects it,
  connects a saved Proton connection, opens Proton's app
  (`proton.vpn.app.gtk`) or, without it, offers Proton's Linux download page
  and its browser extension; **Hide VPN Button**. When the exit changes,
  every window says so ("Pages now load through Proton VPN; reload a
  page…"). Preferences › Network › VPN: the button, and **Stop loading
  pages when Proton VPN disconnects**: when the VPN goes down, every session
  but Tor's gets a proxy nobody listens on, so nothing leaves over the
  user's own connection, and a page that fails says "Loading is paused"
  with **Load Without VPN** (air/OS's network process refuses with the
  reason itself; the soup network process has no such switch, hence the
  proxy). Tests: `kit/ui/steps/vpn.txt` with `steps/fake-nm` (a
  NetworkManager on the session bus, `SUMMIT_VPN_SESSION_BUS=1`; source
  `kit/fake-nm.c`), GNOME and KDE.
- **The desktop's proxy** (Preferences › Network, "System"): Summit reads
  GNOME's setting and gives the network process its servers, again whenever
  they change (`WayFor()`, `linux/common/DesktopProxy.h`), and what is loading
  then ends. As with GNOME's own library, the HTTP server alone is also for
  https and, unless "use-same-proxy" is off, for everything else. In a sandbox
  the portal's answer counts, and in other desktops GLib's (libproxy: the
  variables that Summit started with). Summit reads KDE's own file, as
  libproxy uses a SOCKS proxy there for neither http nor https; what cannot
  be read in either closes the way instead of counting as "no proxy".
  A **script** (PAC, #892) that the desktop names, Summit loads itself
  (`linux/common/DesktopScript.cpp`) and hands libproxy a checked copy:
  libproxy says "no proxy" when a script does not load or has an error, and
  GNOME's own resolver needs a helper that the network process's sandbox
  cannot reach. Until the script is there nothing goes out. A page says why,
  with **Try Again** and **Load Without the Proxy** (until the network
  changes or Summit quits; private windows choose for themselves); the words
  and the rule are `src/core/ProxyScript.h`. While a window shows the page
  Summit tries again every 30 seconds. libproxy learns of the copy through
  variables that it reads once, so a desktop that names its first script
  while Summit runs needs a restart, and the page says so. It reads the copy
  again when the network changes; a script that changes otherwise counts from
  then or from the next start. Automatic detection (WPAD) that finds nothing
  means no proxy. A network's sign-in page is reached with Load Without the
  Proxy.
- **A proxy's name and password** (#882, #924): the question comes again after
  Cancel and after one that the engine withdrew. For this Summit's libsoup
  replaces a cancelled sign-in of the proxy, as libsoup itself does for those
  of websites
  (`tools/android/cerbero-recipes/libsoup/0009-proxy-sign-in-and-credential-clearing.patch`). The
  sign-in is kept for each proxy (host and port) in a window's session, in
  memory, and used for every request to that proxy, also for those without
  credentials for the site, as a page's icon (#980): they do not
  bring the question back.
- **A proxy that cannot be reached** (#923): GIO reports it with the same
  errors as a site that does not answer, and also when a working SOCKS proxy
  could not reach the site. So when a page fails for want of a connection,
  Summit tries to connect to all of the page's own proxies at once
  (`RequestRoute::askProxy()`: 2 seconds in all, nothing is sent, and it
  stops when the tab goes somewhere else). If none answers, the page says
  "Can't connect to the proxy" and leads to Preferences › Network. If one does,
  the page says that the proxy opened no connection to the site. Not in Tor
  windows, whose proxy is Tor's. An HTTP proxy's own refusal of an https site
  comes as an answer without headers (`Browser::refusedByProxy()`).
- **A proxy that cannot reach a site by https** (#853): when it refuses the
  tunnel (`CONNECT`), the load fails with "The proxy server could not connect
  to the site" and its status; the proxy's own answer is never shown as the
  site's page. An http address Summit tried by https first is then loaded by
  http, as without a proxy, but never with HTTPS-Only, and never where the
  proxy asked for a sign-in that was not given. While its question is open,
  the attempt by https does not run out of time (`NetworkDataTaskSoup.cpp`,
  the codes in `SoupNetworkSession.h`). The same on Android.
- **Secure DNS** (#484, Preferences › Network beside the proxy): Off,
  Automatic (when the system's name server is a provider Summit knows;
  systemd-resolved's upstream servers count, not its 127.0.0.53 stub), a
  provider (Cloudflare, Quad9, Mullvad, Google, NextDNS with its ID) or a
  custom DoH address; *In use* says what applies. The network process asks
  the provider over HTTPS (`SummitSecureDNSSoup`, see
  link-and-network-privacy.md).
- **Click to load** (#469): embedded YouTube, Vimeo, X, Facebook, Instagram
  and TikTok players and posts are stopped and replaced by air/OS's
  placeholder (`kEmbedsScript`, in a script world of Summit's own), with Load
  and Always for this site; Preferences › Privacy has the switch.
- **Fraudulent and malicious website warnings** (#483, Safe Browsing): air/OS's
  lists and warning, checked on this computer; see safe-browsing.md › Linux.
- **Privacy Report** (#342, #483; menu › More Tools on GNOME, Tools on KDE): the
  page `summit:privacy-report` (core/PrivacyStats' page, as air/OS's) with
  what the protections of normal windows did in the last 30 days: trackers
  and ads blocked (cloaked trackers under their own name), the data saved,
  tracking parameters removed, pages upgraded to HTTPS, dangerous pages,
  frames and downloads stopped, the trackers seen on the most sites and the
  sites with the most trackers. The counts are kept by site name in
  `~/.local/share/summit/privacy-stats.json`, written half a minute after a
  change and at quit. Clear History removes the days of its range (and all of
  them when history is cleared on quit), Forget This Site the site's rows.
  `summit:` is a local scheme: web pages can neither link to nor load it.
- **Preloading and WebRTC** (#416, #339; Preferences › Privacy › Security),
  as air/OS's: "Preload pages and connect to sites ahead of time" (one
  switch for rel=prefetch, speculation rules and rel=preconnect; never in
  private windows, which have settings of their own, or with Strict
  blocking) and "WebRTC may use" (every connection, the main connection,
  the public address only, relay servers only; an extension's
  `privacy.network.webRTCIPHandlingPolicy` wins). The engine's
  `webkit_summit_settings_set_network_prediction` and
  `_set_webrtc_ip_policy` apply them (WebRTCIPHandlingPolicySummit, which
  air/OS's engine reads in LibWebRTCProvider and RTCController). Linux's
  engine has no WebUSB, WebHID or Web Bluetooth, so there is no device
  access switch.
- **Privacy self-test** (#473, browser-privacy.md), as air/OS's: typing
  `summit:privacy-test` starts a run of core/PrivacyTest's server on the
  loopback interface (the two sites 127.0.0.1 and localhost) with the tab's
  settings (private or not, GPC, cross-site tracking, partitioning,
  tracking parameters, fingerprinting, the WebRTC policy) and goes to its
  first page in place of the address (`Browser::navigate`, as air/OS swaps
  the URL; a redirect would give the test a referrer). In a Tor window, or
  when the server cannot start, `summit:privacy-test` shows why. The MCP
  tool `privacy_test` runs it. Checked in the test container: GPC, link
  parameters, referrer, third-party cookies, storage and cache
  partitioning, canvas, audio and WebGL noise, processor count and WebRTC
  addresses all protected; the font check reported the installed DejaVu
  families with the mirror's engine, which predates the Linux font filter
  (35603edf, #568).
- **Summit's own connections** (#417): Preferences › Privacy ends with the
  requests Summit makes by itself, as air/OS's list them: where each goes,
  when, and what turns it off (`linux/common/OwnConnections.h`, air/OS's
  `core/OwnConnections.h` with the Linux differences). The update check
  only asks GitHub, there is no captive portal check, and sites' location
  requests go to the system's location service (GeoClue), not to a server
  of Summit's. Since #625 the list has the master switch ("Let Summit make
  its own connections") and a switch for each connection (GNOME: switch
  rows in the expander; KDE: check boxes under "Show What Summit Connects
  To"); a connection a newer version adds waits for Allow or Keep Off there,
  and the first window says so in a notice (docs/browser-privacy.md).

### Compiled JavaScript (#1074)

GNOME and KDE keep compiled scripts between visits in the profile's
`compiled-scripts` cache. Private and Tor windows use ephemeral sessions
and never read or write those files. Each container has its own folder
and each top-level site has a salted partition name. Clearing the cache
and forgetting a site also remove its compiled scripts.

The network process checks the cache budget during writes and after
startup. It targets 1% of available space, bounded between 16 and 320 MiB,
and evicts the oldest files first. Set `SUMMIT_BYTECODE_CACHE=0` before
starting Summit to disable the cache and remove previously saved scripts.

## History, bookmarks, the reading list and tabs

The pages are air/OS's (`core/InternalPages`), served on the `summit:` scheme
by `linux/common/Pages.cpp`. Their buttons and links are
`summit-bookmarks:` and `summit-reading-list:` addresses that act only when
they carry the run's random token and come from the page itself.

- **History** (`summit:history`; GNOME: menu › History › Show History; KDE:
  Go › Show History; Ctrl+H): the visits by day, searchable.
- **Bookmarks** (`summit:bookmarks`; both: Bookmarks › Show
  All Bookmarks; Ctrl+Shift+O): folders, the bookmarks bar, search, edit,
  move by dragging, new folders. Deleting a folder that still holds bookmarks
  asks first. *Import…* reads Netscape HTML exports (every browser's) and
  Firefox's `places.sqlite` (through `libsqlite3.so.0`), into a folder named
  after the file. *Export…* writes Netscape HTML.
- **Reading List** (`summit:reading-list`; Add to Reading List, Ctrl+Alt+D;
  a submenu of the unread pages: GNOME's main menu, KDE's
  Bookmarks menu). An added page
  is saved for reading offline as MHTML in
  `~/.local/share/summit/ReadingList/<id>.mhtml`, after it has finished
  loading. The page's *Saved Copy* opens it as `summit-reading-list-copy:<id>`
  (a local scheme). Opening a page marks it read.
- **Reader View**: a toolbar button (and View › Reader View in KDE, menu ›
  Page Tools › Reader View in GNOME, Ctrl+Alt+R) appears on pages with an article and
  toggles it, as `tabs.toggleReaderMode` does. **Reader Appearance** (#1366; the button's
  context menu, View › Reader Appearance, Preferences › Appearance) chooses its colors, font, text
  size and width for all sites; an open article changes at once and keeps its place
  (`linux/common/ReaderAppearance.cpp`).
- **Reopen Closed Tab** (Ctrl+Shift+T) brings back the last closed tab or
  window. The last 25 closes are kept, across restarts; tabs closed in one
  action (Close Other Tabs, a group) count as one of them, and each comes back
  in turn, pinned, in its group, its container and its space as it was (#818,
  `docs/browser-windows.md`).
- **View Page Source** (Ctrl+U, also from the address field; GNOME: menu ›
  More Tools; KDE: Tools › View Page Source; and the page's context
  menu): the document as the server sent it (the main resource, not what
  scripts made of it) in a new tab, `summit:source?id=<random id>`, with line
  numbers and Wrap Lines. A page not in UTF-8 is read as Windows-1252. The
  last 20 sources (64 MB at most) are kept in memory only.
- **Local network access** (#544). Both interfaces ask separately before a
  public site sends an HTTP request to the local network or this computer.
  Site Permissions lists saved answers. The packages ship the same patched
  libsoup as Android. Rebuild dependencies with `tools/linux/build-deps.sh`
  when updating an existing build. See [Network privacy](link-and-network-privacy.md).
- **Camera, microphone and screen in use** (#439): a toolbar button shows
  while the page captures them (red while any of it runs, plain when all of
  it is paused); its menu pauses, resumes or stops each, and, when the site
  has saved camera, microphone or screen answers, "Always Ask on This Site"
  forgets them (the capture goes on; the next request asks). Summit never
  unloads such a tab to save memory. Tests: `SUMMIT_TEST_MOCK_CAPTURE=1` (with
  `--testing` in the installed packages) gives pages the engine's test camera
  and microphone.
- **Links for other applications** (#437: `mailto:`, `tel:`, `magnet:`,
  `zoommtg:`...): opened in the desktop's default application for the scheme
  (GIO, `xdg-mime`), after asking. The question names the site and the
  application and offers *Always allow this site to open these links*
  (never in private windows); a click on such a site then opens the
  application without asking, while a page's own script still asks.
  Addresses typed in the address field (or given by a bookmark or an
  extension) are asked about without a site and never remembered. One
  question shows at a time. `externalApplications` in the profile keeps the
  sites allowed.
- **Keyboard Shortcuts** (GNOME: menu › Help) lists the keys of
  the window's actions.
- **Search for the selection**: the page's context menu has "Search for
  “…”" after Copy when text is selected (the search engine's results in a
  new tab), as air/OS's. WPE's hit test has no selected text, so a script in
  its own world (`Browser::addSelectionScript`) posts the selection on the
  DOM `contextmenu` event, just before the engine's context-menu signal.
  Test: `kit/ui/steps/search-sel.txt` (GNOME) and `kde-extras.txt`.
- **The page's context menu**, as air/OS's: a link's has Open Link in New
  Private Window (a private window's "New Window" item already is one), Open
  Link in ▸ (a small or Tor window, a tiled tab, the containers),
  Bookmark Link (titled with the link's text, in Other Bookmarks) and Add
  Link to Reading List (its offline copy is saved when it is first opened
  from the list); a text field's has Undo and Redo, and above
  them, on a misspelt word, up to five corrections, Ignore Spelling and Add to
  Dictionary; the page's own has Stop
  while it loads, Bookmark This Page (or Remove Bookmark), Add to Reading
  List, Copy Page Address, Copy Clean Link (or Copy Original Address, #822), Select All, Save Page As… and
  Print…. Tests: `kit/ui/steps/ctxmenu.txt`, `ctxmenu-kde.txt`.
- **Spelling language** (#952, Preferences › Browsing, under Check spelling
  while typing; `linux/common/SpellingLanguages.cpp`): the system's languages
  or one of the installed dictionaries (Enchant's: Hunspell and others). It
  changes pages that are open; a language that sync brought from another
  computer and that has no dictionary here is not used.
- **Tabs and navigation**. Both interfaces place horizontal tabs above
  the address field. The shield to its left opens site protections and
  the star to its right bookmarks the page. The empty bookmarks bar takes
  no space. Adding the first bookmark to the bar shows it if enabled.
  GNOME puts window controls on the strip. Drag empty space to move the
  window or double click it to maximize. KDE has a List All Tabs button
  beside New Tab. The main menu (F10) contains the menus from the
  traditional menu bar. Settings › Show Menubar (Ctrl+M) shows that bar, in
  every window and after a restart (`kde.conf` in the profile's folder).
- **Narrow windows** (GNOME, `BrowserWindow::addBreakpoints`): below 760
  scaled pixels Page Tweaks, the media button and the profile's name leave
  the header bar, and the extensions' icons go into the Extension Actions
  menu; below 540 Forward, the bookmark star, Reader View, Translate, the
  feed button and the VPN button go too, and the vertical tabs' sidebar shows
  icons only, whatever is set. The main menu and the keys still
  have their commands (History › Forward, Page Tools › Feeds of This Page… and Open .onion
  Address, More Tools › VPN…, while there is one), and a button whose menu is
  opened that way shows until the menu closes.
- **KDE's icons** are the icon theme's. Where a theme lacks one of the
  toolbar's, or draws them in a colour that does not show on the window's,
  Summit draws all of the toolbar's itself (`linux/kde/NavigationIcon.h`).
- **Vertical tabs' sidebar** (View › Vertical Tabs, Ctrl+Alt+V):
  a fixed header with the sidebar toggle (Collapse Sidebar /
  Expand Sidebar, also View › Collapse Sidebar, Ctrl+Alt+B) at its start
  and New Tab, extensions' tab-strip actions and List All Tabs (a menu of
  every tab, the selected one marked) at its end; then, scrolling
  together, the pinned tabs as a grid of icon tiles (the selected one
  highlighted, the audio state as a badge that mutes, the tab menu, drag to
  reorder or onto the page), the bookmarks bar's items while the bar is on
  (icon and title, folders open as menus beside them, a middle click or
  Ctrl+click opens a new tab; the horizontal bar is not shown while
  vertical tabs are on), a divider and the other tabs. Collapsed, it is a
  column of icons (the header's icons stacked, one tile per row; rows lose
  their close buttons: middle click or the menu closes them). The inner
  edge drags: 150 to 480 points wide, narrower than 120 collapses it, a
  collapsed one dragged wider than 120 expands; the width is saved when
  the drag ends (`verticalTabsWidth`, 0 for the default 220) and expanding
  restores it. GNOME: a GtkPaned edge, AdwTabView's pages filtered into a
  GtkFlowBox of tiles and the GtkListView of rows; KDE: the QTabBar's rows
  (pinned tabs hidden) under the tiles in a QScrollArea, a drawn edge.
  Full screen, pop-ups and web apps have no sidebar.
- **The side of the sidebar** (#1378): Preferences › Appearance › Side of the sidebar, View › Sidebar, the menu of an
  empty place in it, and the command "Move Sidebar to the Left/Right" (`Browser::setSidebarOnRight`, `Profile::sidebarSide`).
  Left and right are as seen, in right-to-left languages too. It changes at once in every window. An extension's
  sidebar stays on the left. GNOME turns the direction of the pane around, not its two children, so that the width keeps
  its meaning; KDE turns the row's. Compact Mode's rules see the pointer mirrored (`Window::chromePointerMoved`). With the
  address field in the sidebar, GNOME's window buttons are in it and go along.
- **The address field in the sidebar** (#1036, Preferences › Appearance,
  "Show the address field in the sidebar", off by default;
  `Profile::addressInSidebar`). With vertical tabs that are not collapsed,
  nothing is above the page: the sidebar begins with Back, Forward, Reload
  and the main menu (GNOME: with the window's buttons, and its free room
  moves the window), then the shield and the address field, whose
  suggestions go on over the page. Extensions' buttons are in the Extension
  Actions menu; what the narrow header bar gives up is in the menus (KDE:
  Go › Feeds of This Page… and Open .onion Address, Tools › VPN, while
  there is one). On KDE an open padlock in the field marks a page without a
  secure connection there, as its http:// has no room. Text being typed
  stays when the field moves. The parts are the toolbar's own, moved
  (`placeAddress` of each interface), so Ctrl+L, F10 and the panels work in
  both places. Collapsed, in Focus Mode and in a GNOME window too narrow
  for more than icons, they are in the toolbar as before
  (`Window::addressInSidebar`). In Compact Mode the sidebar comes with
  Ctrl+L and at the top edge as at the left one.
- **Keyboard Shortcuts**: GNOME's main menu and KDE's Help ›
  Keyboard Shortcuts (Ctrl+?), every menu command with keys, read from the
  menus.
- **The bookmarks bar**, as air/OS's: the Bookmarks Bar folder under the
  toolbar (GNOME: the row under it, with extensions' bookmark-bar
  actions at its end; KDE: a second toolbar). A click opens a bookmark in
  the tab, a middle click in a new tab; folders open as menus (Open All in
  Tabs, then their bookmarks and folders); the secondary button offers, as
  air/OS's, Open, Open in New Tab, Copy Address, Edit…, Remove from
  Bookmarks Bar (into Other Bookmarks) and Delete on a bookmark, Open All in
  Tabs, Edit Folder…, New Folder… and Delete on a folder, Delete Separator on
  a separator and New Folder… on free space in the bar, then Show All Bookmarks and
  Hide Bookmarks Bar; what does not fit is under ». **Add to Bookmarks Bar**
  (the Bookmarks menu on both) puts the page at its end. Shown or
  hidden for every window with View › Bookmarks Bar or the Bookmarks
  menu's (Ctrl+Shift+B) and in Preferences (`showBookmarksBar`, as
  air/OS's); not in pop-ups and web apps. Buttons show their site's icon
  (WebKit's icon database, `Browser::siteIcon`). Drag and drop, as
  air/OS's: a button dragged along the bar moves there, or into a folder
  when dropped on the folder's middle half; a tab, a link or an address
  dropped on the bar is bookmarked there (a page already bookmarked moves
  there); an accent line marks where it goes. Tests:
  `kit/ui/steps/bar.txt` (GNOME) and `bar-kde.txt`; `dnd.txt` and
  `dnd-kde.txt` (profile `dnd-profile.json`) for icons and dragging.
- **Smart folders** (Firefox `place:` queries, docs/bookmarks.md "Live
  smart folders"), as air/OS's: on the bar and in the menus a smart folder
  is a folder of its live results, made when the menu opens, so a page just
  visited or bookmarked is there (`Pages::menuFolder`, with
  `core/BookmarkQueries`): nested queries too, eight deep at most and never
  in a circle, visit-time results with their time, and "No results" (or
  the query's error) when it finds nothing. Open All in Tabs opens up to 50
  of its page results, without scripts or nested queries. The bar's folder
  menus are made again each time they open as well (GNOME's
  `create-popup-func`, KDE's `aboutToShow`). The Bookmarks tab's result
  page is core's, as on air/OS. Tests: `kit/ui/steps/smart.txt` (GNOME) and
  `smart-kde.txt`, profile `smartprofile.json`.
- **The File menu's** extras, as air/OS's (GNOME: menu › More Tools; KDE:
  File): **Open File…** (Ctrl+O, in a new tab), **Import from Another
  Browser…** (below), **Export Bookmarks…**
  (Netscape bookmarks HTML) and **Close Window** (Ctrl+Shift+W; on GNOME
  only the key, as the window has a button for it). Test:
  `kit/ui/steps/filemenu.txt` (GNOME: 2 bookmarks and a folder imported and
  exported, a local file opened, the window closed).
  A file the person picked (bookmarks, feeds, passwords) is read and written
  in a thread (`WorkOnFile()`, `linux/common/FileWork.h`), so a slow network
  drive does not stop the windows; what is asked for on one file is done in
  turn, a file that cannot be written whole stays as it was, and quitting
  waits up to 10 seconds for it (#837).
- **A profile that cannot be saved** (a full disk) is told once, in the
  window, and once more when saving works again; at the last quit it is a
  notification of the desktop's. `ProfileWriter` (`src/core`) tries the save
  again by itself after 1, 2, 4 … at most 30 seconds; the next change and
  quitting try at once (#837).
- **Save Page As…** (Ctrl+S), as air/OS's formats: a web page is saved as
  the name's extension says: `.mhtml` a Web Archive (the page and what it
  shows in one file, the default), `.html` its source as it came, `.txt` its
  text. Anything else (a picture, a PDF) is downloaded as it is. Test:
  `kit/ui/steps/savepage.txt`.
- **The Bookmarks menu** is in both interfaces’ main menus under
  Bookmarks (Bookmark This Page, Edit Bookmark…, Add to Bookmarks Bar,
  Bookmarks Bar, Show All Bookmarks, then the bar's folder and Other
  Bookmarks, filled as the menu opens). Test: `kit/ui/steps/mainbm.txt`.
- **Edit Bookmark…** (the Bookmarks menu on both, and the
  bookmarks bar's menus; Edit Folder… for folders), as air/OS's
  BookmarkEditor: name, address, folder, tags, keywords (address-bar
  shortcuts) and description. Tests: `kit/ui/steps/editbm.txt`,
  `editbm-kde.txt`.
- **Print… and Save as PDF…** (Ctrl+P, Ctrl+Shift+S; and the page's
  `window.print()`), as air/OS's. WPE has no printing, so the Summit engine
  lays the page or frame out for the paper and spools it into a PDF with Skia
  (`WebPage::drawPagesForPrintingSummit`, air/OS's code;
  `webkit_summit_web_view_print_to_pdf`). The PDF's text stays text. Save as
  PDF uses half-inch margins and keeps backgrounds. The browser’s Print
  and Save as PDF commands start with the page’s CSS `@page` size and
  orientation (#1023). The default is A4 or US Letter according to the
  locale. The choice in the print dialog takes precedence. Only unnamed
  page rules in stylesheets the browser script can read supply a size.
  A frame calling `window.print()` goes straight to the dialog. Print shows the desktop's
  dialog: GNOME's `GtkPrintUnixDialog` (printer, paper, orientation, copies,
  pages) hands the PDF to GTK's print job (CUPS, or Print to File); KDE's
  `QPrintDialog` hands it to CUPS' `lp`, or writes it for Print to File.
  Test: `kit/ui/steps/print.txt` (a 2-sheet page saved, `pdfcheck.py` counts
  pages and text operators).
- **Tab groups**, as air/OS's and Chrome's (`Window::groupTabs` in
  `linux/common`): the tab menu's **Add Tab to Group** (New Group, which asks
  for a name, or one of the window's groups) and **Remove from Group**, and
  for a grouped tab its group's menu: Name Group…, Color (Chrome's nine),
  New Tab in Group, Tile Group, Ungroup and Close Group. A group's tabs stay together,
  pinned tabs are in none, a tab opened or dropped between two of a group's
  tabs joins it, and a tab taken to another window leaves it. Neither tab bar has group
  headers: GNOME shows the group's colour as the tab's dot, KDE as a line
  along the tab's top, and the group's first tab starts with its name. The
  groups are part of the session, and extensions see and change them
  (`tabGroups`). A collapsed group (set by an extension) still shows its
  tabs. Tests: `kit/ui/steps/groups.txt`, `groups-kde.txt`.
- **The tab menu** (a right click on a tab), as air/OS's: Reload, Duplicate,
  Pin, Mute, Unload Tab (a tab not on screen lets go of its page and loads it
  again when shown; when sound, a call or typed text would end
  with it, Summit says so and asks, #919), Forget This Site… (not in private windows), Tile with
  and Untile, Move Tab to New Window, Close Tab, Close Other Tabs, Close Tabs
  to the Right, Bookmark All Tabs (a folder named after the time, in Other
  Bookmarks) and Reopen Closed Tab. Test: `kit/ui/steps/tabmenu.txt`
  (GNOME) and `tabmenu-kde.txt`.
- **Tabs between windows**, as air/OS's: a tab dragged from the strip onto
  another window's strip goes there, where it was dropped; dropped on
  another window's page, it goes at the end; dropped outside every window,
  it opens in a new window. The page moves with it, still loaded (a playing
  video plays on). Private and normal windows keep their tabs apart (the
  tab goes back), a web app's window takes none, and a window's only tab
  stays (GNOME's tab bar does not drag it). `Browser::transferTab` moves it,
  as Move Tab to New Window does.
  - GNOME: the tab bar hands the page to the other window's tab view; that
    window's `page-attached` moves the tab in the model, keeping the page's
    container (`tabInserted` and `tabRemoving` leave it alone), and gives
    the tab back when `transferTab` refuses it. A tab dragged out of the
    windows: `create-window` makes a window of the same kind. That is the
    compositor's call: GNOME Shell takes a drop outside every window (the
    root window drop), while sway and some others cancel the drag and the
    tab goes back. On another window's page the page area's drop target
    takes it, and `create-window` gives that window's tab view.
    A new widget for a page that is already drawn shows its last frame
    (`SummitWPEViewGtk::lastFrame`): a page that does not change draws
    nothing new for it.
  - KDE: the window takes a drop of another window's tab anywhere on it
    (`dropEvent`; on the strip, at the tab under the pointer). A drag that
    ended with the pointer outside every window (the last drag event was a
    leave) opens a new window with the tab.
  - Test: `kit/ui/steps/tabdrag.txt` and `tabdrag-private.txt` (GNOME),
    `tabdrag-kde.txt`, with `COMPOSITOR=sway IMAGE=summit-uitest:sway`
    (windows side by side, gaps around them). The KDE tear-off is flaky
    under sway: it sometimes cancels the drag as it starts.
- **Back and Forward lists**: a right click or a long press on Back or
  Forward lists up to 15 pages behind or ahead, nearest first; choosing one
  goes there (`Browser::historyEntries`, `goToHistoryOffset`).
- **In a tab beside this one** (#1370): a middle click or Ctrl+click on Back or
  Forward opens that page there, on Reload a copy of the tab; with Shift in
  front. Beside a pinned tab it opens after the pinned ones, and in the tab's
  container (`Window::openBeside`). While the page loads, Ctrl+click on Stop
  stops it.

## Tabs: names, Tidy Tabs and undo

The rules are the shared ones of [tabs-and-links.md](tabs-and-links.md); `linux/common/TabChanges.cpp` applies them
to a window's tabs, `BrowserWindowTabs.cpp` of each desktop shows them.

- **Rename Tab…** and **Change Icon…** (#712) are in the tab menu, KDE's Edit menu and the address field's commands.
  The dialog for the icon offers common emoji; any other, or one or two letters, can be typed (GNOME's field has the
  desktop's emoji chooser).
- **Names in the sidebar** (#1359): F2 on a focused pin, folder of pins or tab, and a double click on the name of a pin or
  folder, put a field in the row. Enter or a click elsewhere keeps the name, Escape doesn't; an empty one gives the page's
  title back, and a folder keeps its name. The name of a pin is the profile's, so every window shows it
  (`Window::renamePin`), and Undo Tab Change takes it back. A tile, a row of the collapsed sidebar and, on GNOME, a tab
  across the top open the dialog instead; a group's header opens Name Group….
- **Tidy Tabs** (#723) is in the same places. The message that says what it did has an Undo. Name Group… suggests a
  name for a group that has none.
- **Undo Tab Change** (#724): the tab menu and KDE's Edit menu name the change ("Undo Close Tabs"). Ctrl+Z,
  Ctrl+Shift+Z and Ctrl+Y do it when no text field has the keyboard. A page has the key first: one that uses it (a
  drawing program) keeps it. A tab its own page closed (a sign-in window) is not a change. Closed tabs come back with
  their back and forward lists, container, pin, group and name. Moving tabs to another window, by its menu, by
  dragging or with Merge All Windows, is not a change that can be undone: each window keeps its own changes, and a
  window that lost its last tab is gone with them. With no other change the entry is grey (KDE) or left out (GNOME).
- **Go to the tab that already shows a link** (#731; Preferences › Tabs): for plain clicks on links and for
  links from other applications. The found tab goes to the link's place on the page (`#…`). Links from other
  applications never open in a private window.

## Tab cards and the tab switcher (#713, #714)

What the cards say, the pictures and the cycle are `linux/common/TabCards.{h,cpp}`; the widgets are `BrowserWindowTabCards.cpp`
in `linux/gnome` and `linux/kde`. The behaviour is air/OS's ([browser-ui.md](browser-ui.md)).

- Resting on a tab for 0.45 s shows a card under the strip (beside the sidebar with vertical tabs): title, address, a picture
  of the page unless it is on the screen, whether the tab is unloaded, plays or captures, its web process's memory, Pin Tab
  and Mute Tab. While the page plays something, or has since it was loaded, the card also has Play or Pause and the position,
  which can be moved where the page's media can be (#1367). They are read once a second while that card shows
  (`Look::watch`, `Look::playing`), and a player in a frame of another site is not seen. It replaces the tab's tooltip. **Show Tab Details** in the tab menu opens it with the focus; Escape closes it.
- Ctrl+Tab held for 0.18 s shows the window's tabs as cards. Releasing Ctrl selects, Escape cancels, the arrow keys and a
  click work too, and a quick press shows none. The order is the strip's, or the recently used one with **Cycle through
  recently used tabs with Ctrl+Tab**. Ctrl+Page Up and Ctrl+Page Down go to the next tab at once, as before.
- Each has a switch in Preferences › Tabs. With the cards of Ctrl+Tab off, Ctrl+Tab selects each tab as it passes.
- A picture is taken when a card needs one, never when a tab is left, so switching tabs costs nothing more. An unloaded tab
  has the one taken before, if any. They are at most 320 × 200 pixels and 8 MB in all, in memory only, and never of private
  or Tor windows or off-the-record visits; Clear History and Forget This Site drop them.
- The memory is the process's proportional share (`Pss` in `/proc/PID/smaps_rollup`), read in a thread.

## Moving tabs between windows and profiles (#733)

`linux/common/MoveTabs.cpp`. The tab menu's **Move Tab to Window ▸** lists the other windows by the tab they show, **Move Tab
to Profile ▸** the other profiles, and **Merge All Windows** (also a command; KDE has it in the File menu) brings every other
window's tabs to the end of this one, the groups whole and the pinned tabs after the pinned ones. Within a profile a tab keeps
its page and its history. Another profile is another process: it opens the address and the tab here closes, which Undo Tab
Change takes back. Ordinary, private and Tor windows only ever trade tabs with their own kind; web apps' windows with none, and
a private page is never offered to a profile.

## Accents and input methods in pages (#932)

Dead keys, the Compose key and input methods (IBus, Fcitx, a Wayland
desktop's own) work in a page's text fields as in any other program: the text
being composed stands in the field, and the list of candidates beside the
caret. The engine makes one input method context for each view, before the view
has a widget; the view keeps it, and each widget that shows the view, one after
another when the tab moves to another window, is connected to it
(`linux/gnome/WebViewWidget.cpp`, `linux/kde/WPEDisplayQt.cpp`).

- Only a text field with the focus has an input method. Elsewhere every key is
  the page's, dead keys too.
- A key that the input method passes on reaches the page as `keydown`,
  `keypress` and `keyup` as ever. While it composes, the page sees
  composition events and `keydown` 229, or for a dead key that shows nothing
  yet only its `keyup`, as the engine sends them. On GNOME Summit's own
  shortcuts without Ctrl, Alt or Super (Escape, the keys of AutoFill's list)
  wait until the text is composed; Qt gives the input method each key first.
- A password field is announced as one, and the text around the caret stays
  here. A field that ever was a password field, and everything in a private or
  Tor window, the address field included, is announced as private, so that the
  input method does not learn it.
- The engine gives the caret's place in its document, without the scrolling
  and without the place of the frame around the field. Summit asks the page
  for these while something is composed (`linux/common/CaretPlace.cpp`). How
  far a frame of another site is scrolled stays unknown.
- What is being composed when the focus goes to another page or window stays in
  the field on GNOME; on KDE with IBus Qt drops it, as in every Qt program.
- The engine does not say when a script moves the focus to another field while
  something is composed. If the other field has another purpose (a password, an
  address, a number), composing ends and the text stays as it is, so that a
  password's letters do not go on in the field that was left. Between two
  fields for plain text it goes on in the first until it is committed.
- The Web Inspector has no input method: the engine gives none to its view.
- With IBus on GNOME, GTK waits for the input method's answer to a key; one
  that hangs holds up the window, as in every GTK program.

## Files and links dropped on a window (#734)

`linux/common/Drops.cpp`, and `BrowserWindowDrops.cpp` in each shell. Dropped on the strip, the sidebar or a pinned tile they
open in tabs at that place (a line shows it), on the toolbar or the page next to the tab shown; the first one is selected. A
`.crx` or `.xpi` starts the install question instead, except in private windows. The address field still takes a link as text
and the bookmarks bar as a bookmark. A page cannot start a drag that opens files here. Over a page
all this is for what the page does not take (below).

## Drag and drop in pages (#756)

`linux/common/PageDrops.cpp`, and the page widget and `BrowserWindowDrops.cpp` in each shell. The engine carries out a drag that
stays in its page (a list sorted with the mouse), with real events; its WPE platform has no way in or out for drags. Summit adds
both with a script in every frame, in the world of its script for selections:

- **Into a page.** The script sends `dragenter`, `dragover`, `dragleave` and `drop` to the element at the pointer (through open
  shadow trees and into frames of other sites) and tells whether the page took it. File fields and text fields take drops
  without the page's help; a file field that is disabled takes nothing, and the files don't open in tabs. While a drag is only over the page, the page learns the kinds of data, not what they are. The files
  are the engine's own, of any size: the script opens a file field, and Summit answers that field's question for files with what
  was dropped. The field's type has a token that is new for each drop, so no page can ask for them.
  A folder goes to the page as one directory entry. A folder input gets
  the individual files with their paths inside the folder. What the page
  does not take goes to the window. Older engines without
  `webkit_summit_file_chooser_request_select_drop` send folders to the window.
- **Out of a page.** When the engine starts a drag, Summit starts the desktop's with the link, picture (its address and markup)
  or text. Over the page it came from, the pointer goes on to the engine, so that the page sees one drag. A page's own data is
  offered as it set it, but only http and https addresses: no page can hand out the address of a file (the downloads list can). A drag the page allows
  only as a move stays inside. Escape ends a drag. When it ends
  so, or in another program, the page gets no drop, and its `dragend` says "none".

Limits: the events from other programs have `isTrusted` false and a `dropEffect` that stays "none", so a page that refuses with
`dropEffect` alone still counts as taking the drop. The page is not told what another program did with what it got.
In an app's window, what the page does not take is dropped nowhere.

## Starting, closing and site defaults (#728, #729, #730)

`linux/common/Startup.cpp`: **When Summit starts** (Preferences › General)
reopens the last windows, reopens them with no page loaded until a tab is
selected (`Profile::startUnloaded`), or opens one new window. Pages to open
at every start (`startPages`) open in the first window, and only when a new
process starts without an address. **Open Summit at login** writes
`~/.config/autostart/works.airos.Summit.desktop` (`DefaultBrowser.cpp`), from
the installed desktop file's program or the AppImage, whose path is put right
when the AppImage was moved; the desktop's own switch for it is honoured.

For a saved session of at least 100 tabs across multiple windows, Summit
can open the front window first and restore each remaining window between
input and drawing updates (#1289). The saved session still includes
windows waiting to open. Shared tab strips, configured start pages and
already running extensions require the complete session at once.

To check KDE's sidebar after restore (#1289), save three windows with
301 tabs each, including the same four pins. Select the third tab from
the end in each window and restart with vertical tabs. Once the windows
have settled, shorten the front window by one row. The selected tab
should stay fully visible even if a notice takes another row. Scroll up
until the selected tab is out of sight and shorten the window again.
The sidebar should stay where you scrolled.

`Closing.cpp` asks before closing a window or a group with several tabs and
before quitting while files download (core's `CloseQuestions.h`), once: Cancel
is the default, and "Don't ask again" turns the question off, as the switches
in Preferences › General do. It never asks when the session ends: GNOME ends
programs with a signal, which does not ask, and Plasma's log-out and logind's
shutdown are looked for over D-Bus (200 ms at most, nothing is started).
Then the pages are asked, as when a tab closes (`Browser::askPages`, #1306):
the engine runs each one's `beforeunload`, the dialogs of those that want a
question are held, and the person is asked once for all of them. Stay keeps
everything; a page that doesn't answer is let go.
A group's question names Undo Tab Change, or Reopen Closed Tab when the group
is all of its window, which closes with it. The downloads list that shows
when a download starts leaves the keyboard with the page, and goes after 5 s.

**Pause and Resume** (#955): pausing a download ends it and keeps what has
arrived (`FILE.wkdownload`); resuming asks for the rest (`Range`, `If-Range`) and
the engine goes on in that file. A file that changed on the server comes whole
and replaces the piece. The buttons show where the server sends parts and names
the file's version (a strong `ETag`, or `Last-Modified`), never in private and
Tor windows, whose unfinished files are always removed. A download that broke
off, or that ran when Summit ended, can be resumed as well. The engine keeps the
pieces only with `SUMMIT_KEEP_PARTIAL_DOWNLOADS=1`, which Summit sets when the
engine has `webkit_summit_network_session_resume_download`.

`SiteSound.cpp`: **Mute Site** in a tab's menu turns off the sound of every
tab of the site (`mutedSites`), now and after a restart. **Block requests to
send notifications** answers sites that were not asked about before with no.
Both, and the autoplay choice, are in Preferences › Site Permissions. A site's
own autoplay answer (`AutoplayFor` in core's `SiteDefaults.h`) goes before that
choice with each navigation: it is made in the shield's panel or comes from
sync, and is in the list of answers. Private pages keep only refusals.

A site's question for a permission belongs to its tab (`Browser::updatePrompts`,
#1227): it shows while the tab is on screen, one at a time in a window, and waits
otherwise. When the page goes, the answer is no and nothing is kept. Its buttons
take no answer for the first half second (`kPromptSettles`).

The question for a server's or proxy's name and password does the same
(`SignInQuestion`, #1022). libsoup gives an answer to all tabs that wait for the
same server and realm; their questions then go unasked. The engine has six
connections to a server, and each page that asks keeps one. A seventh tab
never gets as far as asking, so after two seconds it shows the question of
another one of the same session, if its own page comes from that very server
and the address bar says so (`Browser::waitsBehind`). Cancel shows the site's own page about it, as other browsers do; a
proxy's Cancel is described under Proxies.

## Memory Saver (#735)

`linux/common/MemorySaver.cpp` gives core's `MemorySaver.h` the tabs and the
memory of Summit's processes once a minute: their proportional share
(`Pss` of `/proc/PID/smaps_rollup`), read in a thread as the kernel walks
every mapping for it. The mode is in Preferences › Browsing › Energy. A tab
with typed text in a form stays, as with Energy Saver, and so do private
tabs. `SUMMIT_MEMORY_MIB=4096` pretends the computer has
that much memory. A group's menu has **Unload Tabs**.

## The pages of the settings

GNOME's Preferences and KDE's Configure Summit list the same pages at the
side: General, Appearance, Tabs, Browsing, Privacy, Passwords and AutoFill,
Site Permissions, Containers, Network, Sync, Shortcuts and Developer
(`linux/gnome/PreferencesDialog.cpp`, `linux/kde/SettingsPages.h`;
`desktop::preferencesPage` gives the page of a section of core's). In a
narrow window GNOME shows the list and the page in turn. The mouse wheel
scrolls a page or dialog and changes no list, number or slider that it passes
over (#1325): on KDE only the one with the focus (`keepControlsFromWheel`), on
GNOME none. This page writes
Preferences › Network for both; KDE's own texts say Settings › Configure
Summit › Network (`Browser::nameSettings`).

## Search in Preferences

Preferences searches its settings ([browser-ui.md](browser-ui.md#search-in-preferences-727)). GNOME: the field above the
pages, Ctrl+F, or simply typing. KDE: the field above the pages, Ctrl+F. Choosing a result opens its page, scrolls to
the setting, gives it the keyboard and marks it for two seconds. `linux/gnome/PreferencesSearch.cpp` and
`linux/kde/PreferencesSearch.cpp` find the row by its text, so a row whose text changes needs its line in
`src/core/SettingsIndex.cpp` changed too.

## The address of a tab

**Stop and Reload.** The button and Escape stop a load, F5 and Ctrl+R always
reload (#812). A new tab that was stopped before its first page came keeps its
address, also in the saved session, and Reload loads it (#821). A tab that a page
opened shows no address then, because that page may write into the empty tab;
Reload loads its address all the same.

The address field follows the page that is shown. A tab has the address of the
page last committed in it (`src/core/PageAddress.h`), and everything that asks
for it gets that one: the field, the tab lists, the site's settings, the
questions a page asks, bookmarks, sharing, the tools and `summit-cli`. Only an
address the person entered shows in the field before its page does, without
the lock of the page before it, also while http is tried after https failed;
when it is stopped, the page's returns. Loads Summit starts for a page (an
https address in place of an http one, a cleaned link) count as the page's. In
code, every load goes through `Browser::loadIn`, and `Tab::url()` is the
address to use, not `webkit_web_view_get_uri`. When the page goes elsewhere by
itself, a field that has the focus but no typed words shows the new address
with all of it selected; typed words stay, and Escape brings back the address
of the page shown now (`NextAddressFieldStep`).

The field leaves out a user name and password (`DisplayAddress`) and shows an
international host in punycode, also while an entered address waits. A field
too narrow for the address shows it from its start. When not even the host
fits, it draws the host alone, and cuts that in front only at a dot ("…example.net")
or in the middle of the site's own name ("notpa…al.com"), so that it doesn't
read as another site's (#1332, `AddressForRoom`). With the focus, and for
screen readers, the whole address is there.

## The address field's memory and site search

- An address that is open in the window is offered as its tab first; **Return goes to an open tab first** is in
  Preferences › Browsing. What the field learns from is described in
  [browser-ui.md](browser-ui.md#address-field-type-ahead); private windows add nothing to it.
- A site's address or an engine's keyword, then **Tab**, searches that site only (#721). The field shows a chip with the
  site's name; Backspace in the empty field, Escape or a click on the chip leaves it.
- **Your Search Engines** in Preferences › Browsing adds, edits and removes engines. **Add Search Engine…** (the address
  field's menu, KDE's Tools menu, or typed as a command) reads the page's own (OpenSearch) and shows the form filled in.

`linux/common/AddressField.cpp` is shared by both desktops; `SearchEngines.cpp` of each has the dialogs and the chip.

## Tabs from other devices

With **Open tabs** on in [Summit Sync](sync.md#open-tabs-725) and the vault unlocked, **Tabs from Other Devices** (GNOME:
menu › History; KDE's Go menu; or typed as a command) lists them, and **Send to Device** is in GNOME's Print, Save and Share and KDE's File menu for the page
and in the menus of a tab and a link. A tab that arrives opens in the background with a message that shows it. With no window open it waits in
the profile, also over a restart, and the next window or the desktop's notification opens it. Private and Tor windows take no part. The code is `linux/common/DeviceTabs.cpp` and
`DeviceTabs.cpp` of each desktop.

## Import from another browser (#726)

**Import from Another Browser…** (GNOME: menu › More Tools; KDE's File menu; and
the first run) lists the profiles found on this computer
([bookmarks.md](bookmarks.md)); the person picks one, and what to bring:
bookmarks and history (on), open tabs, passwords and cookies (off). Nothing is
read before Import is pressed. The windows are `linux/gnome/ImportWindow.cpp`
and `linux/kde/ImportWindow.cpp`; `linux/common/ImportJob.cpp` reads in a
thread and stores what was read:

- Passwords go into the desktop's keyring; an account Summit has already keeps
  its password. A Chromium browser's key comes from the Secret Service or
  KWallet, which may ask; Firefox's primary password is asked for in a dialog.
- Cookies go into the ordinary windows' store; one it has already stays.
- Open tabs open in new windows, unloaded but for the one in front.

The last page says how much came along and what was left out and why. When the
other browser searches with another engine than Summit, it names it and has a
button to use it here (#827); nothing changes without that. No
password or cookie reaches a log or a file of Summit's own. **Import from a
File…** reads a bookmarks file (`core/BookmarkIO`: Netscape bookmarks HTML,
Chrome's Bookmarks or History, Firefox's places.sqlite).

## Link rules and small windows (#715, #716)

The rules are core's (`LinkRouting.h`, docs/tabs-and-links.md);
`linux/common/LinkRouting.cpp` carries them out for GNOME and KDE.

- A link of another application goes through `Browser::openFromOutside`: the
  rules first, then the tab that shows it, then a tab of the browser window
  used last. Linux does not say which application a link comes from, so rules
  for one (made on another device) never match.
- A link followed in a page asks the rules marked "Also links from one site to
  another", in the policy decision, when it leaves the site. Private, Tor and
  off-the-record tabs never do.
- A rule for a private window always opens one: here when this computer lacks
  the profile it names, else in that profile (`--private-url=ADDRESS`, which
  Summit takes out of its process's arguments at once).
- `summit --private-window ADDRESS…` opens the addresses or files in one private
  window, in a running Summit too.
- "Sites to replace" change every main-frame address before it loads, except
  redirects, Back and Forward, and Reload.
- Preferences › Tabs › Links has the editor (`LinkPreferences.cpp` of each
  interface) with Test a Link. A rule that is not finished says why, and is
  not saved.

A small window (**New Small Window**, Ctrl+Alt+N, GNOME: menu › View; **Open in Small Window** of a
tab or a link) is a `Window` with `fSmall`: one page and its address, no tabs,
not in the saved session. What it opens in a tab goes to
`Window::tabHome()`, the browser window used last. **Open in Main Window** in
its bar moves the tab with its page; with several spaces, the arrow beside it lists them (#1371).
"Close small windows not used for" in Preferences › Tabs (off) closes those that weren't the active window
for 6, 12 or 24 hours (`Browser::closeUnusedSmallWindows`), but for one that plays or records. Their pages are then in
Recently Cleaned, except from private and Tor windows.

**Keep Above Other Windows** in its bar keeps this small window above the
windows of other programs; "Keep small windows above other windows" in
Preferences › Tabs (`Profile::smallWindowsAbove`, off) does it for new ones.
Only an X11 session has them (`Browser::canKeepAbove`): under Wayland a program
cannot ask for this, so neither the button nor the setting is shown. The window
menu of the desktop often can (Plasma: More Actions › Keep Above Others; GNOME:
Always on Top). Small windows and extensions' pop-up windows that are opened
from such a window are transient for it (`Browser::openWindowOver`), and so is
the Task Manager; else they would open behind it. A normal browser window
opens below it, as every other program's does.

## Mouse gestures and buttons (#717)

`linux/common/PageMouse.cpp` feeds core's recogniser (`MouseGestures.h`) from
the page widgets, before an event goes to the page: with gestures on, a right
press is held back, and the page gets the click after all when nothing was
drawn. Escape, another button and the wheel stop a gesture. A full-screen page
and the Web Inspector keep the right button. Buttons 4 and up run a command
too (4 and 5: Back and Forward). Preferences › Browsing › Mouse turns gestures
on and lists what each does.

Ctrl and the wheel zoom (`PageCommands.cpp`, #740; a switch in the same
group), unless the page uses the wheel itself: its listeners see a copy of the
event first, and one that calls `preventDefault()` keeps it. Over another
site's frame, which cannot be asked, the event goes to the frame as before.

**Pinching** with two fingers on a touchpad or a touch screen enlarges the page
about the fingers (#921), up to five times, whatever the page's viewport tag
says. It is a zoom of its own: the menu's zoom, which lays the page out anew
and is kept per site, stays as it is. Leaving the page, a double tap on a touch
screen or Actual Size goes back. Two fingers or the wheel then move the enlarged
view, as they scroll a page. The page comes first:

- On a touch screen it gets the touches. One it takes (`preventDefault()`, or a
  `touch-action` that forbids zooming) does not zoom; `common/PagePinch.cpp` is
  WPE's gesture controller for the view and sees what the page left.
- With a touchpad it is asked with a wheel event with Ctrl, as other browsers
  send it, and a page that uses that gets the whole pinch in this way (maps). A
  frame of another site cannot be asked: the page is enlarged.

`core/PagePinch` works out the steps, and the engine moves and scales the picture
it has with each (`webkit_summit_web_view_pinch`); the page is laid out and drawn
at the new scale when the fingers leave. A pinch ends early when the window loses
the focus or the tab is left. With an engine that lacks the function nothing
happens.

**Scroll by pressing the middle button on a page** (#718, the same group) is the
engine's autoscroll ([scrolling.md](scrolling.md)). It is off until it is turned
on, as other Linux browsers have it. A press in a text field does not scroll: it pastes.
The press that ends a scroll does not paste. The switch is grey with an engine that does not have the feature `MiddleClickAutoscrollSummit`.

**The middle button pastes selected text** (#804): the desktop's primary selection, in
the text field or the editable part it is pressed in, and not on a link there. The
front ends give the engine the primary selection as a second clipboard
(`webkit_summit_set_primary_selection`; `gnome/WebViewWidget.cpp`,
`kde/WPEDisplayQt.cpp`). Text a person selects in a page is offered there, as plain
text, once the selection rests. Text selected in a private or Tor window is not, nor
in a password field: every program can read it, and clipboard histories keep it. A
page gets the text only with the `paste` event of such a press. Where the desktop has
no primary selection (a Wayland compositor without that protocol), text selected in a
page still pastes in Summit's own pages on KDE.

## Find and Replace, and the selection (#710, #740)

Find and Replace… (the menu, or Edit) works on the text field that had the
focus, with core's `FindReplace.h`: `linux/common/ReplaceSession.cpp` runs its
steps in an isolated world (`WorldScripts.cpp`), and each front end's
`BrowserWindowReplace.cpp` is the bar. Use Selection for Find fills the find
field without moving the page; Jump to Selection scrolls to it; E-mail Page
Address opens a message with the page's title and cleaned address.

A window a page opens with a size of its own is a tab; "Open pop-up windows as
tabs" in Preferences › Tabs turns that off, and it is a small window of that
size (`Profile::popUps`).

Both switches are among the address field's commands ("wheel zoom", "pop-ups
as tabs"): the `setting:` rows of `core/Commands` open Preferences with that
setting in view and marked.

## Live folders (#737)

[Live folders](live-folders.md) are below the tabs of the vertical tab list, in
every space or in one. **New Live Folder…** (View) adds one. Its menu
(right-click; on GNOME also the button in its row, on KDE also the menu key)
refreshes, edits and removes it. A click opens a row's page in a new tab or goes
to the tab that has it; a middle click opens it in the background.
`linux/common/LiveFolders.cpp` asks, with the cookies of the folder's space, and
keeps the schedule; `linux/gnome/LiveFolders.cpp` and `linux/kde/LiveFolders.cpp`
draw the rows.

## Tools for the page (#719, #720, #732, #739)

`linux/common/PageTools.cpp` puts core's scripts into the pages while their
setting is on, and takes them out of open pages when it is turned off. The
switches are in Preferences › Browsing › Pages and Preferences › Appearance
(`PagePreferences.cpp` of each interface); all are off at first.

- **Automatic Picture in Picture** ([picture-in-picture.md](picture-in-picture.md#automatic-picture-in-picture-719)):
  `Window::select` asks before it shows another tab, and puts the video back when
  its tab is shown. This Site › Automatic Picture in Picture (GNOME: menu ›
  Page Tools; KDE: View) has the exceptions.
- **The Search button at selected text** ([browser-ui.md](browser-ui.md#search-button-for-selected-text-720))
  is a button of the window over the page. It never takes the focus. A press
  elsewhere, Escape, a menu, the find bars, zooming and another tab or window
  take it away. It searches in a tab next to this one, in the same container; in
  a private window with the engine for private windows and in a Tor window with
  the onion service, as "Search for" in the page's menu does.
- **Hide the toolbar while scrolling down** ([scrolling.md](scrolling.md#the-toolbar-goes-while-scrolling-down-732)).
  `Window::pageScrolled` feeds core's rule, one for each window. The page has the
  window's whole height from the start of the slide until the bars are back, and
  is moved with them, so it is laid out once each way and its text does not jump.
  GNOME: `SlidePane` moves the page along with `AdwToolbarView`'s own animation.
  KDE: a picture of the bars slides, and the layout's margins move the page.
  Without animations both change at once.
- **Dark pages** ([page-tweaks.md](page-tweaks.md#dark-pages-every-site-without-a-dark-version-739))
  follow the desktop's dark style. View › Dark Pages turns them on and off, This
  Site › Dark Page (GNOME: menu › Page Tools; KDE: View) is the site's exception. Private tabs learn their sites
  anew each time; Tor windows never darken a page.

## Pictures of a page (#711)

**Capture** (GNOME: menu › Print, Save and Share; KDE's File menu; or typed as commands) has the
visible page, the full page and an area ([browser-ui.md](browser-ui.md#pictures-of-a-page-711)).
The message bar shows the progress with Cancel, then the picture's size with
**Copy** and **Save…**. `linux/common/PagePictures.cpp` runs core's scripts and
asks the engine for each part of the page
(`webkit_summit_web_view_take_snapshot`); with an engine that does not have the
call it cuts the parts from `webkit_web_view_get_snapshot`, and a full page is
then at most 40 million pixels large. The file is a PNG with nothing in it but
the picture. Another tab, a navigation or Cancel ends the capture, and the page is
put back as it was.

## Groups in groups, and folders of pinned tabs (#736)

The rules are core's ([tabs-and-links.md](tabs-and-links.md#groups-in-groups-and-folders-of-pinned-tabs)),
the window's side of both desktops is `linux/common/TabNesting.cpp`. The vertical
tabs have a **header** for each group: a click closes or opens it (Left and Right
with the keyboard), its menu has the group's commands, among them Sort Tabs and
Move Group Into. A header can be dragged onto another one, and a tab onto a
header. A closed group shows only its header and the selected tab. The tab menu's
**Add Tab to Group › New Group Inside This One** starts an inner group. Whatever
is done to a group (close, move, tile, unload) is done to the groups inside it.

A pinned tab's menu has **Move to Folder**. In the vertical tabs a folder is one
tile with its first four icons. Across the top the pinned tabs stay side by side.

Rest the pointer on a closed group's header or a folder's tile, or click the
folder, for a **panel** that lists its tabs, with a filter; Return opens the first
one found. GNOME draws a header as part of its first tab's row, since the list has
one row for each page of the tab view (`linux/gnome/BrowserWindowGroups.cpp`); KDE
puts it above the row in the tab bar (`linux/kde/BrowserWindowGroups.cpp`).

## Pins of the profile (#1030)

Ordinary windows share the [pins of the profile](spaces.md). In the sidebar the favourites are the tiles. Below them
are the pinned tabs of the space as a tree with folders, then a line and the
ordinary tabs. Everything scrolls together, and Up and Down go from the last pin
to the first tab and back. In a folder's row Left and Right close and open it.
Return opens a pin.

- A pin gets its tab when it is used. Until then `Window::pinRows()` and
  `favorites()` say what to draw, and `Window::listedTabs()` has it for List All
  Tabs, the tab numbers, the address field's suggestions and MCP. Across the top
  every pin on show has a tab, as the strip has nothing else to draw: 60 at
  once, then 40 at a time (`Window::morePinsSoon`), so that hundreds of pins
  don't hold up the first page. Pins that are not loaded show their site's icon
  from the engine's store (`Browser::loadSiteIcons`).
- `linux/common/Pins.cpp` applies core's rules to the windows, `PinMenus.cpp`
  has the menus and what their items do. Whether a tab may become or change a pin
  is decided by `Window::mayPin` alone.
- GNOME (`linux/gnome/BrowserWindowPins.cpp`): the pins are items of the same
  `GtkListView` as the tabs, in a section of their own, whose header draws the
  line. That list makes widgets for 200 rows around its anchor;
  `followTabList()` moves the anchor while the sidebar scrolls.
- KDE (`linux/kde/BrowserWindowPins.cpp`): a `QTreeWidget` of its full height
  above the tab bar, which paints its rows as the tab bar does. A tab that is
  dropped on them and can't be pinned goes back to its place
  (`Window::takeBackTabDrag`).
- Dragging: nothing moves before the drop. A line or a frame shows the place
  that `summit::PinDropAt` gives, a closed folder opens after a moment, and the
  sidebar scrolls while the pointer is held at its end.
- A tab, several selected tabs, a pin or a folder dropped on a space's mark at the
  foot of the sidebar go to that space, with one Undo (#1360,
  `Window::dropOnSpace`). The mark under the pointer is lit when it takes them,
  and resting on it for 0.7 s shows its space: a tab can then be dropped between that
  space's tabs, a pin between its pins. The menu of a pin has **Move to Space**
  for the same.
- A pin whose page is loaded has the tabs' preview card; the others have a
  tooltip. Its row has a × while it is selected or has the pointer on it, which
  closes the tab and keeps the pin.
- Import from Another Browser can read another browser's sidebar from its file
  (#1039). `linux/common/SidebarFile.{h,cpp}` reads it in a thread, applies
  `src/core/SidebarImport` and keeps what Undo needs; the two `ImportWindow.cpp`
  have the rows. An open tab it brought is closed by Undo until it is selected.

## Keyboard shortcuts (#642)

Added 18 December 2026. Preferences › Shortcuts, as air/OS's
([browser-ui.md](browser-ui.md) "Keyboard shortcuts"): the registry's
commands that the shell has with their keys, a search field (name, keys or
synonym), and for the chosen command new keys, no keys, Reset, and Reset
All… (asks first). GNOME records keys in a small dialog (Escape cancels,
Backspace clears); KDE has a `QKeySequenceEdit` under the list (the last
combination pressed counts). "Mod" is Ctrl, Option is Alt and Ctrl (air/OS's
Control key) is Super/Meta. Protected keys (Copy, Cut, Paste, Select All,
Undo, Redo, Quit, Ctrl+Tab, Ctrl+1 to 9) and conflicts are answered with the
core's texts; keys another command had are taken from it. `settings:shortcuts`
opens the page. They are kept in the profile's `shortcuts` entry, shared
with air/OS.

Checked 18 December 2026 in the test container (cage, headless): on both
shells New Tab was moved to Ctrl+E and Focus Address to Ctrl+I in the page;
the menus showed the new keys, Ctrl+T and Ctrl+L did nothing, Ctrl+E opened
a tab and Ctrl+I put the typing in the address field, and all of it again
after quitting and starting with the same profile. Ctrl+C was refused ("kept
for Copy"), keys another command had were named ("Saving removes it from
Downloads"), and Reset All gave Ctrl+T back (on KDE checked 19 December,
with the saved keys empty again; Backspace then Ctrl+E in the key field
recorded Ctrl+E). Ctrl+Shift keys could
not be pressed in the container (wtype's Shift does not reach the shells'
shortcuts there, the defaults' either), so they were checked only in the
menus.

GNOME sets them as the application's accelerators
(`gtk_application_set_accels_for_action`, `gnome/Shortcuts.cpp`); KDE on
each window's actions (`BrowserWindow::applyShortcuts`,
`kde/BrowserWindowAgent.cpp`, editor `kde/Shortcuts.cpp`). The keys the
menus had before are the defaults (`shortcuts::SetFrontEndDefaults`), so
Copy Address stays Ctrl+Shift+C. A changed command has exactly the new
keys (Open Location loses Alt+D and F6 with them); any other action that
had those keys loses them until the change is undone.

**When a page uses the same keys (#1224).** Ctrl+F, Ctrl+G, Ctrl+R, Ctrl+S,
Ctrl+P and the zoom keys go to the page first when it has the focus, as in
Chrome and Firefox: an online editor keeps its own Find and Save. Summit's
command runs when the page leaves the key alone, when it doesn't answer
within a second, and when its process ends. New Tab, Close Tab, the address
field, Quit, full screen, switching tabs and all other commands come before
the page, whatever it does. A page that takes Ctrl+F can't hide Summit's
Find: the menu has it, F3 opens it, and Preferences › Shortcuts has a choice
for each of these commands ("The page's", "Press again for
Summit's", "Summit's command").

The shells offer a key with `OfferKey` (`common/PageKeys.cpp`) and send it to
the page: GNOME from the window's key controller, KDE by taking
`ShortcutOverride`. The engine says whether the page used it
(`webkit_summit_web_view_set_key_handler`). With an engine without that
function Summit's commands come first, as before.

## Spaces (#685)

View › Spaces, the marks at the foot of the vertical tabs, a sideways swipe
over them and Ctrl+Alt+Page Down / Page Up switch between named sets of tabs.
How they work, and what was checked, is in [spaces.md](spaces.md). The
shared part is `linux/common/Spaces.cpp`.

- A space's menu has **Close Unpinned Tabs** (#1356): all of its tabs but those on show and those with sound, the camera
  or the microphone. One Undo brings them back, and they are in Recently Cleaned (`Window::clearSpace`).
- A space's **Edit…** has its name, its icon and **Close tabs not used for** (#1361): as in Preferences, never, or a time
  of its own (`Browser::setSpaceHours`).
- **Recently Cleaned › Show All…** (#1355; History in GNOME, Go in KDE, or the command Recently Cleaned) opens
  `summit:archive`: a tab opened there goes to its space, and Remove and Clear take it from the list. There is no such
  page in private windows (`linux/common/Pages.cpp`).
- **Commands** (#1354, #1367; `linux/common/WindowCommands.cpp`, for the address field, keys, mouse buttons and gestures):
  a space by its number, New Space, Move Tab to Space (a list), New Pin Folder, pinning and favourites, closing,
  sorting and unloading tabs, Mute All Tabs (used again it unmutes those it muted) and Pause All Media (every window; a page that plays
  without a media element gets its Media Session's "pause"). The address field also finds spaces and folders of pins by
  name, not in private windows (`Window::showPlace`).
- **A pin that is on another page** (#1357) has a small arrow beside its icon. A click on either goes back to the pin's
  page; a favourite's tile has it as a mark and the way back in its menu. **Return All Pinned Tabs to Their Pages** in the space's
  menu does it for the space and the favourites; what isn't loaded isn't loaded for it.
- **New tabs** (#1372): Preferences › Tabs › Where new tabs open has the end, next to the current tab, and the top below the
  pins; "Open new tabs in the group of the current tab" is off at first and goes before the place (`Window::newTabByUser`).

## Compact Mode and Focus Mode (#686)

View › Compact Mode (Ctrl+Alt+S) and View › Focus Mode (Ctrl+Shift+F) hide
the bars and the tabs until the pointer rests at the window's edge or the
keyboard asks for them. The rules, the differences from air/OS and what was
checked are in [browser-ui.md](browser-ui.md) "Compact Mode and Focus Mode".

## First-run setup (#647)

Added 18 December 2026. As air/OS's ([first-run.md](first-run.md)): over
the first window of a new profile, GNOME an `AdwDialog` with an
`AdwNavigationView`, KDE a `QWizard`. Welcome (Use Recommended Settings,
or Customize…), Summit's own connections, search engine, protection level,
and importing, passwords and the default browser. The first time it cannot
be closed; if its window goes, the next window shows it. Run Setup
Again… (GNOME: More Tools, KDE: Help) shows it again with the profile's current
choices and Keep Current Settings. `--no-first-run`, WebDriver and the MCP
server skip it (stderr says why). Until it is done Summit holds its own
connections; finishing (`common/Setup.cpp`, `Browser::finishFirstRun`)
applies `firstrun::Apply`, releases them and starts the filter list, safety
list, link-rule and update checks that waited.

Checked 18 December 2026 in the test container, new profiles without the MCP
server: the setup came over the first window on both shells and could not be
closed; Use Recommended Settings changed exactly one thing in
`profile.json`, `setupDone` false to true (GNOME and KDE). Customize on
GNOME (two connections off, Bing, Strict, Bitwarden) saved
`services.off` ["feeds", "translation-models"], `searchEngine` bing,
`contentBlocking` aggressive, `savePasswords` false and opened Bitwarden's
store page. Run Setup Again showed Keep Current Settings. KDE's wizard pages
scroll (a wizard is as tall as its tallest page, and under cage the window
kept its first size, cutting off the buttons); Customize on KDE (19
December: Summit updates and Feeds off, Bing, Strict, do not save passwords)
saved `services.off` ["feeds", "updates"], `searchEngine` bing,
`contentBlocking` aggressive and `savePasswords` false.

## Default browser

As air/OS's Preferences: Preferences › General › Starting (KDE: Preferences ›
General, "Default browser") says which browser web links open in and has
**Make Summit the Default Browser** (`linux/common/DefaultBrowser.cpp`). It
runs `xdg-settings set default-web-browser works.airos.Summit.desktop` where
xdg-utils is installed (it knows KDE's and GNOME's own settings) and sets
GIO's default (`~/.config/mimeapps.list`) for `http`, `https`, `text/html`
and XHTML, the desktop file the packages install. From an AppImage it first
writes that desktop file into `~/.local/share/applications` (and its icon),
starting the AppImage where it is (`X-Summit-AppImage` names it); each start
updates it when the AppImage has moved or been updated into another file. Test:
`kit/ui/steps/defbrowser.txt` (GNOME: none before, `works.airos.Summit.desktop`
for https and text/html after, the button greyed out).

## Accessibility

As air/OS's View menu and Preferences › Browsing (GNOME: menu › View ›
Accessibility and Preferences › Appearance › Accessibility; KDE: View ›
Accessibility and Preferences › Appearance): **Caret Browsing** (F7), **Zoom
Text Only**, **Reduce Motion** and **Increase Contrast** (pages'
`prefers-reduced-motion` and `prefers-contrast` media queries, through the
display's WPE settings; at start only an aid that is on is set, so off leaves
the desktop's own choice), **Override Page Colors** (light text on black: a
user style sheet in every frame of every page, open ones included) and the
**smallest text size**. They are the profile's (`Browser::setAid`) and apply
to every window at once. Test: `kit/ui/steps/aids.txt`.

**Speech** (GNOME: menu › Page Tools; KDE: Edit › Speech; Speak in a selection's
menu): Start Speaking reads the selection, else the page's article, aloud
with the page's `speechSynthesis` from an isolated world, as air/OS's; Stop
Speaking ends it. The voices are eSpeak NG's, loaded at run time
([web-apis.md](web-apis.md#speech-synthesis-145)). Test:
`kit/ui/steps/speech.txt` (image `summit-uitest:speech`, with eSpeak NG).

**Screen readers.** A page's accessibility tree is in its web process, on the
AT-SPI bus. WebKit gives the view that tree's root ("bus name:path",
`wpe_view_accessible_bind()`). On GNOME the web view widget
(`WebViewWidget.cpp`) embeds it with GTK 4.14's `GtkAtSpiSocket` as its
first accessible child, as WebKitGTK's web view does. A screen reader walking
the window's tree then reaches the page, and the page root's `Parent` is the
widget. GTK embeds the socket only once the widget's own accessibility object
exists on the bus, which is when a screen reader first asks for it, so the
socket is parented again at each query of the widget's children. The first
walk of a new page finds the widget without the page; the next one finds it.
Checked on 19 December: from the application's root, the second walk reached
the page's buttons with site isolation off, and both the page's and a
cross-site iframe's with it on.

On KDE, `linux/kde/PageAccessible.cpp` does it (#773). Qt's AT-SPI bridge
answers for all of its objects with one `QDBusVirtualObject` and cannot name
another process's object as a child. Once a screen reader runs, Summit takes
that object's place on Qt's connection: it answers what is asked about the
children of a page's widget, with the page's root first, and hands every other
call to Qt's object. It tells the page's root its parent
(`org.a11y.atspi.Socket.Embedded`), and the screen reader when a page's root
comes or goes (a new page, a new web process). A field's name comes from its
label without the `&` of the label's shortcut (`Announce.cpp`).

On GNOME a placeholder is no name: a new text field without a label of its own
gets one with `NameField()` (`linux/gnome/Announce.h`), otherwise a screen
reader says only "text". A dialog names the field that starts with
`adw_dialog_set_focus()` before it is shown; a field that takes the focus
after that is not read.

A preference that does not take what was typed says why in a sentence under the
field, and a screen reader says it, each time (#839). The sentences are in
`src/core/EntryProblems.h`; `Refuse()` (`linux/gnome/EntryProblem.h`) and
`refuse()` (`linux/kde/EntryProblem.h`) show and speak them.

Checked on 23 December with Orca 50 on both shells, on X11 and on Wayland
(GNOME's compositor, headless): Tab and the heading key go into and out of
another site's frame, and Ctrl+L and Escape move between the page and the
address field. Orca needs a compositor that hands it the keys
(`org.freedesktop.a11y.Manager`).

What appears without taking the focus is announced: the tab switcher's tab,
the row chosen under the address field, messages, and what Find and Replace
did. GNOME uses `gtk_accessible_announce()`. KDE uses `linux/kde/Announce.cpp`,
which sends the AT-SPI signal over Qt's own connection: Qt has announcements
only since 6.8 and Summit is built with 6.4, whose bridge drops
`QAccessible::Alert`. Checked with Orca's debug log (`orca --debug-file`).

## Tab tiling

Tab tiling (#336) works as it does on air/OS. It uses core `TabTiling`, and
docs/tab-tiling.md describes the feature. A window shows several of its tabs
at once (up to 16, four rows of four): side by side, stacked, in a grid, or
in a layout made by tiling a tab beside one side of another. air/OS's Split
View strip (a tab dropped onto another tab, a tiling shown as one entry) is
not in the GNOME and KDE strips yet.

- **Menus.** Making and changing tilings:
  - The tab menu has **Tile with ▸** (the window's other tabs) and **Untile
    Tab**.
  - **View › Tiling** has Tile with
    Previous Tab, Untile, Side by Side, Stacked, Grid, Next Tile, Previous
    Tile and Follower Mode.
  - Ctrl+Alt+] and Ctrl+Alt+[ move between tiles.
  - The address field knows **Split View**, **Next Pane** and **Previous
    Pane** (#952), and **Duplicate Tab** and **Media Controls** as well; each
    is offered when it can do something, and can be given keys in
    Preferences › Shortcuts.
  - The link menu's **Open Link in ▸** has **Tiled Tab** and **Tiled
    Follower Tab**.
- **Focus.** The selected tab is the focused tile, with a ring in the
  accent colour, and the toolbar follows it. A press in another tile focuses
  that tile first.
- **Splitters.** The gaps between tiles are splitters: drag them to resize
  tiles, double-click one to make the tiles beside it equal (#1369). The commands "Pane on the Left", "Pane on the
  Right", "Pane Above" and "Pane Below" go to the tile there; they have no keys at first.
- **Selecting tabs.** Selecting a tiled tab shows its whole tiling. Selecting
  any other tab shows that tab alone.
- **Session.** Tilings are saved with the session and come back with it.
- **In the code.** `Window` (linux/common) keeps the tilings. While a tiling
  is on screen, its tabs' page widgets move into a tile area that covers the
  tab view: `SummitTileArea` on GNOME (gnome/TileArea.cpp), `TileArea` on KDE.
  They go back to their tabs when the tiling leaves the screen.
- **GNOME and offload.** On GNOME, a page widget composites through GTK while
  it is a tile, with its graphics offload off. An offloaded frame (a Wayland
  subsurface) kept showing its old picture after the tile was resized.
  `SUMMIT_TRACE_FRAMES=1` logs every frame the engine hands a GNOME page
  widget, with the frame's size and the widget's, which is how this was
  found.
- **MCP.** `tabs` reports each tiled tab's tiling, frame and number of
  splitters. `tab_control` takes `tile` (`with`, `side`), `untile`,
  `end_tiling`, `arrange`, `splitter` (`index`, `position`), `follower_on` and
  `follower_off`.
- **Follower mode.** With two tiles, links clicked in the focused tile load
  in the other tile. A script in its own world ("summit-follow") listens for
  clicks on the window, after the page's own listeners. It sends a link only
  while a handler is registered on the leader's content manager, which is
  the case only while the mode is on.
- **Dragging a tab onto the page.** A tab dragged from the strip over the
  page shows a "Drop to tile" panel on the half of the tile under the
  pointer where the tab would go: the side nearest the pointer, as on
  air/OS. Dropping tiles it there and focuses it. A tile dragged onto
  another tile of its tiling moves to that side. Nothing happens over the
  tab's own tile or on a full tiling: the tab goes back to its place.
  `Window::tileDropAt` (linux/common) works out the tile and side with
  core's `TileDropSide` and `TileDropRect`.
  - GNOME: the tab bar detaches a dragged page and hands it back when the
    drag ends (`create-window` gives this window's own tab view, and the
    page goes back to its place). A drop
    target on the page area captures the drop ahead of the one the tab bar
    puts on the tab view, which would move the tab to the strip's end.
    The tiling is made once the page is back.
  - KDE: a tab pulled up or down out of the strip starts a drag
    (`application/x-summit-tab`). While it is dragged, the page shows the
    tab that was selected before the press, or a neighbour, as GNOME's
    does. The page stack takes the drop.
  - Test: `kit/ui/steps/tiledrag.txt` (GNOME) and `tiledrag-kde.txt`, with
    the kit's `vptr` (a pointer for cage through wlroots' virtual pointer
    protocol: the `ptr` step) dragging the tab.
- **Tile Group** (a grouped tab's group menu): the group's first 16 tabs
  in one tiling, side by side for two, else a grid.

## Tor windows

Private windows with Tor (#556), as air/OS's (#330-#332): **New Private
Window with Tor** (Shift+Alt+N) sends every page of the window through a tor
that Summit runs itself from the system's tor program (install the `tor`
package). A window has a Tor page while tor connects, onion sites, bridges in
Preferences › Privacy › Tor, and New Tor Connection for This Site
(Ctrl+Shift+U). docs/tor-windows.md ("Linux") has how it works and the leak
test.

## Locking private windows

Lock Private Windows (#430), as air/OS's: the File menu's **Lock Private
Windows** hides every private and Tor window and pauses its media. A dialog
then offers Unlock (the windows come back as they were) or Close Them (their
sessions end). Preferences › Privacy › History and Data locks them after
1-60 minutes without input in Summit's windows, and also when the desktop's
screen saver starts (the `org.gnome.ScreenSaver` or
`org.freedesktop.ScreenSaver` `ActiveChanged` signal). It closes them after
1-24 hours without input. As on air/OS, where fprintd knows a finger of the
user only a finger unlocks them (15 December 2026): the dialog shows the
fingerprint glyph, "Touch the fingerprint reader to show them again",
what the reader says ("Not recognized. Try again."), Try Again and Close
Them; Escape does not unlock. Without a reader Unlock shows them again
(Linux has no primary password; the keyring guards the saved data). Tests
`kit/ui/steps/lock-finger.txt` and `lock-finger-kde.txt` (stand-in
fprintd). `linux/common/PrivateLock.cpp`; tests
`kit/ui/steps/lock.txt` (menu, Unlock), `lock2.txt` (one minute, Close Them)
and `lock-kde.txt`. These need `PROFILE_JSON` with `"lockPrivateWindows": 1`
and a valid profile (`tabs`, `bookmarks`, `history`).

## Profiles

To use [Summit Sync](sync.md) with your own cloud storage, open
**Preferences → Sync** on GNOME or **Settings → Configure Summit → Sync**
on KDE. The Secret Service keyring is shared by the
OS user, so only the default browser profile offers password and passkey
sync. Unlock the keyring when the desktop asks for it.

Browser profiles (#157) work as they do on air/OS. Each profile has its own
settings, history, bookmarks, reading list, extensions, cookies and website
data.

- **Starting one.** A profile runs in its own Summit process, started with
  `--profile=ID`. The process owns the D-Bus name
  `works.airos.Summit.Profile_<id>`, so a second start of the same profile
  hands its windows to the running process. The default profile keeps the
  name `works.airos.Summit` and needs no option.
- **Where it is kept.** A profile's folders are `Profiles/<id>` under
  Summit's config, data and cache folders. The default profile uses those
  folders themselves. `~/.config/summit/profiles.json` lists every profile
  with its name and colour (core `BrowserProfiles`), and every running Summit
  watches that file.
- **The menu.** More Tools › Profiles in the main menu (File › Profiles on KDE)
  opens a window of any profile, starting its process if needed. New
  Profile… asks for a name, picks an unused colour and opens the new
  profile.
- **The label.** Once there is more than one profile, each window shows its
  profile's name on its colour in the header bar or toolbar.
- **Preferences.** Preferences › General › Profiles lists the profiles with
  Open and Delete…. Deleting moves the profile's folders to the Trash, after a
  confirmation, and removes the key of its sync file from the keyring (#826):
  a profile taken out of the Trash asks for the sync password again. Saved
  passwords and passkeys are shared by all profiles and stay. A deletion that
  is cut short (Summit was killed, the keyring stayed locked) is noted under
  `deleting` in `profiles.json` and finished at the next start of any profile;
  until then no new profile gets that folder. A profile can't be deleted while
  it is running, nor can the default profile or the window's own.

## Safe Mode

`summit-gnome --safe-mode` or `summit-kde --safe-mode` (#628, as air/OS's)
starts Summit to find out whether an extension or the last session is the
problem:

- **One new window.** The last session isn't restored. It stays saved as it
  was, and closing or quitting doesn't overwrite it.
- **No extensions.** The installed extensions aren't loaded or updated in
  this run. The extension host still starts, because containers need it.
- **A bar over the page** says what is off and offers **Restore Last
  Session** and **Turn Extensions Back On**. After one of them, it keeps
  offering the other.
- **Only this start.** The option counts only for the process that opens the
  windows. A second launch that hands its windows to a running Summit
  ignores it, and the next normal start is unchanged. WebDriver runs
  (`--automation`) ignore it too.

## Feeds

Feeds (#335) work as on air/OS, with the shared core's store, parser and pages
(`src/core/Feeds`, `src/core/FeedPages`) and `linux/common/Feeds.cpp` for the
rest:

- **The feed button** beside the address field (GNOME: the RSS icon in the
  header bar; KDE: the toolbar's Feed button) shows when the page lists feeds
  (`<link rel=alternate>` of RSS, Atom, JSON Feed or RDF). One feed opens its
  preview, more a menu of them, the followed ones marked. Not in private
  windows.
- **The preview** (`summit:feed?url=`) shows the feed's posts before it is
  followed, with its name, folder, how often to look and *Notify me of new
  posts*. A feed document opened directly (an XML page that is a feed) shows
  as its preview once; *Show the feed file* and Back show the file.
- **The Feeds page** (GNOME: menu › Bookmarks › Reading List and Feeds; KDE: Go › Show Feeds;
  `summit:feeds`): unread, all, starred, per feed and folder, search, mark
  read, star, save to the Reading List, each feed's settings, Refresh,
  Unfollow (asked first), Import OPML and Export OPML.
- **The refresher** fetches due feeds every minute (four at once, the first
  look 15 s after start) with conditional requests (ETag, Last-Modified) and
  each feed's interval, Cache-Control max-age and back-off after failures.
  Summit's own requests' user agent, TLS 1.2+ and the system's CA bundle,
  8 MB at most. New posts of a feed with notifications on show as a desktop
  notification (`org.freedesktop.Notifications`) whose click opens the Feeds
  page. `Summit feeds:` lines in the log say what each fetch found (which feed:
  only with `SUMMIT_LOG_NAMES=1`).
- Kept in `~/.local/share/summit/Feeds/` (`feeds.json`, a `posts-ID.json` per
  feed), the same files as air/OS's.

## AutoFill

Added 12 December 2026, as air/OS's (#149): addresses and form history.
air/OS's page script (`kAutoFillScript` in `src/ui/PageScripts.cpp`, which
Linux builds too) runs in every frame in a script world of Summit's own,
`summit-autofill-forms`, that pages can neither see nor post from; Summit
adds the sending frame's origin to its messages there, since Linux's script
messages do not say. When a field of an address form gets the focus after a
click or a key, the saved addresses that have something for the form are
listed under it (`linux/common/AutoFill.cpp`; GNOME: a popover that never
takes the focus; KDE: a list over the page). Typing filters the list, Up and
Down choose, Enter fills the form from the chosen address (only the fields
it has), and Escape, a click elsewhere or another tab closes it. Only the
top document and frames of the page's own site get a list. Any other text
field offers what was typed into fields of its name before (the form
history, `form-history.json` in the profile, `core/FormHistory`). A form
sent with a new address asks "Save this address for AutoFill?"; private
windows fill but never save, and their forms add nothing to the history.
Preferences › Passwords and AutoFill turns each part on or off, lists the saved
addresses (each removable) and clears the form history. Clear History and Website Data ("History and form
values", all or a time range) and Forget This Site clear it too (#1321), here
and, while form history is synced, on the other devices; both say so then.
Quitting clears it only with "Form values" under "When Summit quits, clear". A time range takes the values last used in it, also those first typed
before it began. Clearing only cookies leaves them. An extension clears them with
`browsingData`'s `formData`, not with its `history`. The helpers shared with
air/OS are in `src/core/AutoFill` (#552 moves air/OS onto them).
Payment cards (15 December 2026), as air/OS's: a form sent on a secure
page (https, the computer itself, or a file; `SUMMIT_AUTOFILL_INSECURE_CARDS=1`
for tests) with a new card number asks "Save the card Visa •••• 4242 for
AutoFill?" (Update for a saved card's new expiry or name). Cards are kept in
the keyring (`works.airos.Summit.Card`: brand and last four digits as
attributes, the name, number and expiry as the secret; never the security
code; `linux/common/Secrets.cpp`). Card fields of secure pages list them
("Visa •••• 4242", the name and expiry); choosing one asks for a finger
first where fprintd knows one ("Touch the fingerprint reader to fill in a
payment card on *site*", five minutes per confirmation), then reads the
number and fills the form. Insecure pages get "Summit fills in payment
cards only on secure (https) pages." Preferences › Passwords and AutoFill ›
Saved Cards lists them with Remove and Add Card…. The card checks shared
with air/OS (`CardNumberDigits`, `CardBrand`, `MaskedCard`, `CardExpiry`)
moved to `src/core/PaymentCards`. Test `kit/ui/steps/card.txt` and
`card-kde.txt` (`www/card.html`, typed for real: the script takes trusted
input only): saved, listed, a finger, the form filled without the security
code, and the next fill without a second question.

Checked in the test container (GNOME and KDE), with the MCP `click` tool
for the trusted input the script waits for and wtype for the keys: the list
showed the saved address under First name, Down and Enter filled first and
last name, street, city, postcode and e-mail; a sent form saved its "Pet's
name" value to the form history (that field then offered the address: the
shared script takes "Pet's name" for a name, #552); a form sent
with a new address offered to save it, and Save put it in the profile.

## Translation

Pages are translated on the computer (#334), with air/OS's translator
(`linux/common/Translation.cpp`; the resources are air/OS's,
`resources/translation`, built into the binary):

- After a page loads, `document.js` samples its text in the isolated world
  `summit-translation` and the shared detector (`core/PageLanguage`) names its
  language. A page in another language than the one pages go to (Preferences
  › General › Translation, else the system's) shows the translate button, and
  a line over the page offering to translate it, as the rules say
  (`DecideTranslation`: never for the site, never or always for the language,
  whether to offer at all). *Translate Page…* (GNOME menu, KDE Tools) asks
  whatever the rules say, or says why it cannot.
- Every call of `document.js` runs in a task of its own, which a message
  brings about (`src/core/ScriptTask.h`); its value comes back as a promise.
- **Translation rules** and **Language packs** (#952, Preferences › Browsing ›
  Translation; `linux/gnome/LanguagePreferences.cpp`,
  `linux/kde/LanguagePreferences.cpp`): the rules in a list, to add and to
  remove; each language's files with their size, downloaded ahead of time or
  removed. A download goes on when Preferences close, and it is one of
  Summit's own connections ("Translation models", which can be off) through the
  profile's network settings. What packs and rules are is `core/TranslationModels`.
- **Translate automatically when Blend in is on** uses downloaded language
  files on the selected page. It is off by default. The site and language
  rules still apply. See [automatic translation](page-translation.md#automatic-translation-with-blend-in-521).
- Translating downloads the language pair's models once (pinned in
  `models.json`, checked by size and SHA-256, kept in
  `~/.local/share/summit/TranslationModels`, over the profile's network
  settings), then runs Bergamot (WebAssembly) in a hidden page of Summit's own:
  an ephemeral session, a random `summit-translate://` origin that only that
  page is answered on, and a self-only content security policy. The page's
  text goes over in batches and comes back as text; new text on the page is
  translated as it appears (once a second, the shown tab). The translator's
  page goes after five minutes without work.
- The translate button's menu: Show Original, other languages to translate
  from or to, always or never this language, never this site, and whether to
  offer. Nothing leaves the computer but the model downloads.
- The engine drops a named script world that nothing refers to, and the page
  script's state with it: each page's content manager registers a message
  handler in the translation world to keep it (`Translation::pageCreated`).
- **Translate Text…** (GNOME menu, KDE Tools) and the selection's
  **Translate Selection** (the page's context menu) open the Translate window,
  as air/OS's (`gnome/BrowserWindowTranslate.cpp`,
  `kde/BrowserWindowTranslate.cpp`): typed, pasted or selected text (up to
  20,000 characters), its language detected or chosen, the target language
  (pages' language, else English), swap and copy. It runs on the same
  translator as pages (`Translation::translateText`, the service page's
  `translateText`); a page translation in progress stops for it. air/OS's
  history of translations is not kept.

## Web apps

A website can be installed as an app (#75), as on air/OS
(`linux/common/WebApps.cpp`):

- **Install as App…** (GNOME: menu; KDE: File) reads the page's web app
  manifest (name, start address, scope, icon), or its title and icons, and
  asks. Installing writes a desktop entry,
  `~/.local/share/applications/works.airos.Summit.app-ID.desktop`, that runs
  `summit --app=ID`, with the app's icon (PNG or SVG; an .ico's best picture
  as PNG) in `~/.local/share/summit/Apps/`. The app then opens.
- **An app's window** has no tabs or address field: Back, Forward and Reload,
  and the page's title (GNOME: in the header bar, with the site when the page
  is outside the app; KDE: the window title). A clicked link to a page
  outside the app's scope opens in a browser window, as does *Open in
  Summit*; redirects (a sign-in's) stay. Apps' windows are not part of the
  session that Summit reopens; launching an app whose window is open brings
  it forward (a running Summit takes `--app` over D-Bus).
- **Preferences › Browsing › Web Apps** lists them; removing one removes its
  desktop entry and icon (the site's data stays). The profile keeps the apps
  (`webApps`), as air/OS's does.

## Energy Saver and the Task Manager

Energy Saver ([energy-saver.md](energy-saver.md), #626) reads UPower's
`OnBattery` (system bus; without UPower it says "no battery state" once) and
GLib's power-profile monitor (power-profiles-daemon's power-saver profile)
every 30 s, and a battery under `/sys/class/power_supply`. While it saves it
calls the engine's `webkit_summit_set_low_power_mode()` (found with `dlsym`;
an older engine logs "the engine has no low power mode") and unloads unused
background tabs with the core rules (`linux/common/Energy.cpp`; POST answers
from the decide-policy request method, downloads from
`webkit_download_get_web_view`). Settings › General › Energy has the same
choices as air/OS.

The busy-tab notice, Task Manager (GNOME: menu › More Tools; KDE: Tools;
Shift+Esc), the `task_manager` MCP tool and the unresponsive-page notice
(`notify::is-web-process-responsive`: Wait / End This Page) are described in
[task-manager.md](task-manager.md); processes are read from
`/proc/<pid>/stat` and `statm` (`linux/common/TaskManager.cpp`).

## Picture formats

Beside PNG, JPEG, GIF, WebP and SVG, the engine shows AVIF and JPEG XL
(`USE_AVIF` and `USE_JPEGXL` in `tools/linux/build-engine.sh`). HEIC and JPEG
XR are only built for air/OS (`USE_HEIF`, `USE_JPEGXR`): a page's HEIC picture
stays empty here, as on Windows.

## Video codecs

Added 23 December 2026. Codecs come from the distribution, and some do not
have all of them. `linux/common/VideoCodecs.cpp` asks GStreamer, in a process
of its own (`summit-gnome --video-codecs`, two seconds after the start and
when Preferences open), for decoders of H.264, HEVC and MPEG-4 Part 2, which
stands for FFmpeg's. Where one is missing:

- **On the video.** A page script in an isolated world
  (`src/core/VideoCodecHelp.cpp`) finds videos that show nothing: without a
  source they can use, with sound but no picture, or waiting for a Media
  Source that stays empty. It looks into open shadow trees too, where Reddit's
  player is. The message says which codec is needed when the page names it,
  and "probably" otherwise; it has **Install Codecs…** when the
  distribution's own repositories have it, and **How to Fix This**. Dead
  links, blocked addresses, sound files and encrypted videos get none. With
  H.264 there, only plain files are looked at, not Media Source players,
  which fail for other reasons. Players in closed shadow trees, and sites
  that show a text of their own instead of a video, are not seen.
- **In a bar**, once per start, when H.264 is missing, until **Don't Show
  Again**.
- **In Preferences › Browsing › Pages**: Video codecs, with what this
  computer plays, **Install…** and **Help**; and a switch for the message on
  videos (`videoHelp` in the profile).

Installing runs the package manager with `pkexec`: the system asks for the
password and shows the command. Fedora: `dnf -y install openh264
gstreamer1-plugin-openh264 gstreamer1-plugin-libav` (Cisco's library, from
the `fedora-cisco-openh264` repository that Fedora enables). Debian, Ubuntu
and what is made from them: `apt-get update`, then `apt-get install
gstreamer1.0-libav gstreamer1.0-plugins-bad`. Success is what a new
`--video-codecs` finds, not the exit status. Web processes keep the decoders
they started with, so Summit has to be started again. There is no button on
image-based Fedora, in the AppImage (it has codecs of its own) and elsewhere;
nor for HEVC on Fedora, which only RPM Fusion has. **How to Fix This** and
**Help** open <https://summitbrowser.works/linux-codecs/> at the system's part.

Do not suggest `dnf swap mesa-va-drivers mesa-va-drivers-freeworld`: on
Fedora 44 and 45 it removed `mesa-dri-drivers` and `mesa-libgbm` in a
container. `dnf install mesa-va-drivers-freeworld` did not.

Tests: `tests/VideoCodecHelpTests.cpp`, `tools/test-video-codec-help.mjs`.

## Debugging tools (MCP server)

Added 12 December 2026. Like air/OS ([mcp.md](mcp.md)), Summit for Linux can
run a [Model Context Protocol](https://modelcontextprotocol.io) server, so a
client such as Claude Code can look inside the running browser on the
computer that shows a problem. It is off unless Preferences › Developer ›
Debugging Tools turns it on (the same `mcp` profile entry as air/OS: port,
only from this computer, also in private windows, the access token). While a
client is using the tools, and for 20 seconds after its last call, the address
bar shows a robot icon and diagonal stripes; a server that only listens shows
nothing. Hover over the robot to see the client's name and where the server
listens. Copy Client Configuration
puts the `mcpServers` entry and the `claude mcp add` line on the clipboard.
New Access Token cuts off clients that have the old one. With `--testing`,
`SUMMIT_MCP=1`, `SUMMIT_MCP_PORT`, `SUMMIT_MCP_TOKEN`, `SUMMIT_MCP_LOCAL=0`
and `SUMMIT_MCP_PRIVATE=1` set it for one run, and Preferences only show it.

The server is air/OS's (`src/core/Mcp*`: JSON-RPC over HTTP, a bearer token
compared in constant time, 127.0.0.1 unless the network is allowed);
`linux/common/Mcp.cpp`, `McpPageTools.cpp` and `McpBrowserTools.cpp` have
the Linux tools, 52 of them:

- `summit_info`, `tabs`, `open_tab`, `open_window`, `navigate` (waits for the
  load), `tab_control` (select, close, mute, pin, zoom, discard). Tab ids are
  `WINDOW.TAB`; empty is the front window's shown tab.
- `screenshot`: the engine's snapshot of the page (`webkit_web_view_get_snapshot`,
  visible or whole document), as a PNG scaled to at most `max_width`.
- `evaluate`: JavaScript in the page's world or an isolated one, an expression
  or a function body (await allowed). `dom`: an outline of the visible links,
  buttons and fields with selectors and points, the page's text, or HTML.
- `click`, `type_text`, `press_key`, `scroll`: real input through the WPE view
  (`wpe_view_event`), so the page gets trusted events and a user gesture.
  Keys carry the physical key of the keymap's first layout (`event.code`),
  characters it lacks go as an input method gives them, and scroll deltas are
  in page pixels (the engine scales a touchpad's by 2.5).
- `page_protections`, `content_blocker`, `downloads`, `extensions`.
- `containers` (id, name, color, icon); `open_tab` takes `container` and
  `tabs` reports each tab's (0 for none, #528).
- `site_shield`: a shield panel choice for a tab's site (`content-blocker`,
  `shields`, `fingerprinting`, `javascript`, `https-only`, `hardened`,
  `forget`), as the panel makes it (`Browser::changeShield`).
- `processes`, `threads`, `cpu` (a measured interval, the busiest threads),
  `memory` (`smaps_rollup`): Summit and every process under it, with roles
  (browser, web, network, sandbox).
- `logs`: standard error of Summit and of the engine processes started after
  the server, from a pipe Summit reads (lines still reach the terminal or
  journal), with `*`/`?` patterns and a sequence number to follow.
- `environment` (secret-looking values left out) and `graphics`: the GPUs and
  their drivers from `/sys/class/drm`, which of Summit's processes have a GPU
  open, and the video decoding variables.
- On the Web Inspector protocol, as air/OS's (added 15 December 2026):
  `console` (what the page logged and the engine reported, with locations
  and stacks), `network` (requests with status, timing, sizes and failures;
  one request's headers and body), `page_metrics` (navigation timing,
  paints, resources, DOM size, the animation frame rate), `page_media`,
  `timeline` (main-thread work by kind, rendering frames and the longest
  tasks; `scroll` sends a wheel burst), `resource_usage` (the web process's
  CPU per thread and memory by category), `layers`, `heap` (a snapshot by
  class, or a full collection), `page_render` (WebCore's own painting, to
  compare with `screenshot`), `inspector` (any protocol command) and
  `page_detach`. Each tab gets one session on first use, kept so console
  and network are collected from then on (`core/McpInspector`, the
  developer tools' model). `console`, `heap` and `inspector` also take an
  extension's background page (`extension`), started when it is not
  running. The engine's side is `webkit_summit_web_view_inspector_connect`
  and `webkit_summit_extensions_inspector_connect`
  (`UIProcess/API/wpe/SummitInspectorSessionWPE.cpp`, Linux only): a
  protocol frontend like air/OS's `BWebKitInspectorSession`, whose messages
  reach the application on the main loop; developer extras are on while a
  session is open, as there. Test: `kit/ui/steps/inspect.txt` (GNOME, page
  `www/inspect.html`) and `inspect-ext-kde.txt` (KDE, profile
  `extprofile.json`, `SUMMIT_TEST_INSTALL=/tmp/www/sidebar.zip`): every tool
  answered, the console had the page's log, warning, late error and 404
  with locations, `layers` named `div#box` and `video#v`, and an extension's
  background page answered `inspector`, `console` and `heap`.
  `memory_action` gc collects a tab's heap (or every tab's) and gives the
  web processes' resident memory before and after; WPE has no way to drop
  caches as under memory pressure (air/OS's release-memory).
- The browser's own, as air/OS's (added 15 December 2026): `bookmarks` (the
  tree with ids; `import` or `export` a path as the File menu does),
  `feeds` (list, posts, follow, unfollow, refresh, read, OPML import and
  export, on the shared core store), `preferences` (the profile's settings;
  `show` opens Preferences, through the shells' `preferencesOpener`),
  `updates` (the installed package, the daily check and its last answer;
  `do` check asks now, as Check for Updates… (GNOME: More Tools, KDE: Help)), `clear_data` (history,
  site data and cache for all time, as Clear History and Website Data,
  waiting until the engine has removed them), `privacy_test`, `tor`
  (`new_circuit`, as New Tor Connection for This Site), `extension_control`
  (the extension list's switch) and `install_extension` (without the review,
  as `SUMMIT_TEST_INSTALL`; unsigned packages need developer mode, as from
  the File menu).
- The system's: `set_environment` (for engine processes started after),
  `restart_process` (a tab's web process through
  `webkit_web_view_terminate_web_process`, or a web process's pid),
  `syslog` (the journal, else /var/log/syslog or messages, else dmesg),
  `crash_reports` (systemd-coredump's list and `coredumpctl info`, else
  apport's /var/crash) and `stacks`: every thread's kernel state and wait
  channel, and gdb's stack traces when gdb is installed and may attach.
  Yama (`ptrace_scope` 1, Ubuntu's default) lets only a process's ancestors
  trace it, so Summit names the gdb it starts as its tracer for its own
  process (`PR_SET_PTRACER`); the engine's processes need `ptrace_scope` 0
  (Fedora's default) or root. WPE does not say which web process is a tab's,
  so `stacks` takes a tab only when there is one web process.
  Test: `kit/ui/steps/mcp-browser.txt` (GNOME, sway in the `swaygdb` image
  for gdb and curl) and `mcp-browser-kde.txt` (profile `extprofile.json`):
  every tool answered; the export/import round trip made "Imported from
  Summit"; a followed feed was fetched with its two posts; an extension
  installed, turned off ("Turned off", unloaded) and on again; the
  restarted tab's web process was replaced; gdb gave Summit's stacks with
  function names.

Calls run on the main loop and give up after 10 to 30 s with "Summit's main
thread did not answer", so a hung browser still answers `processes`, `cpu`,
`threads` and `logs`.

- `frame_stats` and `page_frame` (15 December 2026), as air/OS's: both
  shells tell `linux/common/FrameStats.cpp` each frame the engine delivers to
  a page view and when it reached the screen (GNOME after the frame clock's
  paint, KDE when the framebuffer is swapped), and hand over the frame they
  show (GNOME downloads its texture; KDE reads its framebuffer, cut to the
  page). `frame_stats` gives fps, gaps and the longest wait for the screen;
  `scroll=true` sends 60 wheel notches at 60 a second first. Linux has no
  direct present, so `direct` is 0. Test `kit/ui/steps/frames.txt`: about
  50 fps (GNOME) and 55 fps (KDE) in a scroll burst, no gap over 33 ms, and
  the page's frame as a PNG.
- `profile` (15 December 2026): each tick (default every 5 ms) the threads
  the kernel shows running are stopped for a moment and unwound by elfutils'
  libdw, which Summit loads when asked (GStreamer brings it; Linux builds
  have no frame pointers to walk). Then air/OS's report: self, inclusive,
  by library, and each busy thread with its CPU time and top functions.
  Yama lets Summit trace the engine processes it started, through the
  sandbox; its own process is sampled by `summit-gnome --mcp-profile`, a
  helper it names as its tracer. Names come from the libraries' symbol
  tables (exported names only when a package strips them), else
  library+offset; JIT code shows as "(JIT or unknown)". Test
  `kit/ui/steps/prof.txt`: a page busy in JavaScript and canvas showed
  `Performance::now` and the requestAnimationFrame callback chain on the
  web process's main thread; Summit itself showed the content blocker's
  rule compiler on its ListStore queue.

- `engine_report` and `media` (15 December 2026), as air/OS's: the engine's
  processes answer air/OS's process diagnostics
  (`Shared/haiku/ProcessDiagnosticsHaiku.cpp`, `WebProcess/haiku/
  WebProcessDiagnosticsHaiku.cpp`, built on Linux with `USE_SUMMIT_DIAGNOSTICS`)
  over the engine's own IPC instead of a port (`Shared/wpe/
  ProcessDiagnosticsReceiver`, a work queue, so a busy main thread still
  answers "did not run the request within N ms"). `engine_report` with no
  process gives the browser's pid and the engine's web, network and
  prewarmed processes with their pages; with `pid` or `tab` the topics
  (`pages`, `graphics`, `compositor`, `memory`, `media`, ...), `action`
  `gc` or `release-memory`. `media` asks each web process for its media
  elements: state, frames, and the GStreamer pipeline's decoders and sinks
  (whether each is hardware). The C side is `UIProcess/API/wpe/
  SummitDiagnosticsWPE.cpp` (`webkit_summit_web_view_get_web_process_id`,
  `webkit_summit_process_diagnostics`, `webkit_summit_engine_report`). Test
  `kit/ui/steps/diag.txt`: a playing video's `vp8dec`/`vorbisdec` pipeline
  and frames, the compositor on the Tesla P4 at 30 fps, a collection, a
  1 s profile, an 8 s busy loop answered within the 1 s timeout, and the
  network process's report.

The MCP tools now match air/OS's (Linux adds `containers` and `site_shield`).

Checked in the test container on the NVIDIA Tesla P4: every tool answered.
`dom` outlined a test page; `click` on `#b` twice gave "clicked 2" and a
click on a link loaded it; `type_text` "Hi Zoë!" into a field gave exactly
that, with `event.code` KeyH, Digit1 and so on; `scroll` 500 moved the page
500 pixels; `graphics` showed the browser and web processes holding
`/dev/nvidia0` and `renderD128`. Without the token the server answers 401.
Turned on in the profile, both shells served on its port with its token and
showed the badge; GNOME's Preferences group showed the status "Listening on
http://127.0.0.1:7790/mcp · 24 tools" at the time (KDE's dialog cannot be driven in the
test container, so its group is only built).

### Agent browsing (#648)

Added 18 December 2026, as air/OS's ([mcp.md](mcp.md) "Agent browsing"):
`snapshot`, `select_option`, `click` and `type_text` by `ref`, `role` and
`name`, visible `text` or `label` (in the selected tab with real input, as
`click` by point; otherwise in the page), and `open_tab` with `agent` (the
session's own tab, closed when the session ends) and `lean` (no images, no
autoplay: `webkit_settings_set_auto_load_images` and
`media_playback_requires_user_gesture` in the tab's own settings). The
scripts run in the isolated world `summit-mcp`; a named world lives only
while something holds it, so its name goes through `HeldWorld`
(`linux/common/WorldScripts`; without it every call got a new world and refs
were gone by the next call). A tab a client acts in, or its agent
tab, is marked (GNOME an orange dot, KDE orange text, the tooltip names the
client). When you select that tab, the toolbar shows **Stop**, which ends
the session; its tooltip names the client. In Preferences ›
Developer you can enable "Ask before new MCP clients act" and forget
previously approved clients. The approval dialog closes after 115 seconds, or
within a second when its client ends the connection (#838, `AskAboutClient` in
`linux/common/Mcp.cpp`; the windows only show it and close it). The request
times out after 120 seconds.

Checked 18 December 2026 in the test container on both shells with the login
fixture: the question came for a new client ("Claude Code"); Allow for 30
Minutes let it act; `snapshot` (462 bytes), `type_text` by label "Email
address", `click` by role checkbox and name "Keep me signed in",
`select_option` "Deutsch" by label, and the next snapshot (484 bytes) showed
all three; the badge and Stop appeared, an `agent` `lean` tab was marked,
Stop closed it and the session's next request got 403. A client that got no
answer within two minutes got 403. Checked again 19 December on both shells:
refs from a snapshot worked in later calls and sessions (`type_text` e4,
`click` e6, `select_option` e7, then a snapshot showing all three); an
unanswered question closed itself before two minutes, the request got 403
and a late click where its buttons had been changed nothing. Always Allow
kept in the profile was checked on air/OS only.

## Recovering a YouTube seek

On a YouTube watch page, if a video has played and then spends five
seconds seeking without a playable frame, Summit offers **Reload at This
Position**. This reopens the same watch URL with the requested start
time in seconds. Press Play if the page waits for a gesture. Playback
and other navigation dismiss the offer. Summit never reloads on its own.
The script runs in an isolated world on www.youtube.com and ignores
previews outside the main player, ads and live streams.

On Fedora 45, we tested two long videos while signed out,
[clip A](https://www.youtube.com/watch?v=FMhzyWRZwxg) and
[clip B](https://www.youtube.com/watch?v=3URtTIdnXIk). After
about four seconds of playback, seeking to 95 seconds left the old
buffered range unchanged in Summit and Firefox 158. Some media requests
returned HTTP 200 with fewer than 200 bytes. The cause is unresolved.
See also the [earlier cross-browser comparison](windows.md#youtube-playback-comparison).
Local VP9 and Opus playback with Media Source advanced after five seeks
in both interfaces, including two where data arrived after the seek.

To check recovery, play either clip and seek beyond its buffer. If the
seek stalls, use the button and check that playback advances from the
requested time. At 135 seconds this worked on the first clip in GNOME
and the second in KDE. To check cancellation, seek back into the buffered
range before using the button. Run the offline checks with
`node tests/YouTubeSeekTests.js`.

## What plays, in the desktop's player

GNOME's message tray and KDE's media player show what a page plays, and their
buttons reach the page (MPRIS). They get the title, the artist, the album and
the picture from the page's media session.

When a track is paused in a hidden tab, the desktop keeps its title. Play
wakes the frozen tab before WebKit dispatches the command to the page or
the player. To check this on both desktops with the x86-64 build and its
media plugins, run
`SUMMIT_LINUX_NETWORK=none tools/linux/run.sh tools/linux/test-mpris.sh`.
Add `--handlers` to exercise the page's own Media Session callbacks or
`--pause-first` to switch tabs after pausing the track. The test
uses a local audio page, sets the freeze delay to a minute, and checks that
playback continues past the temporary wake period.

The picture is Summit's own copy of what the page has loaded. The page's web
process, which can write no files, makes a PNG of at most 512 pixels a side
and sends it to the browser (`linux/common/PlayerPicture.cpp`). The browser
keeps it in `$XDG_RUNTIME_DIR/summit-player-XXXXXX/`, for the user alone, under
a random name, one for a tab. The file goes when the page plays something else
or is left, when its tab closes or its process ends, with Clear Browsing Data
and when Summit quits. What a Summit that crashed left there goes at the next
start; the folder of another Summit that still runs stays.

Pages in private windows, Tor windows and off the record visits tell the
desktop nothing.

## Picture in Picture

As on air/OS: pages have the engine's `requestPictureInPicture` and
`exitPictureInPicture`, the engine's video controls have their button, and
a button shows over the video under the pointer (players such as YouTube
cover theirs; `src/ui/PageScripts.cpp`, in Summit's own world). A page's request
comes as a page notice (`common/PageNotices.cpp`), and only the tab that is
shown gets it; the others' are refused. How the engine finds a video of
Summit's own button or menu: a mark the page cannot see (`kVideoMarks`). The page context
menu's **Picture in Picture** takes the video under the pointer, and the
one in menu › Page Tools (KDE: View) the page's largest. One video at a time.

The engine (`WebPagePictureInPictureSummitWPE.cpp`, as `WebPageHaiku.cpp`)
fits the video's frames into the window and sends them, at most 30 a second,
never for more than half of the page's thread time, and only when something
changed (for a live picture, whose time stands still, the player's count of
frames says so), to the browser
(`webkit_summit_web_view_set_picture_in_picture_handler`), with the time,
duration, paused, volume and muted state. The window (GNOME:
`gnome/PictureInPictureWindow.cpp`, KDE: `kde/PictureInPictureWindow.cpp`,
above other windows in an X11 session, and where the compositor allows it) shows them and, while
the pointer is over it, back and forward 10 seconds, play and pause, the
timeline (none for live streams), mute, Back to Tab and Close; Space plays
and pauses, Escape closes. Resizing the window asks for frames of the new
size; a window out of sight (minimized, or 30 frames given and none painted, as on
another workspace in a Wayland session) asks for none (commands `hidden` and
`shown`). The window closes when the video leaves the page, the page leaves
Picture in Picture, or its tab closes. Test: `kit/ui/steps/pip.txt`
(`www/pip.html`).

## Notices about a page

A bar over the page says when the engine refused a window the page opened
without a click (with **Open Pop-up** when it has a web address: it opens as a
link of that page, by its rules, in its container and without an opener), and
when the page asked for protected video, which Summit cannot play
(`common/PageNotices.cpp`, `webkit_summit_web_view_set_page_notice_handler`,
#789, #796). The engine for Linux has no `requestMediaKeySystemAccess`; pages get one
from `StandInsForPages` that refuses and tells the browser. The bar shows with its tab, until the page goes or the bar is closed.
A frame of another site gets no notice for its windows. There is no "always
allow" for a site yet: the engine's setting is one for all pages.

## Web Push and notifications from service workers

As on air/OS (#148): `PushManager` on service worker registrations and push
events in service workers, in the profile's windows and its containers (not
in private or Tor windows, as in Firefox). The network process keeps each
session's subscriptions (`PushSubscriptions.db` beside its service workers)
and, while there is one, a WebSocket to Mozilla's push service (autopush,
Firefox's, which needs no account; `SUMMIT_PUSH_SERVICE` names another), with
libsoup's WebSocket client, the session's proxy and certificate authorities
and no cookies. Messages are decrypted there (RFC 8291) and fired at the
service worker, which shows its notification through the desktop's
notification service (`org.freedesktop.Notifications`, or the portal in a
sandbox); a click on it fires `notificationclick`, and `clients.openWindow()`
opens the page in a tab of the session's container and raises its window
(`webkit_summit_network_session_set_open_window_handler`). air/OS's push
service (`NetworkProcess/haiku/WebPushServiceHaiku.cpp`) is shared:
`SUMMIT_WEB_PUSH=0` turns it off, `SUMMIT_PUSH_TRACE=1` traces it.

A site may subscribe only while it may show notifications. Service workers
get the saved answers (Site Permissions) and this run's unsaved ones
(`initialize-notification-permissions`); a change reaches the running ones,
and a site whose answer is removed or turned to Block loses its
subscriptions (`webkit_summit_web_context_notification_permission_changed`).
Clearing a site's data or Forget This Site removes them too.

Push messages arrive only while Summit runs, so closing the last window
leaves it running without windows while a site may notify, as on air/OS
(Preferences › General › *Keep running after the last window closes*, on by
default). GNOME says so once in a notification with a Quit button; KDE shows
an icon in the system tray that opens the windows again or quits. Starting
Summit again opens the last session's windows; File › Quit quits.

Tests: `kit/ui/steps/push.txt` (subscribe on Mozilla's service, a message
from `kit/push-send.py`, the notification, its click),
`push-bg.txt`/`push-bg-kde.txt` (a message while no window is open, a click
that opens a window, starting again) and `push-remove.txt` (Site Permissions
removal ends the subscription), with `kit/ui/notifyd` standing in for the
desktop's notification service.

## Share

Share… (GNOME: menu › Print, Save and Share; KDE: File; summit#145) and a page's `navigator.share()` (Web Share, files
too: `webkit_summit_settings_set_web_share`) open air/OS's share menu at the
pointer: Copy Link (the page's address without tracking parameters), Copy
Text, E-mail… (a new message in the desktop's mail application, mailto:)
and Save File to Downloads (never over a file that is there). A menu closed
without a choice fails the page's promise with AbortError. Only the selected
tab of a window shares; Tor windows have no Web Share.
`webkit_summit_web_view_set_share_handler` and `webkit_summit_answer_share`
are the engine's side; `linux/common/Share.cpp` the browser's. Test page:
`uitest/www/share.html` (step files `parity4.txt`, `share.txt`).

## WebDriver

As on air/OS (docs/webdriver.md): the engine's WebDriver,
`/opt/summit/bin/WPEWebDriver --port=4444`, starts Summit from the session's
`wpe:browserOptions` (`{"binary": "/opt/summit/bin/summit-gnome", "args":
["--automation", "--profile", "wpt"]}`; summit-kde works the same). The
address it gives (`WEBKIT_INSPECTOR_SERVER`) must be on this computer
(`SUMMIT_REMOTE_AUTOMATION=1`, a testing switch, allows another). Your own
profile is automated only when Preferences › Developer allows it;
another profile always is. Under automation Summit opens no window of its
own, restores and saves no session and runs no content blocker; the
session's windows and tabs (`create-web-view::window` and `::tab`) are the
driver's, and the pages they open are too. `linux/common/Automation.cpp`;
test `kit/ui/steps/wd.txt` (`wd.py`).

### Site isolation experiment (#455)

On Linux, `SUMMIT_SITE_ISOLATION=1` and `--testing` request WebKit's
unstable `SiteIsolationEnabled` feature when creating the page settings.
They also disable `SiteIsolationSharedProcess` so unrelated frame sites
cannot be assigned to the same process just because both are public.
Leave this off for browsing (see the thresholds below). The default
retains process swaps on top-level site changes. This switch is separate from those swaps and does not
enable remote frames on air/OS or Android.

For a quick comparison, run each configuration in a fresh test container
with an empty home, a dedicated Xvfb display, a 1x Weston X11 window,
Wayland selected for GTK or Qt, ImageMagick, Pillow and xdotool. The test
reads that display and clicks in it. Start WPEWebDriver with these
settings, then run the test from another shell on that display.

```sh
SUMMIT_SITE_ISOLATION=0 SUMMIT_HTTPS_FIRST=0 /opt/summit/bin/WPEWebDriver --port=4444
python3 linux/tests/site-isolation.py /opt/summit/bin/summit-gnome
```

Repeat with `1` and with `summit-kde`. The test uses loopback only.
It checks a translated iframe after scrolling. It waits for a message
from the frame, checks the displayed rectangle and clicks its centre.
A missing rectangle fails the test even if the click is delivered.
For WPT `html/browsers/` also set `SUMMIT_TEST_POPUPS=1` on the driver
in **both** runs. This allows scripted windows for the automated pages
without a gesture. It needs `--automation` and, in an install, `--testing`.

On 16 December 2026, on GNOME and KDE under Weston with software
rendering, the same-site frame passed both ways. The cross-site frame
passed with isolation off. With isolation on the child posted its
message and received the click but none of its green surface appeared.
The fresh containers went from one WPEWebProcess to four, including
idle processes.

To measure the cost as frames are added, run the script with
`--memory same` or `--memory cross` after the executable path. Run each
combination in a fresh container with its own process namespace and
readable `/proc/PID/smaps_rollup`. It loads zero, one, two, four and
eight child frames in one tab. Each cross-site child has a distinct
loopback IP. The parent waits for a message from every child. The script
then takes the median of seven readings of total proportional set size
(PSS) for all WPEWebProcess instances, including idle ones.

| Eight frames | Web processes | GNOME PSS (MiB) | KDE PSS (MiB) |
| --- | ---: | ---: | ---: |
| Same site, default | 1 | 130.1 | 130.6 |
| Same site, isolation | 1 | 131.3 | 131.6 |
| Cross-site, default | 1 | 130.4 | 130.4 |
| Cross-site, isolation | 11 | 797.4 | 827.0 |

A second cross-site run kept the process counts and measured 129–136 MiB
by default and 794–840 MiB with isolation. These figures describe tiny
loopback documents under software rendering.
Shared library use by other processes affects PSS. The result excludes
the browser and network processes.

In the same setup, GNOME ran four shards of WPT `html/browsers/` from
the 24 November snapshot (`056c528ccb5844b`) with Summit's WPE driver.
Each mode ran the same 838 URLs. A full pass requires a successful
harness result and every reported subtest passing.

| Result | Default | Isolation |
| --- | ---: | ---: |
| Full pass | 612 | 537 |
| Harness OK or PASS, including subtest failures | 727 | 645 |
| Timeout | 102 | 184 |
| Harness error | 9 | 7 |
| Unresponsive (WPT CRASH) | 0 | 2 |
| Subtests passed / reported | 2,744 / 3,319 | 2,045 / 2,601 |

Of the 82 URLs that changed from OK to TIMEOUT, 70 were under
`html/browsers/origin/`. A timeout can prevent subtests from reporting.
Of 2,601 subtests common to both runs, 2,042 passed in both.
Targeted reruns on GNOME and KDE reproduced all seven sampled extra
timeouts, including origin-keyed agent clusters and window properties.
`popups-crash.https.html` timed out by default and stopped responding
with isolation on both desktops. `forward-triggers-hashchange.html`
stopped responding once in the full run and completed in all four
reruns. WPT assigned CRASH when the browser did not respond.

We also loaded a subset of WebKit's `LayoutTests/http/tests/site-isolation`
on 127.0.0.1 and localhost at port 8000. Both modes matched the text in
`post-message`, `post-message-in-subframe-load-event` and `frame-index`.
With isolation off all 13 sampled renderings matched their references
in the visible test area. With it on only `basic-transparent-iframe`
and `draw-after-cross-origin-navigation` matched the same reference
pixels. The other cases covered simple, full-size, double, nested,
bordered and transformed frames and navigation. Compare with references
rendered with isolation off, since some references use cross-site
iframes too. These are display checks with Summit, outside WebKitTestRunner.

#### Remote frames on WPE

With the switch on, a cross-site frame is rendered in its own process and
shown in the parent page's layer for the iframe. Since 22 December 2026:

- **Child process.** A page whose main frame is in another process exists
  only for that page's cross-site frames. It paints them on the CPU without
  compositing (`NonCompositedFrameRenderer`), so the process needs no GL
  context. WebGL still makes its own when a frame asks for one. All root
  frames of the page in this process are in one picture, each in its own slot
  (`WebPage::remoteRootFrameSlotsHaiku()`).
  `SUMMIT_REMOTE_FRAME_COMPOSITING=1` composites them on the GPU instead. A
  process with several root frames then shows none of them.
- **UI process** (`RemoteFrameSurfaceRelayHaiku.cpp`). It takes the child
  surface's buffer and frame messages and passes them, once per iframe with
  its slot, to the process of the frame that holds the iframe. It
  acknowledges each frame to the child and passes buffer releases back.
- **Parent process** (`WebPageRemoteFramesHaiku.cpp`). The iframe's layer
  gets a buffer proxy, as video does, and shows its slot of the picture.
  Clipping, transforms, scrolling and opacity come from the parent's layer
  tree. A parent that is itself a cross-site frame paints the picture into
  its own.
- **A frame of the main page's site inside a cross-site frame** is a second
  root frame in the main frame's process. Its layers and scrolling nodes stay
  out of the page's own: there is one renderer and one scrolling tree per
  page. It scrolls on the main thread. After the page's rendering updates it
  is painted into a picture for the iframe's process, at most 30 times a
  second and only sent when it changed.
- **Clicks and keys** need no separate routing: the frame that receives a click
  is the one the user sees.
- **The mouse wheel.** The layer of a cross-site iframe tells the scrolling tree
  that it hosts one (`hostsRemoteFrameHaiku()`), so an event over it goes to the
  main thread instead of scrolling the page. That thread names the iframe to the
  UI process, which sends the frame's process its own copy of the event
  (`WebPageProxy::sendWheelEventToRemoteFrameHaiku()`). An event that process
  declines (nothing to scroll, or scrolled to its end) comes back to the parent,
  which treats the iframe as an element that does not scroll: that is scroll
  chaining, and it works through nested frames. A burst of notches that began on
  the page keeps scrolling the page. The page around the iframe gets no `wheel`
  events for notches over it.
- **Touch.** The page's process finds that a finger is over a cross-site iframe
  and names the iframe and the position in it. The UI process checks that the
  iframe is that process's own and sends the iframe's process its own copy of
  the event it is waiting for (`WebPageProxy::sendTouchEventToRemoteFrameHaiku()`),
  so a page's process can't make up a touch. The iframe's page gets touch and
  pointer events, and its `preventDefault()` and `touch-action` count. It has
  200 ms to answer the start of a touch. After that the gesture scrolls or
  clicks; an iframe that still wanted the touch gets `touchcancel` and
  `pointercancel`. In a tap that the iframe refuses too late, the click still
  comes.
- **Limits of touch.** The 200 ms begin when the page's own process has answered:
  while that process is busy, the touch waits for it. With one finger in
  the iframe and one beside it, each page gets only its own finger. A page
  without touch listeners is asked each time: the UI process keeps no list of
  iframes that have none.
- **A pan that begins while the page is busy** stays with the iframe under it.
  The scrolling thread does not wait longer than 50 ms for the main thread and
  used to scroll the page around the iframe instead.
- **The pointer leaving a frame** ends its hover and sends `mouseleave`, also to
  the frames around it that the pointer left with it.
- **Drag and drop** between frames of different processes follows the rules for a
  drag between origins: the page the drag ends on gets no events and no data
  unless the drag began in its own process.
- **Going back** in a frame passes the original requester on to the frame's new
  process, as other loads do. Without it, the network process refuses a page on
  this computer or the local network.
- **A frame's size** goes to the UI process before the frame's page is loaded in
  another process. Without it that page was first laid out in the size of the
  whole tab, and its scripts read that size.
- **Steps in the history** (`history.go()`) that a page or frame asks for in
  quick succession are counted in the UI process, from where the steps before
  them lead. Before, a frame that stepped back and forth every few milliseconds
  could move the page itself.
- **A page that another page's process sees** (a pop-up, for the page that
  opened it) is not kept in the back/forward cache: the other process would keep
  the old child frames in `length`.
- **Accessibility (AT-SPI).** The parent's `AXRemoteFrame` gives the child
  page's root as its one child, and that root names it as its `Parent`. Both
  references go through the UI process, since the sandbox's D-Bus proxy lets a
  web process call only the AT-SPI registry. A page has one AT-SPI root, so
  several cross-site frames of one process share it.
- **One spare process.** Upstream keeps two prewarmed processes once site
  isolation has been used, Summit one.

With the switch off a page has one root frame and none of this runs.

`site-isolation.py` checks a same-site frame, a cross-site frame, two frames of
one other site, a frame of the page's own site and one of a third site inside a
cross-site frame, and going to another site and back. Set `SITE_SCREEN_DIR` to
keep the screen each check read, and look at the pictures: a frame can take
clicks without being drawn. `--memory busy` loads a long article with eight
cross-site embeds that each run a script and a canvas.

Measured on 23 December 2026 in containers with Xvfb, Weston and software
rendering, except the eight small frames (22 December). "Before" is the release build of 21 December on the same machine
(remote frames composited, one frame a process), except its WPT count, which
is from 19 December:

| | Isolation off | Isolation on, before | Isolation on |
| --- | ---: | ---: | ---: |
| `site-isolation.py`, GNOME and KDE | all pass | fails at two frames (GNOME) | all pass |
| Layout renderings that match isolation off | 13 of 13 | 4 of 13 | 12 of 13 |
| WPT `html/browsers` full passes (838 URLs) | 613 | 534 | 622 |
| Eight cross-site frames, PSS | 202 MiB | 850 MiB | 352-361 MiB |
| PSS per added frame | - | 83 MiB | 24-25 MiB |
| Busy page, frames on public addresses, PSS (GNOME) | 264-338 MiB | - | 293-373 MiB |
| Busy page, frames on public addresses, PSS (KDE) | 284-350 MiB | - | 303-372 MiB |
| Busy page, eight loopback sites, PSS (GNOME) | 268-342 MiB | 1274 MiB | 461-568 MiB |
| Busy page, eight loopback sites, PSS (KDE) | 269-354 MiB | - | 465-525 MiB |

The rendering that differs is `iframe-transform-2d-rotate`, and only by pixels
on the rotated frame's edges: the compositor clips a rotated frame without
antialiasing.

The December 23 public-address measurements above used one shared process
for unrelated frame sites. Numeric loopback sites already got separate
processes, so testing only with IP addresses missed the sharing.

To check the current experiment, map `frame0.test` through `frame7.test`
to 127.0.0.1 in the test container. Set `SUMMIT_SITE_ISOLATION` to the
same value on the driver and on the test process. Run
`python3 linux/tests/site-isolation.py --memory sites /opt/summit/bin/summit-gnome`
and repeat for KDE. Each frame must send its ready message. With the
switch on, the test also requires enough web processes for the main page
and all eight frame sites.

On December 29, in fresh x86_64 Xvfb containers with software rendering,
the old switch gave three web processes on GNOME, including the spare.
Both desktops now gave ten with isolation and two without. A single
run per setting measured 443.9 vs 262.1 MiB PSS on GNOME and 456.1 vs
270.2 MiB on KDE. Both ratios are about 1.69, above the 1.5 target (#1344).

For the paired run (#1344), build both front ends against their matching
x86_64 SDK, then run this on the Docker host with that
`SUMMIT_LINUX_ROOT`. Use `SUMMIT_LINUX_IMAGE` to select the SDK build
image (here `summit-linux-build:5`).

```sh
python3 linux/tests/site-memory.py --pairs 3 >sites.csv
```

The runner starts one fresh network-disabled Xvfb container at a time,
alternating which setting runs first. Parallel browsers share file-backed
pages and split their PSS, even across containers. Keep other Summit
instances using this SDK out of the measurement. Each entry below is
the median of seven sums of WPEWebProcess PSS after all eight widgets
reported ready and the page settled for 12 seconds.

| 29 December, 791031630, software rendering | Pair 1 off/on (MiB) | Pair 2 off/on | Pair 3 off/on | Medians off/on | On ÷ off |
| --- | ---: | ---: | ---: | ---: | ---: |
| GNOME | 320.6 / 462.9 | 288.4 / 461.2 | 333.3 / 466.6 | 320.6 / 462.9 | 1.444× |
| KDE | 327.9 / 467.8 | 340.6 / 456.3 | 328.4 / 469.2 | 328.4 / 467.8 | 1.424× |

All pairs had two processes off and ten on (parent, eight sites, one
spare). The runner rejects sharing or a spare per frame by checking these
counts, allowing the single spare to be absent. It compares the two
medians per desktop against 1.5×. The median of the individual ratios
also passes on each desktop, though GNOME pair 2 reached 1.60×. A separate
three-pair series gave 322.0 / 462.1 and 328.7 / 479.9 MiB respectively.
The paired measurements meet the target with the existing process policy.
There was no allocator or engine change between these series.

In the earlier comparison with isolation off, both the 21 December
release and the build under test had 613 full passes and 102 timeouts.

Going to another site and back passes too, and frames keep drawing an
animated canvas. The accessibility walk finds the button of a cross-site frame
from the parent's root and the parent from the button on both desktops.

Most of the old WPT gap was one crash. A main frame that went to another site
crashed its new web process, since the GLib page client read the frame's local
frame while the load was still in the provisional one. Every later command of
the session then timed out.

Thresholds for turning the switch on by default on Linux:

- WPT `html/browsers` should match or exceed the default pass count
  with no new timeouts or crashes. The December 25 comparison passed
  625 vs 616 with no crashes. After 8940d120, the former
  `forward-triggers-hashchange.html` hang passed 180 of 180 runs.
  With separate frame processes the 29 December comparison passed
  653 vs 649 with equal timeout totals and no crashes (#1345).
- `LayoutTests/http/tests/site-isolation` renderings matching isolation off:
  12 of the 13 sampled, the other but for its edges.
- At most about 40 MiB PSS per added frame process: met (25 to 32).
- No idle spares counted per frame: met (one spare, whatever the number of frames).
- Busy-site tab memory at most 1.5 times the default. The paired eight-site
  medians meet the target on both desktops (#1344).

The switch stays off by default. See the scaled desktop checks below
for the remaining rotated-edge difference and the failure with optional
child GPU compositing (#1345).
Video in a cross-site frame, downloads, file inputs, pop-ups, context menus,
find, copy and paste, and keyboard scrolling work as with isolation off on both
desktops. So do permission prompts on GNOME and denying a location
request on KDE.

The GNOME front end now embeds the page's AT-SPI tree in the window's (see
[Accessibility](#accessibility)). KDE does not.

Track the [WebKit frame architecture](https://github.com/WebKit/Documentation/blob/main/docs/Deep%20Dive/SiteIsolation.md),
[WPE process swaps](https://bugs.webkit.org/show_bug.cgi?id=320671),
[GTK DMA-BUF rendering](https://bugs.webkit.org/show_bug.cgi?id=252988)
and [frame screenshots](https://bugs.webkit.org/show_bug.cgi?id=329701).
Before enabling this on air/OS, the compositor needs to place and clip
each process's surface. Input, accessibility and operations on the
whole frame tree need to work across processes. Measure memory with
the tab-memory tests on air/OS before deciding on a default.

#### Scaled desktop and browser rerun (#1345)

On 29 December 2026 we used 791031630 (engine patch 176884455fdcf7af,
SDK e9465857), GNOME and KDE on x86_64, NVIDIA Tesla P4 driver 580.196.07.
Sway used the GLES2 renderer and a 2560×1600 headless output at scale 2
(1280×800 logical). Wayland traces showed linux-dmabuf buffer creation on
both desktops in both modes. This exercises a physical render node with
a virtual screen and injected input. Normally the child still paints
its slots on the CPU.

Use an empty profile and one Sway output with a pointer on seat0. Set
`SUMMIT_HTTPS_FIRST=0` and `SUMMIT_SITE_ISOLATION=0` for both WPEWebDriver
and the fixture. Restart with a fresh profile and the switch set to 1,
and keep separate screen directories for each combination.

```sh
shots=$(mktemp -d)
SITE_SCREEN_DIR="$shots" python3 linux/tests/site-isolation.py --sway --scale 2 \
    --touch --navigate /opt/summit/bin/summit-gnome
```

Repeat with `summit-kde`. The fixture needs Pillow, grim and swaymsg on
Sway. The X11 version uses ImageMagick and xdotool. For each desktop,
off and on, all eight pages painted and delivered the native click,
wheel and WebDriver touch to the intended frame. The two child navigations
per run changed green to blue on the third site and Back restored green.
The main page also changed sites and returned.

We compared the physical screenshot area x = [0, 1500), y = [240, 1050)
including the frame bounds. Eleven of twelve views per desktop were
identical, including both navigation pairs. On the 30° rotation exactly
946 pixels differed on each desktop. All were within 0.7 physical pixel
of an edge. The inset and outset colour checks passed. This smaller
fixture complements the earlier 13 layout references.

In a separate control, `SUMMIT_REMOTE_FRAME_COMPOSITING=1` with isolation
on failed the two-same-site-children paint check twice on each desktop.
The parent background showed through both frame centres. Both frames
still accepted clicks. Touch missed the two final pages once
on GNOME and passed on repeat. Keep that override unset.

**Arm64.** We also ran the 791031630 arm64 Debian packages
(0.1.0.git20261229.0114) under QEMU user emulation 10.0.13 with Debian 13
libraries. The browser, driver and WPE subprocesses were arm64. Xvfb
and the input tools ran on the x86_64 host at 1280×900, scale 1, software
rendering. Run with `--touch --navigate` without `--sway`. We extended
the driver request timeout to 160 seconds, script polling to 45 seconds
and screenshot polling to 30 seconds for emulation. Both settings on
both desktops passed all eight pages and both child round trips. The
only pixel differences in the frame area (x = [0, 760), y = [130, 560))
were 460 rotated-edge pixels on each desktop, within 0.65 pixel of an
edge. This covers arm64 code and the P4 run covers real GPU buffers.
A physical arm64 GPU and a touchscreen remain untested.

**Video and permissions on the P4.** A loopback parent embedded a muted
looping WebM on localhost with
`allow="autoplay; geolocation"`. Across two native screen captures the
frame counter advanced 277→313 off and 279→319 on for GNOME, 277→313
and 278→318 for KDE. On KDE we clicked the child, chose **Don't Allow**
on the location prompt and received error code 1 in the child in both
modes. The video kept playing.

**WPT.** GNOME, six shards per setting, `html/browsers` snapshot
056c528ccb5844b, 838 matching URLs. A full pass requires a passing
harness and every subtest passing. These are the original results.

| Per-site processes | Full passes | Harness timeouts | Harness errors | Crashes |
| --- | ---: | ---: | ---: | ---: |
| Off | 649 | 53 | 11 | 0 |
| On | 653 | 53 | 8 | 0 |

- `srcdoc-history-entries.html` changed from ERROR to TIMEOUT. Three
  repeats timed out in each mode. The other 52 timeouts with isolation
  on were also timeouts with it off in the full run.
- Three subtests in `cross-origin-objects.html` failed on every isolated
  repeat (99/102 vs 102/102, three runs each). All three named the
  runner's injected `window.__wptrunner_testdriver_callback`. As a control
  we made only that property non-enumerable in the runner's
  `message-queue.js`. Both settings passed 102/102 on all three repeats
  with the unmodified test page. This identifies a harness interaction.
- The remaining three PASS → FAIL subtests were in
  `open-features-non-integer-height.html`. Four repeats passed 1 of 14
  each time off and 2, 1, 3 and 1 on. Neither this comparison nor the
  harness timeout changes established a repeatable new browser hang or
  crash.

### Frame sites outside Linux (#1346)

On 29 December 2026 we ran [the three-site control](../tests/frame-sites.html)
with the ordinary port settings. Serve the same file at the same path and
port on all three HTTP hosts. Open it on the parent with
`?sites=alpha.test,bravo.test` (substitute the child hostnames below).
A starts green and B blue. Click A twice, then B twice. Each should turn
red on its own hash navigation, then restore its colour on `history.back()`.
Only that panel should change. The parent checks the message source, origin
and panel before showing each step in the title.

To identify the active renderer on a build with several web processes, add
`&pulse` and sample CPU time per PID before and after separate clicks on the
parent background, A and B. Each click runs 1.5 seconds of script in the
target document. Omit this option for normal input tests.

| Port and test build | Parent → children | Observed process activity |
| --- | --- | --- |
| air/OS x86_64 hrev60207+5054, Summit and WebKit 20261223.1440, QEMU | parent.test → alpha.test, bravo.test | One page WebProcess team (579) and one explicitly prewarmed team (679). |
| Windows 11 guest, Summit 0.1.838.1 | 127.0.0.1 → localhost, 127.0.0.2 | The same WebKitWebProcess gained 1.50, 1.50 and 1.52 CPU seconds. Four others stayed idle. |
| Android API 36 x86_64 emulator, ordinary launcher, WPE artifact from 1e1b4cda5 | 127.0.0.1 → localhost, 10.0.2.2 | One WPEWebProcess rose from 249 to 386, 540 and 671 CPU ticks. Each of three others gained at most five. |

All three painted both panels, delivered the clicks or taps independently
and restored each child on Back. None separated the three active documents.
For air/OS, point the three guest names at the host server. For Windows,
serve on the guest loopback addresses. For Android, use
`adb reverse tcp:18349 tcp:18349` and a host server reachable via both the
reverse mapping and the emulator gateway. Use the loopback parent shown
above. With the gateway as parent the children did not load in this setup.

- [air/OS #1347](https://github.com/airos-works/summit/issues/1347).
  The coordinated compositor presents a page scene. Cross-team child
  surface registration, clipping, lifetime and input forwarding still need
  a Haiku implementation.
- [Windows #1348](https://github.com/airos-works/summit/issues/1348).
  The drawing area supports compositing. Child layer hosting and routing
  transformed input to a different web process are missing from this port.
- [Android #1349](https://github.com/airos-works/summit/issues/1349).
  WPE builds the surface relay and remote-frame code in
  `RemoteFrameSurfaceRelayHaiku.cpp` and `WebPageRemoteFramesHaiku.cpp`,
  including remote input support. The Android view lacks the Linux test
  configuration. Verify per-site service assignment, native buffer import
  and touch delivery together. Service UID isolation (#708) answers a
  different question.

## Web Inspector

As air/OS's developer tools, in a window of their own (15 December 2026):
Web Inspector in the window menu (KDE: Tools), Ctrl+Shift+I or F12
open WebKit's Web Inspector for the selected tab, and the page's Inspect
Element opens it on the element. WPE has no inspector window of its own:
the engine makes the inspector's view on Summit's display
(`UIProcess/Inspector/wpe/WebInspectorUIProxyWPE.cpp`) and tells Summit
through `webkit_summit_inspector_set_window_handler`
(`UIProcess/API/wpe/SummitInspectorSessionWPE.cpp`, Linux only) to put it in
a window (event 0), bring it to the front (2) or close it (1);
`webkit_summit_web_view_show_inspector` opens it. The window takes the
inspector's title ("Web Inspector — localhost — card.html", the toplevel's
`set_title`); closing it closes the inspector, and closing the inspected tab
closes the window. The page widgets show a view without a web view
(`summit_web_view_widget_new_for_view`, `WebViewWidget(WPEView*)`). The
inspector's pages run in a web process of its own. `SUMMIT_INSPECTOR=1` still
serves the inspector over HTTP on a local port, for another browser.

Inspect Element and the spelling items of the page's menu work since the same
day: the engine empties its context menu once the signal is handled, so
Summit keeps the items it shows (KDE read freed items before). Tests
`kit/ui/steps/inspector.txt` and `inspector-kde.txt`: F12, the Console
(`document.title + ':' + location.pathname` gave "Card test:/card.html"), the
window's close button, F12 again, the inspected tab closed, Inspect Element on
the card number field (the inspector opened on `input#number`). The harness's
wtype sends Shift+i as a lower-case i with Shift, which GTK does not match to
Ctrl+Shift+I, so the tests use F12.

## Responsive Design Mode

As on air/OS (#155, developer-tools.md): menu › More Tools › Responsive Design
Mode on GNOME, Tools › Responsive Design Mode on KDE, Ctrl+Shift+M or
Shift+Alt+M, shows the selected tab's page at a device's size (iPhone 15,
iPad, Pixel 8, Desktop or a typed size, Rotate) centred over grey, with the
device's browser's user agent or another (a changed agent loads the page
again). The window keeps its size: a page bigger than the room there gets
the room (its viewport too). The mode is the tab's own, and a tab put in
it starts with the window's last choices. The web view widgets lay the
page out at that size (`summit_web_view_widget_set_page_size`,
`WebViewWidget::setPageSize`) and take presses on the grey; a page with
another agent has WebKitSettings of its own (`Browser::pageSettings`).
devicePixelRatio stays the display's, as on air/OS. Test:
`kit/ui/steps/responsive.txt` (`responsive-kde.txt`) on `www/responsive.html`.

## After a crash

When Summit itself crashes, a copy of the crashed process writes a note to
`~/.local/share/summit/crashes` (`linux/common/StartGuard.cpp`): the signal,
the code addresses of the crashed thread and the list of files in memory. The
system's own core dump is written as before. The next start turns the note
into a report (`src/core/CrashReport`), removes it, and says in a bar that
Summit ended unexpectedly. "See Report…" shows the whole report; "Open the
Form…" there opens GitHub's form for a new issue with it filled in: GitHub gets
the report with that address, and it is public once the person submits the
form. Nothing is sent before that button. The report has the versions, the
signal and each code address as a program file's name and distance; no
memory, addresses or titles of pages, and no folders of the computer. It is
asked about once, never in a private window, and "Ask to send a report after a
crash" in Preferences › General switches it off. A page that crashes has its
own page in the tab and leaves no note yet.

## Downloads

Downloads go to the desktop's Downloads folder (`XDG_DOWNLOAD_DIR`) or the
one chosen in Preferences › General, "Folder for downloads". Preferences take
only a folder a file can be written to. When a chosen folder is gone later or
cannot be written to, a notice says so and the file goes to the usual one
(`src/core/DownloadPlace`). "Ask where to save each file" opens the save
dialog for each download; the choice of folder and this switch stay on the
device, sync leaves them out.

Copy Image in a picture's menu puts the picture itself on the clipboard, as
PNG and as the page's markup, without loading it again.

The downloads button in the toolbar (shown once there is a download; Ctrl+Shift+Y)
opens a list of them with their progress, as Firefox's panel words it
(`src/core/DownloadText`): cancel one, try a failed one again, open a finished
file or show it in the file manager. A finished row can be dragged to the
desktop, another program, a page that takes files or the tab strip (#1040):
the file is copied, never moved, and the list closes to show what is under it.
A row whose file is gone, or that is not finished, doesn't drag. It is the one
drag out of Summit that may name a file here, as the person chose it
(`dragsDownload` in each shell; see "Drag and drop in pages"). On KDE a
finished file opens with the desktop's single or double click, Return or the
row's Open button; the arrow keys go through the rows. The list is kept in
`~/.local/share/summit/downloads.json` in air/OS's format, without private
windows' downloads. The engine cannot continue a download of an earlier run,
so one that Summit's quitting cut off comes back as failed, to be tried again.
One that breaks off by itself is failed too, with the amount that arrived and
Try Again (#777), and leaves no file: while it runs the file's name belongs to
an empty file beside the piece (`NAME.wkdownload`), and both go when it fails,
when Summit quits or crashes, or at the next start if the whole computer went
down. An answer without a length and without chunks cannot be told from a
complete one. Over HTTP/2 this needs Summit's libsoup
(`tools/android/cerbero-recipes/libsoup/0008-http2-broken-body-error.patch`):
without it a broken answer never ended, for pages and `fetch()` as well.

Save Image As… and its likes ask for the place first and load the file then. A
picture that is part of its page (a `data:` or `blob:` address) has no name of
its own, so the download begins first and the question comes with a name from
the picture's type (`Browser::askWhereToSave`, #963); it is in the list once a
place is chosen. A page may give the data of a `blob:` picture back while it
still shows the picture: then a notice says that it cannot be saved.

Show in Folder (#840, `linux/common/ShowInFolder.cpp`) asks the file manager
(`org.freedesktop.FileManager1`) to select the file, then the desktop portal
(`OpenURI.OpenDirectory`), then opens the folder with the desktop's program for
folders. Each gets three seconds, and the window says when nothing opened.
Programs that Summit starts get an environment without what `AppRun` sets for
the AppImage (`LaunchContext()`, `linux/common/OtherPrograms.h`).
Extensions' `downloads.show()` goes the same way.

A private or Tor window's download is in a hidden folder until it is complete
(`.summit-private-…` in the Downloads folder, `linux/common/PrivateDownload`,
#788), under a name that says nothing about it, and then moves to its own name,
without the address WebKit puts on every finished file (#787). The folder is
locked while its Summit runs. What a power cut leaves is known by the folder's
name and removed at the next start; nothing is written down about it. A file
saved to another disk is held beside its destination, where the next start does
not look.

The downloads of private windows leave the list when the last private window
closes, those of Tor windows with the last Tor window; the files stay. One
that still runs goes on in the session it began in and leaves when it ends
(`Downloads::windowsClosed`).

As on air/OS (#436): a page's second download without a click or key press in
between (a typed address counts as one) waits for "SITE wants to download
multiple files" (Allow: this one and the site's next ones until Summit quits);
opening a program, script, package or web page from the list asks first and
names the site it came from; a finished file of a normal window gets the
`user.xdg.origin.url` and `user.xdg.referrer.url` attributes that file
managers show (Preferences' `recordDownloadOrigin`); file names lose bidi
controls, leading dots and trailing dots and spaces.

## Extensions

Chrome and Firefox extensions work as on air/OS and Android: the same engine
implementation, the same catalog of installed extensions
(`~/.local/share/summit/extensions`) and the same answers to what extensions
ask of the browser (`linux/common/Extensions.cpp`, a port of the Android
app's). An extension is added from its page on the Chrome Web Store or Firefox
Add-ons (the Add to Summit card), or from a `.crx`, `.xpi` or `.zip` file
(Extensions in the main menu, or Tools › Extensions on KDE), after the person
approves what it asks for. Its toolbar button sits left of the bookmark star,
and its popup opens under it. Escape closes the popup when its page does not
use the key (a script in a world of Summit's own tells, `Extensions::showPopup`),
and the keys go back to where they went before. Notifications from extensions go through the
desktop's notification service, and `chrome.idle` follows the desktop's screen
lock; a notification the person dismisses fires `onClosed` with `byUser`.
Private windows use a session of their own: the extensions switched to "Run in
private windows" in the list see their tabs (as incognito) and may open private
windows; the others do not. `SUMMIT_EXTENSIONS_DEBUG=1` with
`SUMMIT_LOG_NAMES=1` logs the engine's messages.

- Safety (#443, #447), as on air/OS: a package neither the Chrome Web Store
  (its publisher proof) nor Mozilla signed installs only with Preferences ›
  General › Developer › "Extension developer mode" on. The list of malicious
  extensions (`core/ExtensionBlocklist`) is fetched once a day into
  `~/.local/share/summit/extensions/blocklist.txt`; a listed extension is not
  installed, and an installed one is turned off with a desktop notification
  and the reason in the extension list. Turned on again there, it stays on
  (as on air/OS).
- On and off: each extension in the list has a switch (GNOME, beside Remove;
  KDE: "Turned on" for the chosen one). Off unloads it and keeps it installed
  with its data, "Turned off" in the list, across restarts; on loads it again.
  Checked in the test container: off saved `"enabled": false` and ended its
  background process, on brought both back, and the keyboard focus stays on
  the switch while the list is rebuilt.
- Site access (#446), as air/OS's Extensions window: each running extension
  in the list has *Site access* (GNOME: a row that opens; KDE: under the list,
  for the chosen one): it can read and change sites when you click it, on the
  sites listed (added by name, always or for one day, each removable), or on
  all sites it asks for, through the engine's `setHostAccess` request
  (`BWebKitContext::SetExtensionHostAccess`) and `core`'s
  `ExtensionSiteAccessMode`/`ExtensionSiteGrantPatterns`. Clicking its button
  on a withheld site lets it in for that tab. `userScripts` has its own switch,
  off at install. Tests: `SUMMIT_TEST_SITE_ACCESS` (with `SUMMIT_TEST_INSTALL`)
  applies `click`, `all`, a site (`SUMMIT_TEST_SITE_ACCESS_DAY=1`: for a day)
  or `setHostAccess` JSON after the test install.
- Status: what adding, removing or updating an extension came to shows in the
  Extensions dialog while it is open (GNOME: a banner, KDE: a line above the
  list), else in the active window.
- Native messaging: a host's manifest is looked for in
  `~/.config/summit/NativeMessagingHosts` and `/etc/summit/native-messaging-hosts`
  (either format), then where Chrome and Chromium look for a Chrome package
  (`~/.config/google-chrome/NativeMessagingHosts`,
  `~/.config/chromium/NativeMessagingHosts`, `/etc/opt/chrome/...`,
  `/etc/chromium/...`; `allowed_origins`) and where Firefox looks for a Firefox
  one (`~/.mozilla/native-messaging-hosts`, `/usr/lib/mozilla/...`,
  `/usr/lib64/mozilla/...`; `allowed_extensions`). The first manifest found
  for a name decides; the host gets the origin (Chrome) or the manifest path
  and add-on ID (Firefox) as arguments.
- Answered by the browser: tabs (moving between windows of the same kind,
  pinning; pinned tabs are kept across restarts), sessions (the last 25 tabs
  and windows closed), browsingData (WebKit's website data, with `since` and
  host filters; history; the downloads list; no passwords or form data),
  downloads (pages' downloads appear in `chrome.downloads` and can be
  cancelled; `getFileIcon` uses the icon theme; `setUiOptions` keeps the
  downloads panel from opening), proxy.settings (fixed servers and SOCKS
  through libsoup; not PAC scripts) and management (from the extension list;
  uninstalling another extension asks first).
- Updates (#481), as air/OS's `ExtensionUpdater`: extensions from the Chrome
  Web Store and Firefox Add-ons (`source` in the catalog; for one added from a
  file, worked out from its package at install or on first start) look for a newer
  version after a random 2 to 60 minutes if due, then daily. Summit sends
  the extension ID and compares versions locally (`core/ExtensionUpdateCheck`
  on a thread). An extension can call `runtime.requestUpdateCheck` once a minute.
  The download is checked as a store installation is, must be newer, and is
  loaded in place of the running version (purpose `extensionUpdate`, which
  keeps its storage and grants). A version asking for more access waits: a
  desktop notification says so, and the extension list offers *Update*, which
  approves that package. Only the extension being updated gets
  `runtime.onUpdateAvailable({version})`, after verification and any approval.
  It has three seconds to save state. Turning it off or removing it cancels
  the switch. The Extensions dialog's *Check for Updates* looks now.
  Each store extension has *Update automatically* (as air/OS's
  Extensions window; `auto_update` in the catalog): off, only *Check for
  Updates* updates it. For a file with no known store the switch is disabled.
- Extensions can open a readable article with `tabs.toggleReaderMode`.
  GNOME and KDE use the same article extraction and sanitization as air/OS.
  Toggling again returns to the original page.
- Keyboard shortcuts of `commands` (`_execute_action` included) work in
  every window, read from the engine's `commands` list after each change:
  `core/ExtensionShortcut` matches the keys, Ctrl on Linux standing for
  Command, and Alt for Control. A key Summit itself uses is not given to an
  extension, nor one the user chose for a command of Summit. The keys of a
  command that only Tor windows have are free for extensions, which do not run
  there: Bitwarden opens with Ctrl+Shift+U. Ctrl+Shift+L is free too, for
  filling a login (#1045): Copy Clean Link has Ctrl+Shift+Alt+L.
- *Preferences › Shortcuts › Extension Shortcuts* (#952) lists the running
  extensions' commands with their keys, and gives a command other keys, none,
  or its own again (`common/ExtensionKeys.cpp`, `gnome|kde/ExtensionKeys.cpp`;
  the texts and checks are air/OS's, `core/ExtensionShortcut`). The engine
  keeps the keys with the extension (`setCommandShortcut`; with an engine
  that does not know it the page only lists the keys), and the extension
  hears of a change (`commands.onChanged`). `commands.openShortcutSettings`
  opens this page.
- Extension sidebars (Firefox's `sidebar_action`, Chrome's `side_panel`),
  as on air/OS: *View › Extension Sidebar* (GNOME) or *View › Sidebar* (KDE)
  lists them, and the panel opens left of the pages with its title and a
  close button. `sidebarAction` (`open`, `close`, `toggle`, `isOpen`,
  `setPanel`, `getPanel`, `setTitle`, `getTitle`) and `sidePanel`
  (`open`, `getLayout`, `onOpened`, `onClosed`) work. Each window has one
  sidebar; private and Tor windows, pop-ups and web apps have none. Links
  that open new windows open tabs, and `window.close()` closes the
  sidebar. `open_at_install` opens it in the front window, and the
  session keeps each window's sidebar for the next start. The UI kit's
  `sb.txt`, `sb-kde.txt`, `sb-install.txt` and `sb-restore.txt` check them.
- A restored session's extension pages are made again once their extension
  has loaded, as air/OS makes them then (they showed "The page is not
  configured for this extension" before).
- `contextualIdentities` and containers' `cookieStoreId` work (see
  Containers above).
- Refused with an error: devtools panels.

## Sandbox

Web content runs in bubblewrap sandboxes (`bubblewrap`, `xdg-dbus-proxy`,
dependencies of the packages). Ubuntu 23.10 and later let only programs with
an AppArmor profile make the user namespaces that needs: the `.deb` installs
`/etc/apparmor.d/summit` and loads it. With NVIDIA's driver the sandbox also
gets `/dev/nvidia-uvm`, for CUDA (video decoding).

A start asks bubblewrap for a small sandbox first, in the background
(`linux/common/SandboxCheck.cpp`, #988). When it cannot make one, as on a system
that forbids user namespaces, a message says so before any window opens: what
bubblewrap wrote, what can be done (`SandboxAdvice.h`), **Copy Details**, **Try
Again** and **Quit**. Summit never goes on without the sandbox. Under WebDriver
the text goes to the terminal only, and Summit ends.

### WebGL in the GPU process (#475)

On GBM displays with EGL image and DMA-BUF import support, WebKit sends
WebGL commands to `WPEGPUProcess` over its shared command stream. The
compositor imports the finished buffers. Canvas capture reads the selected
surface into a local GStreamer frame with straight alpha. Hardened mode
still disables WebGL. Other displays retain the existing local path.
Use `SUMMIT_PREF_OFF=UseGPUProcessForWebGL` to compare the two paths.
On installed builds this override and `WEBKIT_WEBGL_DISABLE_GBM` require
`--testing`. Other entries in `SUMMIT_PREF_OFF` keep their usual effect.

For each WebGL canvas that exports draw fences, the web process keeps
a duplicate of the last fence (#783). After submitting the next frame,
it waits up to 100 ms for that older fence. Normally this allows two
frames in flight. The timeout lets a stalled driver fall behind that
target. The shared GPU queue stays available to other pages, and the
compositor still receives the original fence. This does not limit work
inside a single frame or offscreen draws that never reach presentation.

To exercise the limit, serve [webgl-queue.html](../tools/bench/pages/webgl-queue.html)
from two different sites. Open the first URL with `?busy` and the other
without it within five seconds. Tile the windows so both animate.
Compare peak outstanding syncs, frame intervals and frame counts. Discard
runs where either context was lost or a window was hidden.

When the network process cannot start, as with a bubblewrap that is broken or
may not make namespaces, every window says so after the third failure in a row
(#848), with **Try Again** and **Copy Details**: what the process or bubblewrap
wrote last. The engine then waits between its tries, from one second up to
thirty, and the bar goes once the process is up for two seconds
(`linux/common/NetworkStart.cpp`).

The GPU helper follows the process pool’s sandbox setting. With bubblewrap
it gets graphics nodes, the restricted system files and the web process
seccomp rules, with its own network and IPC namespaces. It has no session
bus, user profile, audio endpoints, camera, framebuffer or CUDA unified
memory device. Web processes still use the GPU for compositing, painting
and video. Moving WebGL alone cannot remove their device access
([GPU process](gpu-process.md) has the plan).

On a Tesla P4 with the NVIDIA driver under headless Weston, both GNOME
and KDE passed eight runs each of the 38 checks in
[`webgl-stream-capture.html`](../tests/fixtures/webgl-stream-capture.html)
with GPU rendering and another eight each with GBM disabled for WebGL.
WebGL 2 in a worker also returned the expected green pixel.

For crash recovery, serve
[`webgl-recovery.html`](../tests/fixtures/webgl-recovery.html) on localhost
in an isolated test session. Check for alternating red and yellow in
`page_frame` and a growing `recovery.checks` count without errors. End the
test browser’s GPU helper. The web PID should stay the same and a new GPU
PID should appear. Check for `lost` followed by `restored` in
`recovery.events` and resumed drawing. Linux checks the IPC connection
during long waits because a shared futex can survive a process exit.
WebKit allows two relaunches in 30 seconds. On the third failure in that
window, it terminates the web processes to stop a crash loop.
Each page then says that it stopped working and can be reloaded (before, its
tab turned into an empty New Tab without a word). To test it, end the
GPU helper three times within 30 seconds while a page draws with WebGL.

When a tab's web process ends before its first page has loaded, the engine
forgets the address. The tab keeps it, and Reload loads it (#748). To check,
open a link from another program and end the new `WPEWebProcess` at once.

### Web process access

What a web process gets (#486, `BubblewrapLauncher.cpp`). This applies to
every web process. Extension background pages, the Web Inspector's pages and
remote workers have their own WebKit process pools, which are sandboxed as
well (before 18 December 2026 an extension's background page could run
outside it):

- **System files**: only those it reads, found by tracing web processes on
  pages with video, WebGL, Web Audio and fonts: from `/etc` the dynamic
  linker's files, fonts, the time zone, the graphics, video and sound
  drivers' settings (libglvnd, EGL, Vulkan, Mesa, NVIDIA, VA-API, Pulse, ALSA,
  PipeWire) and the TLS settings; an `/etc/passwd` and `/etc/group` with only
  the user (no real name); no `machine-id`, host name or network settings.
  From `/sys` the processor and memory topology and the folders of the
  graphics devices (and video codecs), not the other devices (USB devices and
  their serial numbers, network interfaces, disks). The network process and
  the D-Bus proxy keep all of `/etc` and `/sys`.
- **Devices**: the GPU nodes, `/dev/udmabuf`, and of V4L2 only the codecs
  (memory-to-memory nodes, and the media controller nodes of the same
  devices, for stateless decoders). Cameras and capture cards are not in any
  web process: the camera reaches pages through the desktop's camera portal
  (PipeWire) and the screen through the screencast portal, as before.
- **Audio** goes through `summit-audio` in `libexec/wpe-webkit-2.0`.
  The browser starts one helper on the first audio request from each web
  process. The helper runs with the desktop user's rights and opens the
  audio devices. The sandbox leaves out the Pulse and sndio sockets, the
  Pulse cookie and the sound card. Its GStreamer plug-in gets a private
  socket for device numbers and stream requests. Each stream carries
  bounded packets of PCM at 48 kHz (stereo float output, mono 16-bit
  input). This limits channel count and adds some buffering.
  Only the UI has the separate connection that enables microphone input.
  A grant opens the microphone for the web process of the frame that asked
  (WebKit keys the grant by that frame's process), and only while the grant
  is active. Each tab gets its own web process, so no other tab can use the
  grant. On 18 December 2026, four tabs, two of them on one site, ran in
  four processes. The documents that can are those that
  share the process: the tab's own frames, including cross-site iframes
  until site isolation (#455), and pages it opened without
  `Cross-Origin-Opener-Policy`. Narrowing it further inside one process
  can't be enforced. The helper sees only the process. A compromised
  renderer controls every document in its address space, so a per-frame
  check would have to trust the renderer. The grant does not choose one
  microphone either. The camera is different: it goes through the desktop's
  camera portal, which asks for itself.
  Muting stops capture at the device. Stopping, leaving the page or losing
  the UI connection closes capture. A grant with no capture start expires
  in about 12 seconds. The helper also exits when the web process goes away.
  Run `python3 linux/tests/audio.py BUILD` in a disposable container with
  PulseAudio and Python GI to test with a virtual microphone and speaker.
- **Back and Forward that a page cancels** (#791): a page may cancel them
  within its own document. The address, the list and WebDriver then stay
  where the page is (`WebPageProxy::goToBackForwardItem()`; the fault and
  the fix are the same on every platform). A step that loads nothing, a
  canceled one or one that moves only a frame, does not lend its navigation
  to the page's next load (#857): `WebPage::goToBackForwardItem()` drops it,
  and a load that names no history entry never continues a Back or Forward
  (`WebPageProxy::decidePolicyForNavigationAction()`). To test, start WPEWebDriver as
  for the site isolation test above and run
  `python3 linux/tests/history.py /opt/summit/bin/summit-gnome`; it also
  checks ordinary back, forward, reload and `history.go()`.
- **Files in `/tmp`** (#757): the network process, which reads local files,
  has a `/tmp` of its own, because the real one holds other programs'
  sockets, and a read-only mount does not keep a process from connecting to
  them. For a file in `/tmp` or `/var/tmp` it asks the browser, which opens
  that one file and hands over the descriptor
  (`NetworkProcessProxy::openTemporaryFileSummit()`). It does so for the page
  in the tab's main frame and for files in that page's folder and below. A
  page right in `/tmp`, everybody's folder, gets only itself and its
  `name_files` folder, where browsers save a page's pictures and styles.
  Links are followed before the check, so one that leads out of the folder is
  refused, as are pipes, devices and files that a frame names outside it. A
  refused file looks like one that isn't there, and a listing of `/tmp` does
  not show the real one. Checked on GNOME and KDE on 23 December 2026,
  including reload, back and forward.
- **Chosen and dropped files outside the home folder** (#803): the network
  process also reads the files a page uploads or opens as a blob, and of the
  person's files it sees only the home folder and removable drives. When
  somebody chooses or drops a file from elsewhere, such as `/tmp`, `/var/tmp`
  or a folder that a link in the home folder leads to, the browser opens it
  and hands over the descriptor
  (`NetworkProcessProxy::handOverChosenFilesSummit()`), before the page hears
  of its files. Only the file chooser's answer does this, never a name from a
  page's process. The page gets the file as it was when chosen: another file
  or a link put in its place later is not read. The descriptors stay open as
  long as the page's process runs, also when the process is kept after its tab
  was closed: another page of the same site in it cannot name a path. A
  deleted file is let go within a minute once no blob uses it. They travel 64 at a time, and the network process says
  first how many more it can take. It raises its own soft limit of open files
  when it has to; WebRTC's sockets there wait with `poll()`, as `select()`
  takes no descriptor above 1023. `/proc/<pid>/fd` of `WPENetworkProcess` shows them. A file
  whose name is not UTF-8 goes the same way, wherever it is, and the page sees
  the name with replacement characters.
- A page that asks for a whole folder (`<input webkitdirectory>`, #887) gets
  the files in it. The page's process does not see the folder, so Summit goes
  through it (`common/UploadFolders`, `core/UploadFolder`), says how many files
  there are and which site asks, and hands them over as above once the person
  agrees. The page learns the folder's name and the paths inside it, not where
  it is. Links and hidden files are left out, and a folder with more than 50,000
  files is refused. With an engine without
  `webkit_summit_file_chooser_request_select_folder` the dialog offers files.

  A drop uses the same file limit and link exclusions. The browser starts
  reading the tree on a worker after release. The network process gets
  each file separately. Directory lookups in the web process use only the
  supplied files, so a page cannot request a sibling by name. Empty
  subfolders are omitted. Build the `summit-folder-drop-tests` target to
  exercise mixed drops, folder fields and direct directory entries in
  ordinary and private WPE sessions.
- **GPU access remains**. Web processes still paint and composite with the
  GPU, and decode video in GStreamer. Their GPU nodes can only go when
  compositing and decoding move to the GPU process (#475). `/dev/nvidia-uvm`
  is for CUDA and is used only by NVDEC. NVIDIA's GL and EGL and Mesa don't
  open it, so a web process that never decodes video doesn't need it.
  However, a web process starts before anyone knows whether its pages will
  play video, and bubblewrap fixes its mounts at that point. A device added
  later would mean relaunching the process, which reloads the page. The
  framebuffer devices (`/dev/fb0`, `/dev/fb1`) that WPE gives web processes
  for embedded displays are left out: Summit draws through Wayland and
  DMA-BUF.
- **GStreamer's registry** is written by the browser's own process (it
  updates it on a thread when the first sandboxed process starts; changed
  plug-ins are loaded in GStreamer's scanner helper, not in Summit), and web
  processes get its folder read-only, so a web process cannot plant entries
  that other processes load. A web process that finds it out of date (the
  first start, or after an update while Summit runs) scans for itself and
  keeps the result in memory.
- **Skia's shader cache** (program binaries in `$XDG_CACHE_HOME/summit-shaders`,
  which Android's web processes share) is off in sandboxed web and GPU
  processes (`SUMMIT_SHADER_CACHE=0`). This keeps one web process from
  writing binaries for the other processes to load into their drivers.
- **Seccomp**: web and GPU processes run under two filters. The first is
  an allow-list (`summitRendererSyscalls` in `BubblewrapLauncher.cpp`) of
  about 200 system calls by name, so each architecture gets its own
  numbers. Names an architecture lacks are skipped; arm64 has no legacy
  `open`, `stat` or `poll`, only the `*at` and `p*` calls. Any other call
  fails with `ENOSYS`, which libraries treat like an older kernel.
  WebKit's deny-list still applies on top, and the kernel takes the
  stricter answer, so its argument checks remain: no `CLONE_NEWUSER`,
  no terminal input injection, and `clone3` unavailable, so glibc uses
  `clone`. Web processes in a private network namespace can open Unix
  and netlink sockets and Unix socket pairs. WebRTC uses the network
  process. A remote inspector with host networking keeps TCP.
  `io_uring` is reported unavailable. `userfaultfd`, `bpf`,
  `process_vm_readv`, `process_vm_writev`, `open_by_handle_at`,
  `fanotify_init` and `pidfd_getfd` are refused. Two filters need
  bubblewrap 0.5 (`--add-seccomp-fd`). With an older bubblewrap, Summit
  warns and uses the deny-list alone. `WEBKIT_ENABLE_DEBUG_PERMISSIONS_IN_SANDBOX=1`
  also turns the allow-list off.
  - **Testing switches** (`--testing` in an install):
    `SUMMIT_SECCOMP=log` allows unexpected calls and has the kernel log
    them. They appear in `journalctl -k` as `type=1326` with `comm`,
    `exe` and `syscall=` (the number for `arch=`).
    `SUMMIT_SECCOMP=deny-list` keeps only WebKit's filter.
  - **Gathering the list**: run Summit under `strace -f` as root, with the
    user set with `-u` so the setuid bubblewrap keeps working. Then keep the
    calls made after `execve` of `WPEWebProcess` or `WPEGPUProcess` and by
    their children. On 17 December 2026 the workload covered video
    (H.264, VP9 and VP9 profile 3 with libav and vpx, MSE), NVDEC H.264,
    HEVC and VP9 on a Tesla P4, WebGL 1 and 2 in and out of the GPU
    process and in a worker, a canvas stream, Web Audio, the microphone,
    WebRTC, WebCodecs, web fonts, WebAssembly, workers, a service
    worker, storage, Web Crypto, image codecs, extensions (MV2, MV3,
    blocking webRequest), the inspector, screenshots, and busy sites
    (Wikipedia, YouTube, GitHub, Google Maps, BBC, WebGL Aquarium). It ran
    in GNOME and KDE containers with software rendering and with the P4,
    and in an emulated Debian 13 arm64 VM. The only calls outside the
    list were `clone3` (left out on purpose) and, in log mode, `mlock`
    from GStreamer's demuxer and `gst-plugin-scanner`. `mlock` was then
    added. The scanner is the one program a web process starts, when
    GStreamer's registry is out of date.
  - **Checked on 18 December 2026** with the engine built from this
    tree: the same workload in the default (`ENOSYS`) mode and in log mode
    in GNOME and KDE, with and without network, and with NVDEC and the GPU
    process on the P4. Every web and GPU process had two filters
    (`Seccomp_filters: 2` in `/proc/PID/status`) and the kernel logged no
    unexpected call. A bubblewrap that reports 0.4 gave the deny-list
    alone with the warning, and `SUMMIT_SECCOMP=deny-list` gave one filter.
  - Run `linux/tests/WebProcessFilter.sh /path/to/patched/WebKit` in the
    Linux build image to check both filters together.

`WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS` (all sandboxing off) and
`SUMMIT_NETWORK_SANDBOX=0` (the network process unconfined) are ignored by
Summit as the packages install it (`/opt/summit`) unless it is started with
`--testing`, as air/OS's test switches (#411); a copy run from a build tree
keeps them. Package tests: `summit --testing ...`.

The network process may write only to the profile's data and cache folders and
to the folder that was the one for downloads when Summit started. A download
that goes elsewhere (Save Linked File As…) is written there or, when that
folder is gone, in the cache folder, and Summit itself moves it to its place
when it is complete (`Downloads::destination`), on a thread when that is
another disk (`Downloads::moveToDisk`). Any of those folders, or a folder above them, can be a symbolic
link (#847): the sandbox gets the real folder, and the link leads to it there
too. A link that leads nowhere, in a circle or to `/` is left out, which costs
that folder and not the network process.

Hardened mode (#456, `hardening.md`) is WebKit's Lockdown Mode, as on air/OS:
Preferences › Privacy › Hardened mode offers only chosen sites (default),
unfamiliar sites or every site. The page menu (GNOME), View menu (KDE)
and shield panel let you override the default for a site. A bookmark or
visits on two days make that host familiar (#517). Private windows follow
explicit choices without the history and bookmark exceptions.
`linux/common/Browser.cpp` gives the profile choices (`hardenedEverywhere`,
`hardenUnfamiliar`, `siteShields`) to the network sessions
(`webkit_summit_hardened_set_site_policy`); the engine puts a hardened site's
main-frame http(s) navigations in Lockdown Mode, in a web process of its own
started with `--lockdown` (`ProcessLauncherGLib.cpp`), which turns off the JIT
and WebAssembly before JavaScriptCore starts (`AuxiliaryProcessMain.cpp`).
Hardened pages only parse downloaded fonts on WebCore's hash list (#518).
Checked on the workstation (Fedora 45, x86_64 packages, both interfaces, a
test page that reports what it can use): off, the page has WebAssembly, WebGL,
IndexedDB, Web Audio and WebRTC and a 3·10⁷-step loop takes 95 ms; hardened
(everywhere, or for the site) it has none of them, the loop takes 1.1 s and
its web process runs with `--lockdown`; everywhere with the site turned off it
is as without; one tab going from a site to a hardened one and back swaps
processes both ways. The menu items and the Preferences switch change the
profile and reload the page as they should (driven over the KVM).

## Linux CI and application-only builds

For a change to the browser or packaging, use the installed WebKit and
dependency files from the Linux build. These files form the Linux SDK.
Each checkout can have its own application build directory, without a
WebKit checkout, a compiler queue or access to the signing server.

### Quick start for developers and agents

Run these commands at the repository root on an x86_64 Linux machine with
Docker, Python 3.12 or newer and an authenticated GitHub CLI with Actions
read access. Start with the architecture you need.

```sh
tools/linux/ci-sdk.py find x86_64
```

**If this prints an artifact ID**, use an empty directory on a filesystem
with room for the build. Save its path for later shells. The download
checks the workflow, architecture, engine inputs and archive digest.

```sh
export SUMMIT_LINUX_ROOT="$(mktemp -d "$HOME/summit-linux.XXXXXXXX")"
export SUMMIT_LINUX_JOBS=4
tools/linux/ci-sdk.py fetch x86_64 &&
    tools/linux/run.sh tools/linux/build-app.sh x86_64 &&
    SUMMIT_LINUX_NETWORK=none tools/linux/run.sh tools/linux/start-test.sh
```

Repeat just the build and test commands after editing the application.
After changing branches or pulling, run `tools/linux/ci-sdk.py check x86_64`
first. If it fails, choose a fresh directory for the matching SDK.
For a complete package build, including the private sync helper (host Go
1.26+), use `tools/linux/ci-build.sh --app-only "$SUMMIT_LINUX_ROOT/out" x86_64`.
The output directory is replaced. Omit the architecture from both `fetch`
and `ci-build.sh` for both architectures. The x86_64 build prepares the
blocker's lists before arm64 packaging.

**If lookup succeeds with no output**, check the
[Linux build queue](https://github.com/airos-works/summit/actions/workflows/linux.yml).
The first run after this split needs to produce the SDK. A change to
WebKit can also arrive before CI has built that revision. A queued or
superseded push may never have its own artifact. Compare
`tools/linux/ci-sdk.py name` with the name in the plan job. Once uploaded,
a matching SDK can be fetched while packaging or signing is still running.
An API or authentication error exits nonzero and needs separate attention.

Keep working on independent checks (for example the host core tests in
[AGENTS.md](../AGENTS.md)) or use your own matching local engine as described
below. Avoid polling for each push or starting a second WebKit build to
unblock a UI change. If engine work itself needs validation, use a private
tree and the normal build lock. Leave the CI tree, locks and running jobs
alone. Record any tests still waiting for the correct engine.

For a pushed branch with a matching SDK, a manual hosted check runs
independently of the rolling release queue. Replace `my-branch` with the
pushed ref. It fails early on a miss and never uses a self-hosted runner.

```sh
gh workflow run linux.yml --ref my-branch -f app_only=true -f architectures=x86_64
```

### How the release works

[linux.yml](../.github/workflows/linux.yml) serializes rolling releases
on main. A later push can replace the pending run. A single-architecture
dispatch is a build check and leaves the last complete release intact.

| Job | Runner | Responsibility |
| --- | --- | --- |
| `plan` | GitHub Ubuntu | Test the handoff and look up a matching SDK from this repository's Linux workflow on main. |
| `engine` | `airos-summit` | On a miss on main, build the pinned dependencies and WebKit incrementally under the normal lock. Archive only installed `deps/<arch>` and `engine/<arch>` directories for 14 days. |
| `packages` | GitHub Ubuntu | Restore that SDK in a fresh directory, compile GNOME, KDE and the sync helper, run the startup checks and upload the unsigned packages for seven days. A skipped `engine` job is expected on a hit. |
| `publish` | `airos-summit` | After a successful full build of main, download that attempt's packages, sign them locally, publish the repositories and update the README and download page. |

If the engine step fails or is cancelled, [ci-stop-engine.sh](../tools/linux/ci-stop-engine.sh)
checks the runner's containers that mount the CI tree. It stops only those
with `SUMMIT_LINUX_CI_ATTEMPT=RUN_ID-ATTEMPT` for this job. A surviving
container can hold the WebKit lock after GitHub has marked a job cancelled.
If the runner itself goes offline, report the run and attempt to the server
operator. Other jobs use the same account and lock, so leave both alone.

The hosted job caches the Docker build image by recipe and a bounded
ccache directory separately. Either cache can be cold without triggering
an engine build. Use `summit-linux-packages-ATTEMPT` for testing as soon as the packages job
finishes. GitHub artifacts lose execute bits, so run `chmod +x Summit-*.AppImage`
after extraction. Only the published release carries the repository signatures.

[ci-sdk.py](../tools/linux/ci-sdk.py) checks the patch against
`engine/sources.lock.json` and keys the SDK on that lock, the requested
architectures and Linux PGO entries, the ICU lock, the shared Android
libsoup patches, engine preparation, dependency and engine scripts, Docker
recipe, sysroot and toolchains. A full SDK can serve a single-architecture
check. Application code, package scripts and Windows PGO changes do not
invalidate it. When adding new engine inputs, update the fingerprint,
workflow paths and incremental build stamps together. Bump the SDK format
version in `sdk_name` for incompatible archive changes. Run
`python3 -B tests/linux/test_sdk.py` to exercise the handoff offline.

## Building

Everything builds in a Docker container (`tools/linux/Dockerfile`: Ubuntu
24.04, Clang 21, an arm64 sysroot for cross-compiling) on the build server,
under `SUMMIT_LINUX_ROOT` (default `/data3/airos/summit-linux`):

```sh
python3 tools/prepare-webkit.py --destination $SUMMIT_LINUX_ROOT/webkit-src   # the engine tree
tools/linux/run.sh tools/linux/build-deps.sh x86_64      # ICU, OpenSSL, ngtcp2, curl, libjpeg, libxml2...
tools/linux/run.sh tools/linux/build-deps.sh arm64
tools/linux/run.sh tools/linux/build-media.sh x86_64     # GStreamer, OpenH264, libde265, PipeWire's plugin for the AppImage
tools/linux/run.sh tools/linux/build-engine.sh x86_64    # WPE WebKit with -DSUMMIT_LINUX=ON, into /opt/summit
tools/linux/run.sh tools/linux/build-app.sh x86_64       # summit-gnome and summit-kde
SUMMIT_LINUX_NETWORK=none tools/linux/run.sh tools/linux/start-test.sh   # both start, bring a tab back and let closed tabs go, without a screen
tools/linux/build-sync.sh x86_64                         # private rclone helper, host Go 1.26+
tools/linux/run.sh tools/linux/package.sh x86_64         # .deb and .rpm into $SUMMIT_LINUX_ROOT/packages
tools/linux/packages-start-test.sh $SUMMIT_LINUX_ROOT/packages   # they install and start on a newer system
tools/linux/run.sh tools/linux/appimage.sh x86_64        # the AppImage, from package.sh's staged tree
tools/linux/appimage-start-test.sh $SUMMIT_LINUX_ROOT/packages/Summit-*-x86_64.AppImage   # it starts on a newer system, on X11
```

For the full local build, `tools/linux/ci-build.sh OUT_DIR [x86_64] [arm64]`
still runs both stages. It calls `tools/linux/ci-engine.sh` before building
the applications. Use the application-only instructions above to avoid
fetching or compiling WebKit.

CI runs the start test after it has built the interfaces (`ci-build.sh`), so a
package whose GNOME or KDE interface does not start is not published. It needs
the build image with Xvfb (tag 4 or later). The x86_64 AppImage gets the same
test on Ubuntu 26.04, unpacked and on X11 (`tools/linux/appimage-start-test.sh`,
`Dockerfile.start`): on the build's own Ubuntu 24.04 a library that does not
match the system's cannot show (#926).
The .deb packages get the test as well, installed on Ubuntu 26.04 with the GTK
and Qt they meet there and IBus's input method for GNOME
(`tools/linux/packages-start-test.sh`, `Dockerfile.packages`).
In both, the interfaces start through the packages' launcher and must show a
JPEG XL picture and play an HLS film (`start-test-film.ts`). The picture needs
the libjxl that the engine was built for, the film the launcher's settings: a
`summit-gnome` or `summit-kde` started directly plays no HLS.
A click on a file field's own button must open the file dialog there (#1300),
in KDE and in the AppImage's GNOME interface.
The test also opens and closes twelve tabs and fails when their web processes
stay: on GNOME nothing of a closed tab may keep the page's widget, which holds
the page (GTK's input methods for Wayland and IBus did, #972: they are connected only
while the widget is realized). Summit raises its own limit of open files to 8192 where the system
allows it (`AllowManyFiles()`), a page takes about ten, and gives other
programs that it starts the old limit.

- Libraries whose versions or sonames differ between the distributions are
  built from source (`tools/linux/build-deps.sh`): ICU 78 and libzip ship in
  `/opt/summit/lib`; OpenSSL, ngtcp2, nghttp3, curl, libjpeg-turbo, libxml2
  and libxslt are linked into the engine, whose version script keeps them
  private. `tools/linux/package.sh` copies any other library that is not on
  its list of system libraries into `/opt/summit/lib`, and makes the packages
  depend on the system ones.
- Hardening (#458, `tools/linux/env.sh`), as Debian's, Ubuntu's and Fedora's
  own packages are built: the libraries built from source, the engine and the
  interfaces are compiled with `-fstack-protector-strong
  -fstack-clash-protection -D_FORTIFY_SOURCE=3` and linked with `-z relro
  -z now -z noexecstack`; the libraries and the interfaces also start
  automatic variables zeroed (`-ftrivial-auto-var-init=zero`). On arm64 the engine signs
  return addresses (`-mbranch-protection=pac-ret`) and the rest is compiled
  with `standard` (return addresses signed, BTI landing pads). No arm64 binary
  is marked for BTI, so BTI is not enforced: the sysroot's glibc start files
  (`crt1.o`, `Scrt1.o`, `crti.o`, `crtn.o` from Ubuntu 24.04, whose glibc is built
  without branch protection) carry no BTI note, and the linker marks a binary
  only when every object in it does (checked in the CI packages of 8044653:
  `paciasp` and `bti` throughout the interfaces and libraries, no
  `AArch64 feature: BTI` note). Forcing the mark (`-z force-bti`) would fault,
  as ld.so calls `crti.o`'s `_init`, which has no landing pad, through a
  register; it needs start files built with branch protection. The engine
  could not be marked anyway: JavaScriptCore's interpreter (LLInt) is assembly
  without landing pads, so a marked engine would fault on CPUs that enforce
  BTI; nor for CET; and CET is only enforced in a process
  whose every object is marked, while every Summit process loads the engine.
  Each build keeps the flags it was made with (`.summit-flags` in the engine's
  and the interfaces' build folders, the libraries' stamps), and other flags
  rebuild it. `package.sh` fails when a packaged binary built here lacks full
  RELRO or has an executable stack, or when the engine or an interface makes
  no stack-protector or FORTIFY-checked calls. Speedometer 3.1 on the
  workstation's Fedora 45 (Plasma), the x86_64 engine built from the same tree
  three ways, ABBA: its scores fall in two bands run to run (about 6.3 and
  7.2), compared band by band. Without hardening 6.33 / 7.24 (12 runs); with
  these flags 6.14 / 7.20 (3 % and 0.6 % less; 7 runs, only one in the upper
  band); with zeroed automatic variables in the engine too 6.00 / 6.90 (5 %
  less in both; 7 runs), which is why the engine does not zero them (2 to 4 %
  on their own): WebKit keeps large inline buffers on the stack. The hardened
  packages ran Speedometer, the `visl` and WebGL tests and five busy sites
  without a FORTIFY abort or any crash.
- Profile-guided optimization and ThinLTO (#610, [pgo.md](pgo.md#linux-clang)):
  CI builds the x86_64 engine with the profile `engine/pgo.json` pins as
  `linux-x86_64` (`tools/pgo/fetch-profile.py` fetches it by its SHA-256 and
  the build log shows its check) and links it with ThinLTO
  (`SUMMIT_LINUX_LTO=thin`, the default on x86_64): lld optimizes across
  WebKit's files with 16 jobs at most (`--thinlto-jobs`) and keeps unchanged
  modules' code in the build folder's `thinlto-cache`. With a profile, hot
  and never-run functions go to `.text.hot` and `.text.unlikely`, kept
  together (`-z keep-text-section-prefix`), and the never-run blocks of hot
  functions are moved out of them (`-split-machine-functions`). Identical
  code folding (`--icf`), which stalled Speedometer on Android, is not used.
  The hardening flags are unchanged. `SUMMIT_LINUX_PGO=generate` builds the
  instrumented engine for training, `use:/FILE.profdata` another profile,
  `SUMMIT_LINUX_LTO=off` a build without LTO. The arm64 engine has neither
  yet: training needs arm64 hardware (under emulation JIT tier-up and the
  benchmarks' own pacing do not resemble real use), and ThinLTO on its own
  was not measured there.
  Speedometer 3.1 in ten alternating rounds in the build container on the
  build server, pinned to 8 cores, with no engine build running
  ([performance.md](performance.md#19-december-2026--linux-engine-with-pgo-and-thinlto-610-612)):
  8.65 for the engine without either, 10.66 with the profile
  (+23.2%), 11.01 with the profile and ThinLTO (+27.3%, all ten rounds
  faster). One run each of JetStream (+7.6%), MotionMark (+17.8%) and the
  local page loads (-11.2% time) pointed the same way. Container numbers,
  not a desktop's.
- Engine builds on the build server hold its engine build lock
  (`/data2/airos/locks/webkit-build.lock`, which air/OS's CI takes too) from
  configuring to installing, however small, and use 16 jobs unless
  `SUMMIT_LINUX_JOBS` says otherwise. `SUMMIT_LINUX_MEMORY` (for example
  `24g`; CI uses `56g` with 32 jobs) limits the build container's memory
  without swap, so a build that outgrows the shared server is killed inside
  its container instead of pushing the server into swap.
- The container image's tag is in `tools/linux/env.sh` (`SUMMIT_LINUX_IMAGE`):
  `run.sh` builds the image when none has that tag, so a change to the
  `Dockerfile` or `make-sysroot.sh` comes with a new tag. The arm64 sysroot
  links `include` to `usr/include`: Clang reaches GCC's C++ headers through
  the merged `lib` link, and without it ninja finds those headers missing and
  rebuilds everything on every run.
- The `.deb` dependencies come from the libraries the binaries link, mapped to
  Ubuntu 24.04's packages; a package renamed for the 64-bit `time_t`
  transition (`libqt6gui6t64`) also accepts its old name, which Debian 13 has.
  The `.rpm` lists the same libraries by soname, with rpm's automatic
  dependencies off.
- The engine's Linux options are in `Source/cmake/OptionsWPE.cmake` under
  `SUMMIT_LINUX` (in `engine/patches`): `USE(SUMMIT)` and Summit's extensions,
  libwebrtc for WebRTC, WebTransport.

## Testing

The x86_64 packages are installed and started in clean Ubuntu 24.04, Ubuntu
26.04, Debian 13 and Fedora 42 containers, with each interface under a headless
weston and a test page (a 2D canvas and WebGL 2): without a GPU (pages drawn on
the CPU), and with the build server's NVIDIA card passed in (Mesa nouveau),
where the web process and the interface draw through the GPU. A second page
plays a VP8 WebM and an H.264 MP4 through GStreamer, with WebKit's GL video sink
and without it. The arm64 packages' dependencies are resolved on the same four
systems (apt with arm64 as a foreign architecture, dnf into an empty aarch64
root), and the `.deb`s are installed and both interfaces started in a Debian 13
arm64 virtual machine (QEMU, emulated).

A page with two muted, autoplaying 1080p videos (H.264 and VP9), loaded twelve
times without a cache in an Ubuntu 26.04 container on two cores: before the
engine took WebKit's buffering fix (325485@main), the VP9 video stayed at its
first frame in 3 of the 12 loads (paused for buffering, it never resumed); with
it, both played every time. On the workstation one load in 55 still stuck:
buffering ended while the pipeline was still pausing for it, and a further
buffering update before the pause completed hid that it had ended. The engine
now restarts a pipeline that paused for buffering once buffering is over,
whatever came between: since then no load in 60 stuck in Plasma on Fedora, nor
in 20 in GNOME on Ubuntu, and pausing, playing again and seeking behave as
before. A container that stands in for a small machine needs whole cores
(`--cpuset-cpus`): with a CPU quota (`--cpus`) decoders still see every core of
the host, start a thread for each, and VP9 falls to a frame a second.

On hardware: Ubuntu 26.04.1 on a Xeon workstation with a GeForce GT 710 (Mesa
26.0, nouveau, with NVIDIA's extracted video firmware), the CI packages, in
GNOME (Wayland, 100%) and Plasma 6 (Wayland, 200%). Pages, canvases and WebGL 2
draw on the GPU at 60 frames a second; a 1080p30 H.264 and a 1080p30 VP9 video
play side by side without dropped frames, decoded on the CPU (about two cores).
With Ubuntu's drivers, the card's VA-API decoders crash GStreamer on their own
(`vah264dec ! fakesink`). With the fixes above (Ubuntu's nouveau module rebuilt
with both kernel fixes, and Mesa 25.3.6 with the three Mesa fixes), the GT 710
decodes all 600 pictures of a 1080p30 H.264 High clip at 82 frames a second,
identical to software decoding, and Summit plays it with
`SUMMIT_NOUVEAU_VIDEO=1` without dropped frames, in 0.30 cores of the web
process instead of 0.53 (frames are read back from the GPU and uploaded again,
as on air/OS; WebKit's DMA-BUF sink, `WEBKIT_GST_DMABUF_SINK_DISABLED=0`, costs
the same). With Linux 7.4's fix alone, decoding stalls and fails.

Fedora 45 (Linux 7.2, Mesa 26.2, GStreamer 1.28, GNOME 51, Plasma 6.8),
installed beside Ubuntu on the same workstation: the CI `.rpm`s install with dnf
without further packages on Workstation, and both interfaces draw pages,
canvases and WebGL 2 on the GPU at 60 frames a second (GNOME at 100%, Plasma at
200%). VP9 plays; H.264 failed with a missing plug-in until `dnf install
openh264` (above), and then a 1080p30 H.264 and a 1080p30 VP9 video play side by
side without dropped frames, in both interfaces.

NVIDIA's driver: the build server's Tesla P4 (Pascal) on NVIDIA's 580.196.07
driver, passed into an Ubuntu 26.04 container with the CI packages and
NVIDIA's user-space libraries, each interface under a headless weston drawing
on the card. In that build pages and WebGL drew on the GPU in the web process, and NVDEC
alone decodes 450 pictures of 1080p H.264, HEVC and VP9 in 1.4 to 1.7 s.
In Plasma, Summit played 1080p30 clips of moving noise at 8 Mbit/s, one at a
time, in the sandbox. With the released engine CUDA failed (`cuInit`: unknown
error), and the CPU decoded H.264 in 0.68 cores of the web process, HEVC in
1.02 and VP9 in 1.29. With `/dev/nvidia-uvm` in the sandbox, NVDEC decoded all
three (`nvh264dec`, `nvh265dec`, `nvvp9dec`) in 0.18 to 0.19 cores; GNOME, with
simpler clips, the same. No frames dropped either way. With the device but the
registry left by the failed scan, the CPU still decoded: hence Summit's own
registry. The CI packages of a404457 then did the same in both interfaces,
sandboxed: NVDEC decoded the three clips in 0.20 to 0.21 cores, no frames
dropped, and again after the shared registry was replaced by one written in
a sandbox without the device (no NVDEC decoders in it), since Summit read its
own.

V4L2 stateless decoding, without an ARM board: Linux's virtual stateless
decoder (`visl`, in Ubuntu's and Fedora's kernels: `modprobe visl`) on the
workstation's Fedora 45, in Plasma, with the CI packages. It takes the same
requests as Allwinner's, Rockchip's and the Raspberry Pi 5's decoders and
returns test pictures (colour bars with the decoder's state), so it tests
everything between the page and the driver, not a driver: GStreamer offers
it as `v4l2slh264dec`, `v4l2slvp9dec` and the others at rank primary + 1,
ahead of the CPU decoders; the sandbox lets the web process open
`/dev/video0` and `/dev/media0`; GStreamer alone decodes the 600 pictures
of 1080p H.264 and of VP9 in under a second. In Summit the H.264 video
failed to load (media error 4), with the GL sink and with the DMA-BUF sink,
until the playbin fix above; MSE (playbin3) played both. With the fix, the
two 1080p videos (H.264 and VP9) play through it side by side without
dropped frames. VP9 then stayed at its first frame in about one load in
six, with the released packages too (VP9 on `visl` beside H.264 on the
CPU): once the whole file was on disk, the download buffer still reported
a low level, and the pause for buffering that followed never ended
(the level counts only what follows the read position in the downloaded
range being read, and a paused pipeline stops reading). The engine now
takes download buffering as complete once the file is: no load in 24 stuck
since, with either sink, pausing, playing again and seeking behave as
before, and with `visl` unloaded the CPU decodes as before. The CI packages
with both fixes (91ce3dc) then played the two videos through `visl` in 12
cold loads of 12, six with each sink, none stuck and no errors, with only the
V4L2 decoders loaded in the web process.

Extensions: the fixture `tests/fixtures/extensions/ports-linux-398` (with its
native messaging hosts, installed by `host/install.sh`) runs in the build
container under a headless weston with both interfaces, installed at startup
with `SUMMIT_TEST_INSTALL=<package>` (and `SUMMIT_TEST_INSTALL_PRIVATE=1` to
allow it in private windows). Its background page reports each step to a
local server: native messaging in the three places, pinning, moving a tab to
another window, sessions, browsingData, page downloads and `getFileIcon`,
management, a proxy, a private window and the refusals. The KDE interface
needs `qt6-wayland` in the container. Not covered there: notifications (no
notification service in the container) and `onClosed` with `byUser`.

WebTransport, on the workstation's Fedora 45 and Ubuntu 26.04 in both
interfaces: sessions open to Cloudflare's Media over QUIC relay and
`cdn.moq.dev`, the servers' certificates verified against the distribution's
authorities (Fedora's `/etc/ssl/cert.pem`, Debian's
`/etc/ssl/certs/ca-certificates.crt`), and the same servers reached by IP
address are refused (the names do not match). Before, the engine looked for
the Android app's bundle in the home folder and refused every server as
untrusted.

Not tested on hardware yet: VA-API on Intel and AMD, and V4L2 decoders on
ARM boards (the V4L2 stateless path is tested with `visl`, above).

## Layout

| Path | What |
|---|---|
| `linux/common` | the browser both interfaces share (`Browser.h`), downloads (`Downloads.h`), extensions (`Extensions.h`), keyboard state, video settings per GPU driver (`VideoDrivers.h`) |
| `linux/gnome` | GTK 4 interface and its WPE platform (`WebViewWidget`) |
| `linux/kde` | Qt 6 interface and its WPE platform (`WPEDisplayQt`, `WebViewWidget`, `PageCanvas`) |
| `linux/launcher` | `summit-open`, which hands links to the Summit that runs |
| `linux/data` | desktop entry, AppStream data, launcher, AppArmor profile |
| `tools/linux` | container, build and packaging scripts |
