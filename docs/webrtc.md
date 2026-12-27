# Peer to peer: camera, microphone, screen sharing, MediaRecorder, WebRTC, Web Audio

Summit's engine now has the pieces html5test.co lists under "Peer to peer"
(RTCPeerConnection, data channels, `getUserMedia`, `getDisplayMedia`,
`enumerateDevices`, `MediaRecorder`) and Web Audio, which call clients use for
level meters and noise processing. The goal is Zoom and Teams calls in the
browser with a webcam and a shared screen.

## What is built and where

The engine options (`Source/cmake/OptionsHaiku.cmake`): `ENABLE_MEDIA_STREAM`,
`ENABLE_WEB_RTC` (with `USE_LIBWEBRTC`), `ENABLE_MEDIA_RECORDER` and
`ENABLE_WEB_AUDIO` are on. An existing build directory keeps its cached
values, so they have to be passed once (`-DENABLE_MEDIA_STREAM=ON
-DENABLE_WEB_RTC=ON -DENABLE_MEDIA_RECORDER=ON -DENABLE_WEB_AUDIO=ON`); the
change rebuilds everything.

### libwebrtc

WebKit's vendored libwebrtc (`Source/ThirdParty/libwebrtc`, built by its
`CMakeLists.txt`) builds for Haiku with a branch of its own in that file:

- `WEBRTC_POSIX` without `WEBRTC_LINUX`: no epoll, prctl or `/proc`. The
  socket server uses `poll()` (select() is limited to descriptors below
  `FD_SETSIZE`, and WebKit processes have more).
- BoringSSL's symbols get the prefix `webrtc_bssl_`
  (`BORINGSSL_PREFIX`): the same processes load the system's OpenSSL (curl,
  WebCrypto), and an unprefixed BoringSSL archive member could satisfy a
  reference meant for OpenSSL.
- Opus is the bundled one; libevent and ALSA are not used (WebKit's
  `LibWebRTCAudioModule` drives audio, the stdlib task queue runs tasks).
- libvpx gets SIMD per file (`-mavx2` only on `*_avx2.c` and so on) and
  dispatches at run time, so the library stays baseline x86_64 and ARMv8.0:
  upstream compiles all of it with `-mavx2`, or `-march=armv8.2-a+dotprod` on
  arm64, which the Raspberry Pi 4's Cortex-A72 cannot run. On arm64 Haiku the
  configuration is NEON only (`vpx_config.h`, `aarch64_cpudetect.c`) and
  BoringSSL takes its CPU features from the compiler
  (`OPENSSL_STATIC_ARMCAP`; the Pi has no crypto extensions).
- Source changes, all marked `WEBRTC_WEBKIT_BUILD change`: thread ids and
  names (`find_thread`, `rename_thread`), CPU count, process and thread CPU
  time, resident memory (`get_next_area_info`), interfaces that are up
  (`IFF_LINK`), socket options Haiku does not have (no-ops), `IP_DONTFRAG`,
  `MSG_NOSIGNAL`; abseil's `GetTID()`.
- `getifaddrs()` comes from libbsd; the library links `bsd` and `network`.
- The WebM muxer (libwebm's mkvmuxer) is built into it for MediaRecorder.

Video codecs are libwebrtc's own, VP8 and VP9 through libvpx, and H.264
through libraries of the system, loaded when first needed
(`LibWebRTCH264DecoderHaiku.cpp`):

- Decoding through FFmpeg: only functions are looked up in libavcodec, and
  only the leading members of AVPacket and AVFrame are used, which have kept
  their places for many major versions.
- Encoding through OpenH264 (the `openh264` package, `libopenh264.so.7`):
  libwebrtc's own encoder for it (`h264_encoder_impl.cc`), built against
  OpenH264 2.4.1's API headers (in `third_party/openh264`, BSD), with the two
  functions it calls by name looked up in the library
  (`h264_encoder_haiku.cc`). Another version of the library is not used: the
  parameter structures are passed by pointer. Haiku's FFmpeg has no H.264
  encoder (neither x264 nor OpenH264).

Without the library, H.264 is not offered in that direction (calls fall back
to VP8 or VP9). `SUMMIT_WEBRTC_H264=0` turns both off.

The bundled libvpx, Opus and libsrtp are compiled with hidden visibility: the
same processes load the system's FFmpeg (through the Media Kit's ffmpeg
add-on), whose own libvpx and libopus calls must not bind to these copies.

### Capture (`WebCore/platform/mediastream/haiku`)

Capture runs in the browser (the UI process, #525): it lists the devices,
checks a request's constraints and records the devices a page was granted,
for the origin it showed (`UIProcess/haiku/UserMediaCaptureProxyHaiku.cpp`); the web process's sources
(`WebProcess/haiku/RemoteCaptureHaiku.cpp`) get the samples as messages and
the pictures through shared buffers ([hardening.md](hardening.md)). With
`SUMMIT_CAPTURE_IN_WEB_PROCESS=1` it runs in the web process, as on GTK and
WPE, and the UI process asks the web process for devices and to check a
request's constraints (`UserMediaCaptureManager`, the GLib files, which are
portable).

- `HaikuCaptureNode.{h,cpp}`: device lists from the Media Kit (live nodes that
  are physical inputs producing raw video or raw audio; the default one
  first) and a consumer node of ours connected to the chosen output.
  Persistent ids are `haiku:<node name>` (node ids change across restarts).
- Camera (`HaikuVideoCaptureSource`): the Media Kit node of a USB camera
  (`usb_webcam` add-on) sends `B_RGB32` pictures of the size put in the
  connection's format; they become I420 frames (libyuv). Presets 160x120 to
  1920x1080 at up to 30 per second. A camera's node serves one consumer at a
  time: a camera in use in another process fails with "The device is in use
  by another program."
- In the process that records, every source of a device shares one connection
  (`HaikuSharedCamera`, `HaikuSharedMicrophone`), so a page can open the same
  camera or microphone many times at once, as Teams does (20 October 2026,
  [teams-camera.md](teams-camera.md)). The camera runs at the largest size
  its sources ask for; smaller ones get the picture cut to their shape and
  scaled. Microphone samples go through voice processing once for all the
  sources that want it.
- Microphone (`HaikuAudioCaptureSource`): a sound card's input or a USB
  microphone, samples converted to interleaved float. The sound card node is
  never stopped (it also plays). The default is the system's (Media
  preferences); on the X399 that is the motherboard's input, and the C920's
  microphone is "USB Audio".
- The media services do not break the connections of a program that ended,
  and Summit ends its web processes at once (`_exit`, or SIGKILL): a device
  would stay in use for every program until the services restart. The web
  process disconnects its devices when its connection to Summit closes,
  and the browser as it exits (`HaikuCaptureConnection::disconnectAllBeforeExit`,
  at most half a second), and connecting to an input whose output still
  points at a port that is gone takes it back. The browser does it, and
  releases its capture nodes and the clock it holds (below), before its
  `BApplication` quits the Media Kit's roster (a looper registered ahead
  of the roster's, `HaikuCaptureQuitLooper`): the roster then releases the
  time source proxies still in use while walking their map, which a
  proxy's deletion changes, and takes no buffer back, while a consumer
  still connected may have one to return. The browser crashed either way
  on quitting after capture before this (18 December 2026).
- Screen (`HaikuDisplayCaptureSource`): `BScreen::ReadBitmap` on a thread of
  its own at the frame rate asked for (15 by default), converted to I420 and
  scaled to the size asked for. Reading the screen holds app_server's drawing
  lock, and every window waits meanwhile, so the picture is read in bands of
  128 rows with a pause after each twice as long as the read: no wait is
  longer than one band, and the desktop keeps two thirds of app_server's
  time on any machine. At 200% app_server used to copy the high-resolution
  buffer and average it pixel by pixel (250 ms for the X399's 3840x1080,
  about 2 pictures a second shared); since the X399 fork's 348a5d8cc2 it
  averages straight from the buffer (10 ms), and the whole desktop is shared
  at the 15 a second asked for. A blanked screen reads back black.
- Window: the same, cropped to one window's frame, which is followed as the
  window moves (the private `get_window_info`); the stream ends when the
  window closes. Windows are listed as `Window: <title>` after the screens.
  Haiku's app_server keeps no picture of a window's covered parts, so the
  screen under the window shared whatever covered it: in a call, usually
  the browser, which looked like the whole screen (#196). On air/OS
  (fork 0fec0a7d2b) the source asks app_server for the window's content
  with `BPrivate::read_window_bitmap()`, looked up with `dlsym` so stock
  Haiku keeps the screen read: when something covers the window,
  app_server has it draw its whole content into an offscreen bitmap (a
  "capture update"; about 1-2 ms for a Terminal) and then draw its visible
  part on screen again. A window nothing covers, and one that draws into
  the frame buffer itself (a `BDirectWindow`, such as Summit's own windows),
  is still read from the screen, so a covered Summit window is shared with
  what covers it. While a window is shared its tab and buttons are green
  (`do_window_action()` with the private `kWindowActionCaptureStart` and
  `kWindowActionCaptureStop`), until the track stops or the web process
  ends; the picker says so on air/OS.
- Echo cancellation, noise suppression and gain control for the microphone
  (`HaikuVoiceProcessing`): libwebrtc's audio processing module (AEC3),
  with what the page plays (streams and Web Audio) as the echo reference.
  `SUMMIT_VOICE_PROCESSING=0` turns it off; `SUMMIT_VOICE_TRACE=1` prints
  every ten seconds the 10 ms chunks processed each way, the outputs mixed
  and AEC3's delay estimate and echo return loss enhancement.
- The echo reference is one stream in one format, 48 kHz mono. Every output
  of the web process (each played stream's sound player, each Web Audio
  context) is mixed down to mono, resampled to 48 kHz and added onto a
  timeline that follows the clock (frames since the clock's origin), where
  the system mixer would mix them for the speakers; the timeline goes to
  the module 15 ms behind "now", in 10 ms chunks, so the other outputs'
  buffers for the same moment have landed. Silent buffers add nothing. The
  outputs hand on what they play only while a microphone was processed in
  the last second, so pages that only play sound do no work for it.
  The module rebuilds all of its parts (high-pass filter, echo canceller,
  noise suppressor, gain control) whenever the reference's format changes.
  The outputs used to hand it their own buffers in their own formats, taking
  turns: in a call, the far end's stream at 48 kHz and the page's Web Audio
  context at the mixer's rate (192 kHz on the laptop) alternated at every
  buffer, the processing never got past its first milliseconds, and the
  microphone went out crackling and pumping (Teams, 3 November 2026). In a
  loopback with a played stream and a running context, about 9 % of the web
  process's samples were in sine and cosine (the parts' tables built again
  and again), and the noise the microphone sent in a quiet room was 13 dB
  louder than without the stream; now the two outputs are mixed at 100
  chunks a second, AEC3's delay estimate holds still and the noise is as
  low as with no output at all.
- Cameras and microphones coming and going: the Media Kit announces them
  as `B_MEDIA_FLAVORS_CHANGED` (air/OS and Haiku since October 2026), which
  the device lists watch (`MediaDeviceWatcherHaiku`); they are taken again
  then and once more a second later, for a driver that publishes its device
  after the notice. Without the notice a change shows the next time the list
  is computed (a page's `enumerateDevices()`, a `getUserMedia()`).
  `SUMMIT_MEDIA_DEVICE_WATCH=0` turns the watching off. Either way only a
  list that differs from the last one is announced as `devicechange`. WebCore's
  `haveDevicesChanged()` cannot be used for that: it answers "changed" for
  two equal lists, and announcing on its word made the observers enumerate
  again, which announced again, five times a second for as long as a page
  listened for `devicechange` (webcam.org's test page opens and closes the
  camera and microphone in its handler, 16 October 2026).
- The capture consumer keeps the system clock as its time source, and the
  process holds that clock's proxy object until it exits. The Media Kit keeps one
  proxy object per time source in a process and counts references to it;
  when the last one goes, the object is deleted on the roster's thread, and
  a thread asking for the same time source meanwhile is handed the object
  being deleted (`TimeSourceObjectManager::GetTimeSource` finds it in the
  map before `ObjectDeleted` removes it). Consumers used to adopt the
  producer's time source for each connection and release it when they
  went; a page opening and closing the microphone again and again crashed
  the web process in the new consumer's control thread, in
  `BTimeSource::GetTime` on the freed object (laptop, 16 October 2026).
  Neither a camera's producer nor a sound card's node waits for the start
  time it is given, and the buffers' stamps are not used for scheduling.
- OS-side, seen the same day: `hmulti_audio`'s `MultiAudioNode::Disconnect`
  deletes the output's buffer group without `fBufferLock`, while
  `_OutputThread` may be filling one of its buffers
  (`Resampler::_CopyInt2Int` in `_FillNextBuffer`, writing into the
  freed buffer, crashed the media_addon_server twice in about 125
  microphone connections and disconnections on the laptop, with either
  engine). The fix belongs in the add-on: take `fBufferLock` in
  `Disconnect()` and `SetBufferGroup()`. The media_server does not relaunch
  the add-on server by itself.
- The computer's sound when sharing the screen (#112, 29 October):
  `getDisplayMedia({video: true, audio: true})` keeps the page's audio
  constraints on Haiku (WebCore passes none on other ports), and the web
  process offers a "System audio" device when the system mixer has its
  "Mixer Monitor" output (air/OS since 27 October), a sound card is
  connected and no other program is recording it. The screen picker then
  shows **Share system audio**, ticked; without it, or when the sound cannot
  be had, the screen is shared without sound rather than refused.
  `HaikuSystemAudioCaptureSource` (`HaikuSystemAudioCapture.h`) records the
  monitor through the capture node (connected to a named output, without
  starting the mixer), follows its format changes, sends silence while the
  mixer sends nothing for 100 ms, and lets go of the monitor when the track
  stops. No echo cancellation. `SUMMIT_SYSTEM_AUDIO_CAPTURE=0` turns it off.
  Laptop, an 880 Hz tone playing: the shared track (192 kHz) measured
  879.9 Hz; paused, level 0; over a WebRTC loopback 50 packets a second and
  no concealed samples. Not exercised there: the silence filling (the mixer
  never stopped), a sound card's rate change, no sound card.
- On Windows (#962) the same device is WASAPI's process loopback
  (`engine/windows/platform/CaptureWin.cpp`): the sound of every process but
  the one that shares. That process plays the call, so the others do not hear
  themselves, and a film in another tab is still heard. It needs Windows 10
  version 2004 or later and a sound output; otherwise the box is not offered.
  What plays in the sharing page itself is not in the shared sound.
- `SUMMIT_CAPTURE_TRACE=1` traces device lists and connections.

### Frames and samples

- `VideoFrameHaiku` (`platform/graphics/haiku`): the port's video frame. I420
  pictures (cameras, screens, WebRTC) share libwebrtc's buffers without a
  copy either way; BGRA/RGBA ones come from pages (canvas, WebCodecs).
  Conversions, scaling and rotation with libyuv; images for painting are
  made once per frame.
- `HaikuAudioData` (`platform/audio/haiku`): interleaved 32-bit float, the
  format every Haiku audio source hands on.

### Playing streams

- `MediaPlayerPrivateMediaStreamHaiku`: a `<video>` or `<audio>` with a
  `srcObject`. The newest picture goes to the compositor as it arrives (I420
  as three textures converted by the YUV shader,
  `CoordinatedPlatformLayerBufferVideoFrameHaiku`).
- `AudioMediaStreamTrackRendererHaiku`: each audio track plays through a
  BSoundPlayer of its own, after a short FIFO that drops late samples.

### WebRTC glue (`platform/mediastream/libwebrtc/haiku`)

The provider (`LibWebRTCProviderHaiku`) and the incoming and outgoing audio
and video sources. Outgoing audio goes to libwebrtc as 10 ms chunks of 16-bit
samples at the capture rate; libwebrtc resamples. Sockets live in the network
process (`NetworkRTCProvider`, as on GTK).

Host candidates are hidden behind mDNS names on air/OS (29 October), as in
other browsers: a page sees `<uuid>.local` instead of the computer's address.
air/OS answers for such names (mdns_server, `.local` names in
`getaddrinfo()`); `MDNSResponderHaiku.h` checks once per process that the
responder is there. The network process registers each name for its IPv4
address with mdns_server (`NetworkMDNSRegister`, on a queue of its own) and
withdraws it when the document goes away or the web process disconnects; an
IPv6 host candidate gets a name that is not registered, as on Cocoa.
`DNSResolveQueueCurl`, an empty stub on Haiku before, now resolves names with
`getaddrinfo()` on a thread, which is how another peer's `.local` names (and
STUN/TURN host names) resolve; the network process skips the `::` answer it
gave its own names without an IPv6 route (libwebrtc preferred it and ICE
failed after 15 s). On stock Haiku, or with `SUMMIT_WEBRTC_MDNS=0`,
candidate filtering stays off and pages see the default route's address, as
before. Laptop: two peer connections in a page and two tabs in separate web
processes connected over `.local` candidates and delivered their messages;
a query from another machine on the network got the address while the page
was open and no answer after it left. Not tried: a call between two
machines, TURN relays (no longer turned off now that mDNS is on).

### MediaRecorder

`MediaRecorderPrivateHaiku`: WebM with VP8 (default) or VP9 and Opus,
encoded on a work queue of its own (libvpx, Opus) and muxed as it goes
(libwebm). Audio is resampled to 48 kHz stereo. The video track carries the
stream's nominal frame rate, as Chrome writes it: a live file has no
duration or index, and Haiku's FFmpeg reader, which counts frames, otherwise
takes the timestamps' unit (a thousand a second) as the rate.

Windows has the same recorder (#878, `engine/windows/recorder.patch`), with
libvpx, Opus and libwebm's muxer from libwebrtc's tree (BSD licences; libwebm
is the only one that was not in the Windows build before). Only MP4 differs:

- H.264 and AAC come from Windows' own encoders, two Media Foundation
  transforms (`engine/windows/platform/RecorderEncodersWin.cpp`). Summit ships
  no encoder for them. Editions of Windows without media features (N) have
  neither until the Media Feature Pack is installed, and `isTypeSupported()`
  then says no to MP4 video and to AAC.
- MP4 has AAC (`mp4a.40.2`) unless the page asks for Opus. `avc1` strings for
  baseline, main and high are written in the profile asked for; others are
  refused. H.264 or AV1 in WebM is not offered.
- The software encoder is used, not a graphics card's. Without its low latency
  mode it holds back at most 8 pictures and took about two thirds of the time
  (300 pictures of 1280x720: 4.6 s against 6.7 s on a busy virtual machine).
  So a time slice of a picture that changes once a second can be empty; the
  pictures are in a later one, or in the last.
- Pictures beyond 4096x2304 are recorded smaller, and those below 48 pixels
  larger: the encoder's limits.

`RecorderEncodersTest.exe OUT [WIDTH HEIGHT PROFILE]`, built with the app, runs
both encoders alone and writes `OUT.h264` and `OUT.aac`. Its AAC started at the
first sample when decoded with FFmpeg, so the file has no edit list.

### Web Audio

- `AudioDestinationHaiku`: a BSoundPlayer at the system mixer's rate.
- `FFTFrameHaiku`: PFFFT from the libwebrtc tree (the stub asserted on every
  analyser, convolver and panner).
- `decodeAudioData`: PCM WAV directly, everything else through the Media
  Kit (`AudioFileReaderHaiku`).
- PannerNode's HRTF responses are built into the library.
- `MediaStreamAudioSourceNode` and `MediaStreamAudioDestinationNode` work
  with streams (`MediaStreamTrackAudioSourceProviderHaiku`). The source
  node reads from a short FIFO the stream fills. A sound card's input
  delivers 2048 frames at a time (43 ms at 48 kHz) while the audio thread
  pulls a few milliseconds at a time, so reading starts, and starts again
  after running dry, only once the largest delivery seen and 15 ms more are
  waiting; reading as samples trickled in played a gap before deliveries.
  The audio thread waits for the FIFO's lock (the capture thread holds it
  for one copy) rather than playing a quantum of silence.
- Web Audio runs at the system mixer's rate, 192 kHz on the laptop: four
  times the work per second of 48 kHz for every node, and 2.7 ms sound
  player buffers.

## Permissions (engine and Summit)

`decidePolicyForUserMediaPermissionRequest` (UIProcess/haiku/WebView.cpp)
goes through `SitePermissionsHaiku::requestMedia`:

- Camera and microphone are decided for the site in the address bar and can
  be remembered (Block / Allow), like notifications and location. A request
  for both is one question ("camera-microphone"), saved as both.
- A screen is asked for every time. The request lists the screens; Summit
  shows a picker and answers with the one chosen
  (`BWebKitContext::RespondToMediaPermissionRequest`).
- Tabs that use the camera, microphone or a screen get a red dot
  (`capturingCamera`, `capturingMicrophone`, `capturingScreen` in
  `B_WEBKIT_STATE_CHANGED`).

`getUserMedia` needs a secure context (https, localhost, file:);
`SUMMIT_INSECURE_MEDIA_CAPTURE=1` allows plain http for testing.

## Testing

`tools/bench/pages/rtc-selftest.html` checks the html5test features, Web Audio
(an oscillator into an analyser), a canvas stream played locally, recorded
and played back, and a two-peer loopback with video, audio and a data
channel, again with H.264 when both directions offer it. It needs no camera;
`?camera=1` (with `&size=1280x720`, `&mic=USB`) and `?screen=1` add the real
devices. The title ends as `rtc selftest: N/M`. Sharing a screen needs a user
gesture: the page waits for its Share screen button, or for
`rtcShareScreen()` evaluated in the Developer Tools console (with
`SUMMIT_ENABLE_INPUT_SYNTHESIS=1`, `summitctl devtools-do evaluate`).
`summitctl permission allow|block|notnow [N]` answers the open permission
prompt (N: the screen or window to share).

Calls between machines: `python3 tools/bench/rtc-signal.py 8765` on any host,
then `http://HOST:8765/rtc-call.html?role=a&room=R` on one machine and
`role=b` on the other (`&camera=1`, `&codec=H264`, `&sendvideo=0`); each side
posts its outcome to the server (`GET /signal/R/result-a`). Results on 5
October 2026: the X399 (C920) and the Raspberry Pi call each other with VP8
both ways, or H.264 from the X399's OpenH264 to the Pi's FFmpeg (the Pi
receiving only: it has no encoder, and a send-and-receive line offers only
codecs both directions have); Summit calls Chromium (VP8 and VP9).

## Windows (#606)

Summit for Windows builds the same pieces into WebKit2.dll
(`engine/windows/webrtc.patch` turns on `ENABLE_MEDIA_STREAM`,
`ENABLE_WEB_RTC` and `USE_LIBWEBRTC`; the sources are listed in
`engine/windows/platform/MediaStream.cmake` and `MediaStreamWebKit.cmake`).
What is shared with air/OS: the video frames, the stream player (painted,
as Windows has no coordinated graphics), the libwebrtc provider and
sources, voice processing (AEC3) and the Web Audio stream source. What is
Windows' own, in `engine/windows/platform`:

- `CaptureWin.cpp`: cameras through Media Foundation (`MFEnumDeviceSources`,
  an asynchronous source reader; NV12, YUY2, I420 and RGB pictures become
  I420 with libyuv, other formats are converted to NV12 by the reader), the
  microphone through WASAPI in shared mode (float, the endpoint's rate, at
  most two channels), screens and windows through GDI (`BitBlt` of a monitor,
  `PrintWindow` of a window, with the cursor drawn in). Device changes come
  from `IMMNotificationClient` and camera interface notifications
  (`CM_Register_Notification`). As on air/OS, all the sources of one camera
  or microphone in a web process share one device. Errors become the
  page's: Windows' privacy settings (`E_ACCESSDENIED`) a `NotAllowedError`,
  a device in use by another program a `NotReadableError`.
  `SUMMIT_TEST_CAMERA=1` adds "Summit test camera" (moving colour bars) for
  machines without one; `SUMMIT_CAPTURE_TRACE=1` logs capture failures.
  A device another program holds is still offered while WebCore picks one
  for the request, so the page gets `NotReadableError`, not `NotFoundError`.
- `AudioMediaStreamTrackRendererWin.cpp`: each audio track plays through an
  XAudio2 voice of its own, after a FIFO of at most 0.25 s, and feeds the
  echo canceller what it plays.
- `LibWebRTCCodecsWin.cpp`: libwebrtc's built-in VP8 and VP9 (libvpx).
- `CaptureAPIWin.cpp`: `WKSummitStopMediaCapture`, the front end's Stop.
- `StderrFileWin.cpp`: `SUMMIT_STDERR_DIR=<folder>` writes each Summit and
  WebKit process's standard error to `<folder>\<program>-<pid>.log`, so
  `WEBKIT_DEBUG=WebRTC,Network` logs can be read (Windows GUI processes
  have no standard error otherwise). Release builds read the channels from
  `WEBKIT_DEBUG`, as on air/OS (`LoggingWin.cpp` in WebCore and WebKit,
  `#if USE(SUMMIT)`); upstream reads them only in debug builds.
- libwebrtc itself builds with `WEBRTC_WIN` (its Windows socket server,
  `bcrypt` and `crypt32`); the network process lists interfaces with
  `GetAdaptersAddresses`. WebKit's libwebrtc refuses a socket whose
  descriptor is not below `FD_SETSIZE`; a Windows `SOCKET` is a handle and
  the socket server waits with `WSAEventSelect`, so Windows skips that
  check (without it no UDP or TCP socket was ever made, and pages only had
  TCP "active" candidates).

The front end (`windows/Capture.cpp`) asks with a dialog: the site, Allow or
Don't Allow, and Remember for this site (saved like air/OS's and Linux's
answers in the profile's site permissions, `camera` and `microphone`). A
private window uses a saved "no", asks again instead of using a saved
"yes", and keeps nothing; Tor windows have no WebRTC, cameras, microphones
or screen sharing. If Windows' privacy settings keep desktop apps from the
camera or microphone, Summit says so and offers to open Windows Settings. A
screen or window is chosen in a dialog every time. While a page captures,
its tab has a dot and the window a notice with a Stop button (sharing first,
then the camera and microphone); the toolbar menu's **Forget camera and
microphone choice for this site** revokes a saved answer and stops the
site's camera and microphone.

The network process sends the web process the list of networks it found.
Upstream WebKit (at d36e87a2) sent an empty list from
`NetworkRTCSharedMonitor` (it sorted a copy and sent a member that was never
filled); Summit sends the sorted list (`#if USE(SUMMIT)`). Every port but
Cocoa's gets its list this way. air/OS still had candidates without it,
because libwebrtc falls back to the default route when the list is empty;
Windows had none.

Names (#846, #808). `DNSResolveQueueCurl` was an empty stub on Windows too: a
STUN or TURN server given by name was never looked up, and gathering never
ended. It now asks `getaddrinfo()` on a thread, as air/OS does, and always
answers: a name that does not exist ends gathering at once, one whose name
server is silent after Windows' own 12 seconds. The page gets no
`icecandidateerror` event then: WebKit only sends it for a server address it does
not allow, on every platform.
Host candidates' names:

- The network process keeps the `.local` names of every web process it serves,
  so tabs of different processes reach each other without the network.
- `getaddrinfo()` asks the network for the names of other computers (multicast
  DNS), so Summit reaches a peer there that answers for its own.
- For an IPv4 host candidate, the network process joins the multicast group
  on that interface. It answers single questions for active, random
  `<uuid>.local` names from peers on the same subnet. It sends no list of
  names. The reply socket is bound to the candidate address so the reply stays
  on that interface. Removing its last registration closes both sockets.
  See [MDNSResponderWin.h](../engine/windows/platform/MDNSResponderWin.h).
- Windows may ask for firewall access on first use. Summit adds no firewall
  rules. If incoming questions are blocked, same-browser resolution still
  works. A peer on another computer may need a public address or relay.

[The data channel test](../tests/windows/pair.html) connects two tabs. For
two computers, transfer the offer and answer using the text areas on the
page. Run with no camera or microphone permission. The page checks candidate
events, session descriptions and connection statistics for exposed addresses.
Both pages should receive a message without STUN or TURN. On a computer
connected to two networks, check that only the network of the candidate
carries its multicast answer.

On two Windows 11 guests with a shared IPv4 network and separate NAT
adapters, the 0.1.868.1 engine connected two tabs. Across guests, both
sent queries and neither answered. With the responder and Windows firewall
access allowed, both guests received the message in two runs. Each page
reported four masked host candidates. Only the shared network carried
replies. Closing the last test tab released both sockets while Summit
remained open. The two-tab test passed with this engine too.

With a proxy (Preferences > Network, or Windows' own) WebRTC does what it does
on air/OS (#339): no UDP, no lookup on this computer, and TURN over TCP or TLS
through the proxy, which gets the relay's name. Hosts on the proxy's exception
list are reached directly. Windows has no secure DNS setting that a lookup would
have to follow. Tor windows have no WebRTC at all.

Two changes in libwebrtc let gathering end behind a proxy: a UDP port whose
socket is refused is finished even without a STUN server (it stayed in progress
for good), and a TURN server over UDP whose name was not found fails at once
instead of after 40 seconds. air/OS has the same two waits still.

Windows calls use VP8 or VP9. Windows still lacks H.264 for calls,
IPv6 multicast answers, system or tab audio with a shared screen, and a choice
of camera or microphone in the permission dialog.

Checked on 19 December 2026 in a Windows 11 virtual machine (6 CPUs, no
camera: `SUMMIT_TEST_CAMERA=1` and the VM's "Line In" microphone), with
`tools/bench/pages/capture-check.html` and `rtc-call.html`:

- A call with Microsoft Edge on the same machine (Edge with Chromium's fake
  camera and microphone): the data channel echoed both ways, Opus audio and
  VP8 640x480 video went both ways (Summit received about 21 frames a
  second, Edge 30), round trip 2 ms. Summit used 108.5 % of one CPU
  during the call (web process 84.5 %, a virtual machine without a GPU),
  and 0.6 % 15 s after the tab was closed. Windows then shows the
  microphone released.
- Host candidates: two UDP and two TCP, with `.local` names until the page
  has camera or microphone access, then the real address.
- Devices listed without labels before an answer and with them after; a
  microphone disabled or enabled in Windows ends the track and fires
  `devicechange`.
- Allow, Don't Allow (remembered: `NotAllowedError` without asking again),
  Forget (asks again), a private window (no Remember), a Tor window (no
  `mediaDevices` or `RTCPeerConnection`), Windows' privacy setting off for
  desktop apps (`NotAllowedError` with an offer to open Settings), no
  camera (`NotFoundError`), a microphone another program holds
  exclusively (`NotReadableError`).
- The notice and the tab's dot while capturing, Stop ending the tracks;
  a chosen screen (1280x800) or window shared, with its own notice and
  Stop.

Not checked: a real meeting site.

## Not done yet

- Not yet tried in a real Zoom or Teams meeting (they need accounts or
  meetings to join); Summit presents itself as Safari, which both support.
  Teams' device check, its meeting launcher and Microsoft's calling library
  were tried on 20 October 2026 ([teams-camera.md](teams-camera.md)).
