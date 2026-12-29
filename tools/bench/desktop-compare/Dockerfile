# The machine of tools/bench/desktop-compare: Debian 13, a headless Wayland desktop (sway) and the browsers under test.
# Build context: this folder, plus the browsers' .deb packages in debs/ (not in the repository; see run.py).
FROM debian:13
RUN apt-get update && apt-get install -y --no-install-recommends \
        sway swaybg procps psmisc util-linux python3 dbus dbus-x11 at-spi2-core grim strace linux-perf \
        fonts-dejavu fonts-liberation fonts-noto-core ca-certificates libegl1 libgles2 libglx-mesa0 \
        libegl-mesa0 libgl1-mesa-dri mesa-vulkan-drivers \
        gstreamer1.0-plugins-good adwaita-icon-theme librsvg2-common \
        gcc libc6-dev pkg-config libwayland-dev wayland-protocols libxkbcommon-dev && rm -rf /var/lib/apt/lists/*
COPY debs/*.deb /debs/
RUN apt-get update && apt-get install -y --no-install-recommends /debs/*.deb && rm -rf /debs /var/lib/apt/lists/*
RUN useradd -m -u 1000 bench
COPY screenwatch.c virtual-keyboard.xml screencopy.xml /src/
RUN cd /src && for p in virtual-keyboard screencopy; do \
        wayland-scanner client-header $p.xml $p.h && wayland-scanner private-code $p.xml $p-code.c; done \
    && gcc -O2 -Wall -o /usr/local/bin/screenwatch screenwatch.c virtual-keyboard-code.c screencopy-code.c \
        $(pkg-config --cflags --libs wayland-client xkbcommon)
