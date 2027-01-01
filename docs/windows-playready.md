# Protected video on Windows: PlayReady (#1059)

Windows 10 and 11 include Microsoft's PlayReady in Media Foundation. Summit for
Windows uses that copy: it ships no DRM library, key or certificate of its own.
Widevine and FairPlay stay unavailable ([why](encrypted-media.md#windows-608)).
A service decides by itself which browsers it serves PlayReady to, so a site
that plays in Edge need not play in Summit.

## What a page gets

* `com.microsoft.playready` and `com.microsoft.playready.recommendation`,
  with temporary sessions, `cenc` initialization data and robustness `""`,
  `150` or `2000`. Hardware video (`3000`) is opt-in, as described below.
* H.264 and AAC in fragmented MP4 through Media Source, and HEVC where the
  graphics driver decodes it. Not VP9, AV1, WebM, or protected DASH and HLS
  addresses that Summit's own player opens.
* `org.w3.clearkey`, as on air/OS. Nobody is asked about it.
* `NotSupportedError` for every other key system. The first one a page asks
  for shows a notice above the page, unless the site may use PlayReady.

## Privacy

* **A question per site.** Asking whether PlayReady is there gets the same
  answer on every site and asks nobody, as many sites only look. When a page
  sets it up (`createMediaKeys()`), Summit asks "Allow SITE to play protected
  video and audio?". Nothing of PlayReady is loaded before a yes. The answer is
  the site's **Protected video and audio** permission in Preferences, under
  Sites. Private windows ask again and keep nothing.
* **An identity per site.** PlayReady's store is a folder of its own for each
  pair of top-level and player origins. Summit derives the identifier it gives
  Windows from WebKit's random salt for that pair. If two sites embed the same
  player, each gets its own store. Forgetting either origin or clearing its
  data removes the store and rotates the salt. If a page or the protected
  process still has files open, Summit marks the store and retries deletion
  for about six minutes and at the next start. WebKit keeps a separate salt
  for naming folders so it can still locate them after a clear. Sites never
  see that salt.
* **Private windows** use a temporary store that is deleted afterwards. What
  a web process left when it ended is deleted when the last private window
  closes, and at the next start.
* **Tor windows** expose no encrypted media APIs.
* **Proxies.** Summit refuses PlayReady setup without asking and displays a
  notice. This applies to manual settings, automatic scripts, environment
  variables and a separate proxy for private windows. When Windows is set
  to detect a proxy automatically, Summit checks for a script before asking
  and again before granting permission. Only a no-script result allows
  setup on that route. Discovery errors keep it blocked. The page fetches
  licences through Summit, but Windows can contact Microsoft directly the
  first time it sets up PlayReady for a site. Those connections bypass
  Summit's proxy.

## How it works

The web process keeps WebKit's Media Source parsing. When a page attaches
PlayReady keys and a track is encrypted, `ProtectedPlaybackWin` replaces
Summit's own decoder and renderers: it hands the encrypted samples to a Media
Foundation media engine with Windows' PlayReady module (`PlayReadyWin`), and
takes the clock from it. `CDMPlayReadyWin` connects the module to WebKit's EME.

Protected pictures can't be read back. Media Foundation gives only the handle
of a composition surface, so while a protected video is on a page:

1. the GPU process paints a transparent hole where the video is, and the page
   into a surface that keeps transparency (`ProtectedVideoWin`);
2. the browser process puts the video's surface under the page's, with
   DirectComposition (`ProtectedVideoHostWin`).

Subtitles, controls and everything else of the page stay above the video.
Pages without protected video are drawn as before.

**Limits.** `requestVideoFrameCallback()` runs only a few times a second. The hole follows the video's rectangle: a video that is rotated,
or in a group with an opacity or a filter, isn't shown correctly, and while
scrolling the picture can lag by a frame. Windows makes protected pictures
black in screenshots and recordings.

`ProtectedSamplesWin.h` converts the samples a page sends to the form Windows
wants. It is tested with random input (`tests/ProtectedSamplesTests.cpp`) and
is a target of the engine's fuzzing (`protected-samples`).

## Hardware video on Windows

On a device that supports [PlayReady hardware DRM](https://learn.microsoft.com/en-us/windows/uwp/audio-video-camera/hardware-drm),
start a new Summit process from Windows PowerShell. Use a separate
development instance if Summit is already open. The following checks the
Windows feature locally before enabling the option for that launch.

```powershell
$playReady = [Windows.Media.Protection.PlayReady.PlayReadyStatics,Windows.Media.Protection.PlayReady,ContentType=WindowsRuntime]
if (!$playReady::CheckSupportedHardware('HardwareDRM')) { throw 'Hardware DRM unavailable' }
$env:SUMMIT_PLAYREADY_HARDWARE = '1'
try { & C:\sw\run\Summit.exe } finally { Remove-Item Env:SUMMIT_PLAYREADY_HARDWARE }
```

The [hardware key system](https://learn.microsoft.com/en-us/playready/overview/key-system-strings)
is `com.microsoft.playready.recommendation.3000`. A site can also request
video robustness `3000` with `com.microsoft.playready.recommendation`.
Summit offers H.264 (`avc1`) in fragmented MP4 with CENC. Use a separate
licence at level 2000 for AAC. Hardware HEVC, CBCS and audio at level 3000
are outside this option. The GPU's ordinary video decoder and its
protected decoder can have different capabilities.

To check that distinction on the current Windows installation, run the
following in Windows PowerShell. These are system-wide PlayReady features.
For ordinary playback, use the D3D11 decoder configurations printed by
`DecoderBench.exe --adapters` and play a sample with the same profile and bit depth.

```powershell
$playReady = [Windows.Media.Protection.PlayReady.PlayReadyStatics,Windows.Media.Protection.PlayReady,ContentType=WindowsRuntime]
'HardwareDRM','HEVC','Aes128Cbc' | ForEach-Object { "$_ = $($playReady::CheckSupportedHardware($_))" }
```

With `HardwareDRM = True` and `HEVC = False`, try the H.264 CENC test below.
An ordinary HEVC decoder can work even when PlayReady cannot protect HEVC.

The capability check reads the launch option without starting PlayReady.
Only after the site's usual permission and proxy checks does Summit ask
Media Foundation for robustness 3000. If that fails, creating MediaKeys
fails. The hardware request never retries through the software module.
The service still chooses the DRM system, licence policy and output limits.

## Testing

`tools/windows/test-playready.py` serves a page that asks for access, plays
encrypted files through Media Source with keys from a licence server, seeks,
and reports each step; its `--help` has an example. Microsoft documents a
[public test server](https://learn.microsoft.com/en-us/playready/advanced/testservers/query-string-syntax)
whose address takes the content key and the security level. No guest without a
real graphics driver can play protected video: its display can't protect its
output (0xC0262500).

### Make a disposable test stream

Run these commands in a temporary directory with FFmpeg and Shaka Packager
on the path. Set `SUMMIT` to the checkout. The random key is for this
synthetic clip only. The test page sends it to Microsoft's public test
server in the licence URL. Never use production keys with this test.

```sh
ffmpeg -f lavfi -i testsrc2=s=640x360:r=24 -f lavfi -i sine=frequency=400:sample_rate=48000 \
  -t 12 -c:v libx264 -preset veryfast -profile:v main -level 3.0 -g 48 -bf 0 -c:a aac -ac 2 clear.mp4
kid=$(openssl rand -hex 16)
key=$(openssl rand -hex 16)
packager 'in=clear.mp4,stream=video,output=video.mp4' 'in=clear.mp4,stream=audio,output=audio.mp4' \
  --enable_raw_key_encryption --keys "label=:key_id=$kid:key=$key" \
  --protection_systems PlayReady --clear_lead 0 --segment_duration 2
content=$(printf '%s' "$key" | xxd -r -p | openssl base64 -A)
server=https://test.playready.microsoft.com/service/rightsmanager.asmx
python3 "$SUMMIT/tools/windows/test-playready.py" --seek --robustness 2000 \
  --license "$server?cfg=(persist:false,contentkey:$content,sl:2000)" \
  --file video.mp4 'video/mp4; codecs="avc1.4d401e"' cenc \
  --file audio.mp4 'audio/mp4; codecs="mp4a.40.2"' cenc
```

Open the printed URL in Summit. Allow the site, then repeat with the same
port to check that the answer was saved. For the lower level change both
instances of `2000` to `150`. For an audio-only check on a guest, omit the
video file and `--seek`.

Add `--embedded` to test a player on 127.0.0.1. Use `embed.localhost` for
the top page so the address bar offers the site panel. Also open the player
directly at `http://127.0.0.1:8791/player`. Run the server again for each
visit. Forgetting embed.localhost should remove just the embedded store
and prompt again when the page reloads.

The following checks need no media or licence URL. Run the script with one
of these options at a time and open the address it prints.

* On a default launch, use `--robustness 3000 --refused` and
  `--system com.microsoft.playready.recommendation.3000 --refused` separately.
  Both must fail during the capability check.
* `--denied` expects a successful capability check and refusal at
  `createMediaKeys()`. Choose Don’t allow for a fresh origin. Repeat with a
  proxy configured only for private windows and open a private window.
  Use a test proxy that can reach the page. The second run should refuse
  without asking.
* `--no-eme` checks that the APIs are absent in a Tor window.

### Require a hardware licence

Use the disposable video, server and content key above in the hardware-enabled
instance. The server enforces the minimum level independently of the browser.

```sh
python3 "$SUMMIT/tools/windows/test-playready.py" --seek --robustness 3000 \
  --license "$server?cfg=(persist:false,contentkey:$content,sl:3000)" \
  --file video.mp4 'video/mp4; codecs="avc1.4d401e"' cenc
```

Repeat with `--system com.microsoft.playready.recommendation.3000`
in place of `--robustness 3000`. Both checks must seek and play to the end.
As a control, leave `sl:3000` in the URL and change the requested robustness
to `2000`. The software module must not play the clip. For encrypted audio
and video together, package each with its own key ID and key and use the
test server's two-licence configuration with video at 3000 and audio at 2000.

## What was checked

On Windows 11 with a GeForce GTX 1080 Ti, 1 January 2027, the two hardware
requests above each played a 12-second H.264 and AAC sample with separate
SL3000 video and SL2000 audio licences, sought to 8 seconds and reached
the end. Requesting only software protection for the same licence levels
returned HTTP 500 from the test server. With the launch option unset,
both hardware requests were refused without a site prompt. This checks
the Microsoft test service. Commercial sites choose their own DRM systems.

On that same PC Windows reported hardware DRM support but no protected
HEVC or AES-128 CBC support. D3D11 offered ordinary HEVC Main and Main 10
at 3840 × 2160. The 12-second 4K Main 10 clip played without dropped frames.

On a PC with Windows 10 22H2 and Intel UHD Graphics, with Microsoft's test
server, 25 December 2026:

* 12 seconds of H.264 and AAC play to the end with licences for security level
  150 and 2000, with a seek, and with an unencrypted start. 287 of 288 pictures
  were drawn. The PC had no sound output: the sound itself was not heard.
* Hardware security (`3000`) and Widevine are refused.
* The picture is where it belongs, with the page's elements and the controls
  above it, also after scrolling, hiding and showing the tab, resizing the
  window and zooming. As screenshots show protected video black, this was seen
  with the unencrypted start of a file and protection switched off in a build
  of its own.
* A private window asks again and plays. Windows wrote only to its temporary
  store, which was gone within 15 seconds after the window closed.

What Windows connects to was checked on a Windows 11 virtual machine (26 December
2026), which can't show protected video but sets PlayReady up. All traffic was
recorded outside the machine, and the connections of each process inside it:

| What the page did | Question | PlayReady's connections | Kept on disk |
| --- | --- | --- | --- |
| Only asked whether PlayReady is there | None | None | Nothing |
| A new site made keys and a licence request, allowed after 30 s | Yes | None before the answer; then `go.microsoft.com` and `activation.playready.microsoft.com`, from the web process | The site's own folder |
| The same site after a restart | None | None | As before |
| A new site, refused | Yes | None | Nothing |
| Private window, question open for over 30 s, then allowed | Yes | None before the answer, then as above | A temporary folder, gone within 15 s after closing |
| Behind a proxy, new site and one allowed before | None, a notice | None | Nothing new |
| Tor window | None: there are no such functions | None | Nothing |
| Forget This Site with keys in use | Asks again at the next visit, with a new identity | As for a new site | Folder gone within 10 s |
| All site data cleared while a file was held open | | | Marked, and deleted after it was let go; at a start as well |
| One of two sites forgotten | | | The other site's folder stays |
| Cookies and site data cleared as Summit quits, 71 sites set up, one of them in use | | | No folder left |
| The question open: the page leaves for another site, or its window closes | Goes with the page | None | Nothing |

In five rounds of visiting three sites and clearing everything, the licence
requests of all 15 visits had other keys, signatures and session names. The
same in all of them were the key asked for, the version of PlayReady and the
names of its revocation lists. What Windows encrypts for the licence server
can't be read from outside: whether it names the PC to the server is not known.

On 29 December 2026 the integrated build ran in Summit on the Windows 11
guest. The level 150 AAC-only test ran to the end (12 seconds, muted). The
level 2000 H.264 and AAC test appended both tracks and received a usable
licence, then reported a decode error on the virtual display. The Windows 10
results above are from the earlier hardware run.

On that guest a capability check asked nothing. Refusal created no PlayReady
store. After approval Summit remembered the answer across a restart. Two
top-level sites embedding the same player and a direct visit to that player
had three separate stores. Forgetting one embedding site while its player
was open removed only its store and the page asked again. A proxy configured
only for private windows prevented setup there without a prompt. With a
direct connection a private window asked again. Its temporary store was
gone by the next launch. Clearing cookies and site data on quit removed
all four remaining stores.

The Windows 11 playback tests counted frames and checked playback time.
Visual inspection of protected pictures on Windows 11, protected HEVC
playback and a physical screen without HDCP remain unverified. A commercial
player that requested Widevine did not start playback on the Windows 11 PC.
