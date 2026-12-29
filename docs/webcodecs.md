# WebCodecs (#112)

`VideoEncoder`, `VideoDecoder`, `VideoFrame` and `EncodedVideoChunk` work on
the codecs Summit's WebRTC already uses:

| Codec | Decode | Encode |
| --- | --- | --- |
| VP8 (`vp8`) | libvpx | libvpx |
| VP9 profile 0/2 (`vp09.00…`, `vp09.02…`) | libvpx | libvpx |
| H.264 (`avc1…`, `avc3…`) | FFmpeg, when the system has it | OpenH264, when the system has it (Constrained Baseline/Main) |

`isConfigSupported()` says what this computer can do: a codec whose library
is missing fails to be created. H.264 comes in both WebCodecs formats:
`avc` (length-prefixed units, with the parameter sets in the avcC
`description`, which the encoder's first output carries) and `annexb`. Each
encoder and decoder runs on its own work queue in the web process.

Linux and Android use GStreamer's encoders and decoders instead of those in
the table, and Linux also encodes AV1. The frames of a video that is still
in the graphics card's memory are copied out before they are encoded, with
the size, colours and time they had. If a picture cannot be read twice in a
row, the encoder reports an error instead of leaving it out silently.

Audio: `AudioData` (kept in the page's sample format, converted on
`copyTo`); Opus through libopus (`AudioEncoder` mono or stereo, 2.5–60 ms
packets, the OpusHead as `description`; `AudioDecoder` giving `f32`
samples), at libopus's rates (8, 12, 16, 24, 48 kHz) and at other rates
that are whole hundreds of hertz (44.1 kHz above all): encoding resamples
to 48 kHz in 10 ms pieces (libwebrtc's `PushResampler`), decoding gives
48 kHz audio. AAC (`mp4a.40.2`, `.5`, `.29`) and MP3 are decoded through
FFmpeg when the system has it, loaded as WebRTC's H.264 decoder loads it:
AAC chunks with an `AudioSpecificConfig` description get ADTS headers made
from it (FFmpeg's AAC decoder then needs no extradata), and without one they
are taken as ADTS. AAC LC (`mp4a.40.2`) and MP3 are encoded through
FFmpeg too (its own AAC encoder and LAME), with FFmpeg 6 or 8 (libavcodec
60 or 62): the codec context is set up with AVOptions, except its sample
format (no AVOption sets it), which like the two `AVFrame` fields past the
prefix the decoders use (`ch_layout`, `sample_rate`) is written at those
versions' offsets, so other versions report unsupported. The offsets came
from FFmpeg 6.1's and 8.0's headers and were checked against the X399's
libraries (both encoders open with 1024/1152-sample frames and encode). AAC gives raw
frames with an `AudioSpecificConfig` as `description`, or ADTS frames with
`aac: { format: "adts" }` (table rates, up to 7 channels); after `flush()`
the next frame starts a new encoder. HE-AAC (`mp4a.40.5`) and HE-AAC v2
(`mp4a.40.29`, stereo) are encoded by Fraunhofer's FDK (`libfdk_aac`) when
FFmpeg has it, from 16-bit samples: raw frames with FFmpeg's global header
flag, the encoder's AudioSpecificConfig (explicit SBR signalling) as the
description, or FDK's own ADTS frames.

PCM (`pcm-u8`, `-s16`, `-s24`, `-s32`, `-f32`, `alaw`, `ulaw`) is decoded and
encoded in the engine (G.711 as ITU-T's reference expands and compresses
it; 24-bit decodes to 32-bit AudioData). FLAC and Vorbis are decoded
through FFmpeg with the description (FLAC's `fLaC` and metadata blocks,
Vorbis's three Xiph-laced headers) as the codec context's extradata, at
FFmpeg 6's and 8's offsets. They are encoded through FFmpeg too (its FLAC
encoder, from 16-bit samples, and libvorbis): the description is read from
the encoder's extradata (FLAC's STREAMINFO given a `fLaC` start and block
header; Vorbis's headers as they are), and `flac: { compressLevel }` sets
FFmpeg's compression level.

AV1 (`av01.*`, through dav1d) and HEVC (`hev1.*`/`hvc1.*`, FFmpeg's
decoder, `hvcC` descriptions turned into Annex B as `avcC` ones are) are
decoded through FFmpeg, by the same decoder H.264 uses (named for each;
neither is offered to WebRTC). WebKit's `WebCodecsAV1Enabled` and
`WebCodecsHEVCEnabled` are on for Haiku. They are not encoded.

Hardware decoding (30 October, #115): where a named hardware add-on takes
the stream, as the media players use them (`MediaDecoderSelectionHaiku`:
AMD's `amduvd` for H.264, HEVC and, where the add-on has them, VP9 and AV1;
NVDEC for HEVC), `VideoDecoder` decodes on it and gives NV12 frames (I420
from an add-on without NV12). The add-on pulls its chunks while it decodes,
so it runs on a thread of its own that waits for the page's chunks:
`decode()` settles when the add-on has taken the chunk (the page's
`decodeQueueSize` falls then), `flush()` when every picture is out (the
add-on is then reset for the next key frame). If the add-on refuses the
stream (a GPU without the codec) or fails on the way, the chunks since the
last key frame (up to 600) go to the software decoder, which carries on
without giving pictures already out again. Needed: `codedWidth` and
`codedHeight`, and for H.264/HEVC the `avcC`/`hvcC` description (the
add-ons read length-prefixed units; `annexb` stays in software).
`hardwareAcceleration: "prefer-software"` and `SUMMIT_WEBCODECS_HARDWARE=0`
keep everything in software; pictures always come at full size (no
`SUMMIT_VIDEO_HALF`).

On arm64 (the Raspberry Pi's and the Cubie's add-ons, not tried with it)
this is off unless `SUMMIT_WEBCODECS_HARDWARE=1`, and an add-on that gives
only RGB (the Cubie's, by default) is left for software.

Not yet: AV1 and HEVC encoding (the system FFmpeg has no encoder for
either), hardware encoders, and hardware decoding on arm64 by default.

H.264 with B-frames: libavcodec gives pictures in presentation order,
holding B-frames back until their references are decoded. The decoder used
to label each picture with the chunk just sent in, so a B-frame stream's
pictures carried decode-order timestamps (the W3C audio/video player then
stuck on one frame); each picture now keeps its own chunk's label (the pts
libavcodec carries through), and `flush()` drains the pictures still held
back (an empty image to the WebRTC decoder).

## How

`WebCore/platform/mediastream/libwebrtc/haiku/WebCodecsHaiku.cpp`:
`createLibWebRTCVideoDecoderHaiku`/`createLibWebRTCVideoEncoderHaiku` (from
`VideoDecoder::createLocalDecoder`/`VideoEncoder::createLocalEncoder`) map
the codec string to an `SdpVideoFormat` and create libwebrtc's codec from
`createVideoDecoderFactoryHaiku`/`createVideoEncoderFactoryHaiku`; audio is
`WebCore/platform/audio/haiku/WebCodecsAudioHaiku.cpp`
(`PlatformRawAudioDataHaiku`, Opus). Pictures
cross with `videoFrameFromWebRTCBuffer`/`webRTCBufferFromVideoFrame`
(`LibWebRTCHaiku.cpp`, no copy for I420). Decoded pictures keep their
chunk's timestamp through the RTP timestamp. `ENABLE_WEB_CODECS` is on in
`OptionsHaiku.cmake` and in the released engines' cache
(`engine/arm64/rpi4-gl/init-cache-rtc.cmake`, which forces every option);
`WebCodecsVideoEnabled` defaults to true on Haiku.

## Fixture

`tests/fixtures/webcodecs.html`: encodes six coloured canvas frames with
each codec, decodes them and checks the middle pixel, and sends a second of
tone through Opus at 48 and 44.1 kHz; the JSON result is in `#result`.
`tests/fixtures/webcodecs-audio-files.html` decodes AAC (ADTS, and raw with
a description) and MP3 files made with ffmpeg (the page says how).

Verified on the X399 (24 Oct, wc112 build): VP8, VP9, H.264 `avc` (with
its avcC description) and H.264 `annexb` each encoded six canvas frames
(one key frame), decoded six pictures with the chunks' timestamps, and
`AudioEncoder` stayed hidden. That build tagged decoded pictures BT.709,
so colours came back shifted (red as 255/26/1); with BT.601, as the follow-up
makes the default, every colour came back within 3 of the source on both
VP8 and H.264. The main build (90a6581) matched all six colours with every
codec.

Audio verified on the X399 (25 Oct, wa112 build): a second of 440 Hz stereo
tone went through Opus as 50 packets with an OpusHead description and came
back as 48 000 `f32` frames with an RMS of 0.352 (0.354 expected). `AudioData`
copies in its own format are exact; interleaved `s16` converted correctly
to `f32` and `s16` planes and to `u8`, with frame offsets. AAC reports
unsupported, and so does Opus at 44.1 kHz (libopus runs at 8–48 kHz rates
only; there is no resampling yet).

AAC, MP3 and 44.1 kHz Opus verified on the X399 (25 Oct, wf112 build):
ffmpeg-made 0.25 s tone files decoded to 13 312 AAC frames (both as ADTS
and as raw frames with an AudioSpecificConfig) and 13 824 MP3 frames, with
RMS 0.059 and 0.055, the same sample counts and levels ffmpeg's own decoder
gives; a second of 44.1 kHz tone went through Opus as 50 packets and came
back as 48 000 frames at 48 kHz with RMS 0.352.

AAC and MP3 encoding verified on the X399 (25 Oct, ac112 build, FFmpeg 8
libraries): a second of 440 Hz tone went through `AudioEncoder` and back
through `AudioDecoder` as AAC at 48 kHz with a description (48 chunks, RMS
0.349), AAC ADTS at 44.1 kHz (45 chunks, 0.345) and MP3 at 44.1 kHz (40
chunks, 0.329: LAME pads with silence); the tone's RMS is 0.354.

## W3C samples

The [WebCodecs samples](https://w3c.github.io/webcodecs/samples/) on the
X399 (25 Oct, ac112 build): *Video Decoding and Display* decoded all frames
of its 1280×720 MP4 as H.264 (295 fps), VP8 (349 fps) and VP9 (453 fps) and
drew them to the canvas. *Audio Video Player* needs cross-origin isolation:
from github.io (no COOP/COEP headers) it cannot run in any browser, and
served from `localhost` with the headers (`node server.js`, or a small
Python server) it stopped at "Loading…" because `SharedArrayBuffer` was
missing although the page was `crossOriginIsolated`. The engine turned on
JSC's `useSharedArrayBuffer` for cross-origin isolated web processes only
on GTK and WPE; Haiku now does too (`WebProcess.cpp`).

*Encode and Decode in a Worker* needs Chrome's `MediaStreamTrackProcessor`
and `MediaStreamTrackGenerator` in the window, which WebKit (Safari too)
does not have; WebKit's mediacapture-transform is worker-only
(`MediaStreamTrackProcessor` and `VideoTrackGenerator` in dedicated workers).
That was off outside Cocoa (`MediaStreamTrackProcessingEnabled`); it is on
for Haiku now, for video-effect pipelines that read camera frames in a
worker (backgrounds, #126). Test page: `tests/fixtures/track-processor.html`.

Verified on the X399 (25 Oct, sab112 build): the *Audio Video Player*
sample, served from `localhost` with COOP/COEP, plays Big Buck Bunny's H.264
video in step with its AAC audio (the picture advanced between screenshots
2 s apart); `tests/fixtures/track-processor.html` read 90 frames (320×240
BGRA, 28 fps) from a canvas track in a worker and played them back through
a `VideoTrackGenerator` (the X399 had no camera then); the fixture's
VP8/VP9/H.264 round trips still decoded exactly 6 frames each after
`flush()`.

PCM, FLAC and Vorbis verified on the X399 (25 Oct, pcm112 build): `pcm-u8`,
`-s16`, `-s24`, `-s32`, `-f32` (48 kHz) and `alaw`/`ulaw` (8 kHz) each took a
second of tone through `AudioEncoder` and back (100 chunks, RMS 0.353–0.355
against 0.354); a quarter second of FLAC (3 frames, 12000 samples, `s16`)
and Ogg Vorbis (14 packets, `f32-planar`) decoded without errors at the
same loudness as the AAC and MP3 files.

FLAC and Vorbis encoding verified on the X399 (25 Oct, fv112 build): a
second of tone at 48 kHz through `AudioEncoder` and back came out as 11 FLAC
chunks (48000 frames, `s16`, RMS 0.354: lossless at 16 bits) and 49 Vorbis
chunks (RMS 0.354), each decoder configured with the encoder's description.

AV1 and HEVC verified on the X399 (25 Oct, av112 build): the *Video
Decoding and Display* sample decoded its whole 1280×720 video as AV1
(`av01.0.05M.08`, 314 fps) and HEVC (`hvc1.1.6.L93.90`, 312 fps), the last
pictures drawn as H.264's were (about 390 colours in a 64×36 copy).

HE-AAC encoding verified on the X399 (25 Oct, he112 build, FFmpeg 8 with
FDK): a second of 48 kHz tone round-tripped as HE-AAC (26 chunks of 2048
samples, RMS 0.333), HE-AAC v2 (27 chunks, 0.326) and HE-AAC in ADTS (26
chunks, 0.333); the lower RMS is the encoder's priming delay.

## Windows (#607)

The Windows build has WebCodecs too (`ENABLE_WEB_CODECS` in
`tools/windows/build-engine.sh`). Decoders use the FFmpeg 9.1 DLLs that media
playback uses. Those DLLs contain no encoders, so the encoders come from
Windows and from the static libraries already in the build:

| Codec | Decode | Encode |
| --- | --- | --- |
| H.264 (`avc1…`, `avc3…`; `avc` and `annexb`) | FFmpeg; D3D11VA or NVDEC for 1280×720 and up | Media Foundation's H.264 encoder (synchronous, local MFTs: Microsoft's software encoder) |
| HEVC Main and Main 10 (`hev1…`, `hvc1…`) | FFmpeg; hardware for 1280×720 and up | – |
| VP8 (`vp8`) | FFmpeg | – |
| VP9 profile 0 (`vp09.00…`) | FFmpeg; hardware for 1280×720 and up | – |
| AV1 (`av01…`) | dav1d through FFmpeg; hardware for 1280×720 and up | libaom, main profile 8-bit (`av01.0.*.08`), real-time speed 10 |
| Opus | libopus | libopus |
| AAC LC, HE-AAC, HE-AAC v2 | FFmpeg | – |
| MP3 | FFmpeg's fixed-point decoder (`mp3`) | – |
| FLAC, Vorbis | FFmpeg | – |
| PCM, A-law, μ-law | in the engine | in the engine |

`isConfigSupported()` reports exactly these. HEVC, VP8 and VP9 encoding are
not offered, because no encoder for them is in the build. Windows' own HEVC
and VP9 MFTs depend on the hardware and on Store extensions, so they are not
used. `hardwareAcceleration: "prefer-software"` keeps decoding in software.
For pictures smaller than 1280×720, software is used anyway, because
opening a device costs more than decoding them. Hardware pictures come as
NV12 without a copy, and software ones as I420. Other software formats,
such as 10-bit, are converted to I420.

The code is in `engine/windows/platform/WebCodecsVideoWin.cpp`:
- The decoder is the `SummitMedia::Decoder` that media playback uses.
- The H.264 encoder takes NV12 input with constant bit rate. With `avc`, its
  first output carries an avcC description.
- The AV1 encoder uses libaom's real-time mode: row multithreading, tile
  columns at 640 and 1280 pixels wide, and key frames only when asked for.

Audio is `WebCodecsAudioHaiku.cpp`, with the FFmpeg entry points loaded from
the DLLs.

Frames drawn on a canvas were black on Windows: canvas 2D draws in the GPU
process, and drawing a `VideoFrame` there worked only on Cocoa. Summit now
draws the frame's image instead (`RemoteGraphicsContextProxy::drawVideoFrame`,
and `DisplayListRecorderImpl` for recorded lists).

Verified on 0.1.9402.1 (18 December) on the Windows 11 guest (8 vCPUs, P4)
and the Windows 10 guest (4 vCPUs, no GPU):
- **`tests/fixtures/webcodecs.html` round trip.** H.264 `avc`, H.264
  `annexb` and AV1 each encoded six canvas frames (one key frame) and decoded
  them with the chunks' timestamps. All six colours came back within 5 of the
  source on both guests.
- **Opus.** 48 and 44.1 kHz went through as 50 packets, RMS 0.352.
- **PCM, A-law and μ-law.** RMS 0.353–0.355.
- **`tests/fixtures/webcodecs-audio-files.html`.** Every file decoded with
  the same sample counts and levels as on the X399: AAC ADTS and raw
  (13,312 frames, RMS 0.059), MP3 (13,824 frames, 0.055), FLAC (12,000
  frames, `s16`, 0.062) and Vorbis (12,864 frames, 0.061).

`tests/fixtures/webcodecs-decode.html` decodes ffmpeg-made streams. The page
lists the commands. On both guests, every stream gave all its pictures. The
middle pixel of the SMPTE bars came back as 0/188/6, and 0/191/6 for Main 10
(75% green is about 0/191/0). VP8 gave 13/221/6, because VP8 carries no
colour space and is shown as BT.601. Pictures per second:

| Stream | Windows 11, software | Windows 11, hardware | Windows 10, software |
| --- | ---: | ---: | ---: |
| H.264 720p | 381 | 219 (NV12) | 317 |
| HEVC 720p | 923 | 558 (NV12) | 619 |
| HEVC Main 10 1080p | 113 | 109 (I420) | 123 |
| VP8 720p | 1,935 | – | 1,446 |
| VP9 720p | 1,967 | 433 (NV12) | 1,429 |
| AV1 720p | 1,143 | 945 | 795 |
| H.264 4K | 80 | 104 (NV12) | 95 |

On Windows 11 the P4 decoded H.264, HEVC and VP9 (NV12 out). Main 10 and AV1
fell back to software. On these small streams, the device round trip makes
hardware slower than software, except at 4K. Windows 10 has no GPU, so its
`prefer-hardware` runs were software too.

`tests/fixtures/webcodecs-encode-bench.html` encodes 90 canvas frames as fast
as it can (4 Mbit/s requested, key frames asked for at frames 0 and 60):

| Configuration | Windows 11 (fps, kbit/s) | Windows 10 (fps, kbit/s) |
| --- | --- | --- |
| H.264 High 720p | 206, 2,514 | 77, 3,532 |
| H.264 High 1080p | 99, 3,248 | 68, 4,056 |
| H.264 Baseline 720p, `realtime` | 222, 3,251 | 93, 3,801 |
| AV1 720p, `realtime` | 38, 3,507 | 26, 3,507 |
| AV1 360p, `realtime` | 69, 2,918 | 71, 2,918 |

Media Foundation's encoder adds a key frame of its own: three key frames for
two requested.

Memory and release: the 4K H.264 stream was decoded in software 30 more times
in one page.
- Windows 11, 80–114 fps: the web process stayed at 407–432 MiB private
  while decoding, with no growth from repeat to repeat. It fell to 160 MiB
  when the page finished and to 149 MiB 15 s later.
- Windows 10, 87–123 fps: 486 MiB while decoding, then 128 and 114 MiB.
- The GPU and network processes did not change on either guest.
