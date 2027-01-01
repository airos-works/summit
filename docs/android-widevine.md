# Protected video on Android (Widevine)

Streaming services encrypt their video and ask the browser for a content
decryption module. Android has one: Widevine, behind
[MediaDrm](https://developer.android.com/reference/android/media/MediaDrm).
Summit uses it through WebKit's Encrypted Media Extensions. It neither
downloads nor contains a Widevine module, key or certificate.

## What pages get

- Key system `com.widevine.alpha` at robustness `SW_SECURE_CRYPTO` (Widevine
  L3), the only one there is. On a phone whose default is L1, Summit asks for
  L3 for its own MediaDrm object; the phone's setting stays. `SW_SECURE_DECODE`
  and the `HW_SECURE_*` levels are refused, so services that insist on them for
  HD give a lower resolution or nothing.
- Fragmented MP4 with the schemes `cenc` and `cbcs`, and WebM with its own
  encryption (`cenc`), through Media Source Extensions, with or without a clear
  lead:

  | Track | MP4 | WebM |
  | --- | --- | --- |
  | Sound | AAC-LC, HE-AAC, HE-AAC v2, FLAC, Opus, up to eight channels | Opus |
  | Video | H.264; HEVC Main, VP9 profile 0 and 8-bit AV1 where Android has a decoder | VP8; VP9 profile 0 and 8-bit AV1 where Android has a decoder |

  10-bit and HDR video and Dolby sound are not offered.
- Initialization data of the types `cenc` (a PSSH box) and `webm` (a key ID).
- Temporary sessions with several keys, renewals and server certificates.
  Persistent licences (downloads for offline use) are refused.
- `distinctiveIdentifier` and `persistentState` are always `required`, as in
  Chrome for Android: a site that allows neither is refused.

A player may ask for access again when changing tracks. With a
`keySystemConfiguration`, `navigator.mediaCapabilities.decodingInfo()` checks
both the codec and Widevine. A supported result includes a
`MediaKeySystemAccess` the player can use to create keys. Unsupported
combinations return `supported: false` and `keySystemAccess: null`.

Whether a service plays also depends on the service, which chooses the browsers
it serves.

## Asking the user

Both `requestMediaKeySystemAccess()` and `decodingInfo()` answer without a
question. Many sites check support even when they play nothing protected.
The first call to `createMediaKeys()` asks "SITE wants to play protected video
and audio", and says
that the site can recognize the browser by the certificate until its data is
cleared.

It is a site permission like the others. The answer is kept always unless
another time is chosen; private tabs forget it with the last of them. After
Block, `createMediaKeys()` fails with `NotSupportedError`.

Clear Key is refused: the engine has no decryption for it on Android.

**Before Allow** a site learns that there is Widevine at `SW_SECURE_CRYPTO`,
and which of the codecs above Android can decode, which `canPlayType()` tells
too. It doesn't learn whether the phone has L1, because Summit always answers
for L3. Nothing is stored, no MediaDrm object is made and nothing is sent.

**After Allow** a licence request holds a certificate of the device, encrypted
for the licence server. Summit gives MediaDrm a random value for each site as
its `origin`, so two sites get different certificates, and turns on its privacy
mode. The value is WebKit's salt for the site and its top page. Private tabs
have their own, which ends with the last of them, and clearing the site's data
makes a new one. Android itself keeps the old certificates, under values that
nobody has any more. Without the value there is no Widevine, because Android
would then show every site the same certificate. Getting the first certificate
for a site contacts Google's provisioning server.

Android keeps the certificates for each app as well, and the NDK reads the
app's name from `/proc/self/cmdline`. In a web process that is the process's
name, with its number, so a site would get another certificate in each process
and a service would count one phone as several. `AppNameScope` in
`CDMAndroid.cpp` ends the name before the colon while the MediaDrm object is
made.

**Tor tabs** answer as a browser without encrypted media: there is no
`navigator.requestMediaKeySystemAccess`.

**Isolated web processes** (`SUMMIT_ISOLATED_RENDERER`) reach neither MediaDrm
nor MediaCodec. Widevine is reported as unsupported there.

## How it works

`CDMAndroid.cpp` (engine) makes the key system, its sessions and their
MediaDrm objects. `WidevineDecoderAndroid.cpp` has two GStreamer elements,
`summitwidevinevideo` and `summitwidevineaudio`, that take the demuxer's encrypted
samples with their key IDs, initialization vectors and subsamples, and give them
to a MediaCodec with the session's MediaCrypto. The decoder returns plain pictures
and sound, as L3 allows. The page gets `waitingforkey` when a key is missing,
and playback goes on when it comes. `WidevineCencAndroid.h` holds the checks of
sample and codec data that come from the page. `WidevineProvisioningSummit.cpp`
sends provisioning requests from the network process, so they take the tab's
proxy and DNS, to Google's server only, without cookies, the site's name or a
user agent.

The Android engine is built with `ENABLE_ENCRYPTED_MEDIA=ON`
(`tools/android/build-engine.sh`, which configures a build folder from before
again; that is a full build).

## Tests

- `tests/CoreTests.cpp`: the site permission.
- `tests/AndroidWidevineCencTests.cpp`: the checks of page data, without
  Android:

  ```sh
  c++ -std=c++20 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$SUMMIT_ENGINE_SOURCE/Source/WebCore/platform/graphics/gstreamer/eme" \
    tests/AndroidWidevineCencTests.cpp -o /tmp/summit-widevine-cenc
  /tmp/summit-widevine-cenc
  ```
- `WidevineTest.kt`: MediaDrm and a licence from Widevine's public test server,
  without the engine. It contacts Google and runs only when asked:

  ```sh
  adb shell am instrument -w -r -e widevine true \
    -e class works.airos.summit.browser.WidevineTest \
    works.airos.summit.browser.test/androidx.test.runner.AndroidJUnitRunner
  ```
- `tools/android/test-widevine.py`: a page in the installed app that plays
  encrypted files and reports. See its `--help`. It serves the page and the files on
  the loopback address and forwards the port with `adb reverse`; the licence
  requests go from the page to Widevine's public test server. Without `--file`
  it plays Shaka's public demo stream. Make other files with
  [Shaka Packager](https://shaka-project.github.io/shaka-packager/html/tutorials/widevine.html)
  and the test signer its documentation gives, with `--protection_scheme cenc`
  or `cbcs` and, for a clear start, `--clear_lead 4`.

  ```sh
  tools/android/test-widevine.py --allow --file video.mp4 'video/mp4; codecs="avc1.4d401e"' cenc
  ```

  A WebM file holds only the key ID, and the public test server gives no licence
  for that alone. `--pssh` hands the page the PSSH box that a player would take
  from the manifest. For MP4, test both an embedded PSSH and a PSSH
  supplied only in the manifest. For the latter, give Shaka Packager
  `--mp4_include_pssh_in_stream=false` and pass the base64 Widevine
  `cenc:pssh` value from the MPD to the page. The test fails if the MP4
  supplies initialization data of its own.

  ```sh
  tools/android/test-widevine.py --certificate --pssh "$PSSH" --file audio.mp4 'audio/mp4; codecs="flac"' cenc
  ```

  For one audio file, add `--capabilities` to check clear audio, invalid
  constraints and unsupported key systems, then ask for Widevine access
  twice through `decodingInfo()` and play with the second answer. Try both
  FLAC and AAC (`audio/mp4; codecs="mp4a.40.2"`).

  `--abort` calls `abort()` between two files of a kind, as
  dash.js does when it changes the quality.

For a site that refuses, `adb logcat -s GLib:I | grep Widevine` shows which
configurations were offered and refused, and the steps of a licence. The messages
hold fixed words only: no address, key, session, certificate or licence.

## What was checked

On 25 December 2026, in an x86_64 emulator with Android 16 and Widevine's
public test server:

- All codecs of the table, in both schemes for MP4; a clear lead; seeking; a
  server certificate; two sizes in one stream, also with `abort()` between
  them; MP4 sound with WebM video.
- Shaka Player 5.4 and dash.js 5.3 with Shaka's public Widevine stream: lower
  and higher quality and back, and seeking.
- A page that only probes, a hundred times and in a frame of another site: no
  question, no certificate, nothing stored (from the app's files and the log of
  Android's Widevine service; network packets were not recorded). Block, a new
  visit after Block, private tabs and Tor tabs.
- One certificate for a site over ten visits, a restart of Summit, killed web
  processes and two tabs at once; another one for another site and for each
  private session; a new one after Forget This Site and after Clear Browsing
  Data, for all time and for a time range that takes in the site.
- 130 visits in a row to a page that sets up protected media, over several
  starts and with two tabs at once. Before, a page was ended now and then: a
  web process that waited for its first page had been given another page's
  settings, with encrypted media off (`updateRemoteWorkerPreferencesSummit()`).

On 1 January 2027, on a Poco running Android 16 and an Android 16
x86_64 emulator, 12-second encrypted FLAC and AAC streams played to the end
with the PSSH supplied separately. Before the fix, both failed with a usable
key. Without an embedded PSSH, qtdemux leaves the protection system out of
the stream description. GStreamer skipped the decoders because they required
that field. They now accept its absence and still reject another system's ID.

On the Poco, Tidal played encrypted FLAC with audible sound. On the emulator,
FLAC and H.264 played together with the PSSH in the manifest (cbcs) and
embedded in the MP4 (cenc).

