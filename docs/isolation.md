# What the fingerprint tests can match

On 14 December 2026 we investigated [the eight isolation issues](https://github.com/airos-works/summit/issues?q=is%3Aissue%20label%3Aisolation)
from the [isolating.org runs](fingerprinting.md). A site can charge points for
getting any result, even a result everyone shares. We compared the data
behind the hashes across two sites, reloads, processes and machines.

**Two changes came out of the comparison.** Protected Linux pages
could detect a font installed just for this test. OffscreenCanvas
also changed pixels on repeated reads with no intervening drawing.
We fixed both and corrected the privacy self-test for shared aliases.

## Scope and reproduction

We used Summit in an air/OS x86_64 QEMU VM, a Raspberry Pi 4 running
air/OS arm64, Android x86_64 and arm64 APKs on an x86_64 emulator, and
Linux x86_64 and arm64 under headless Weston. The Android emulator
translates the arm64 instructions. Linux arm64 ran in QEMU with TCG. The Pi needed the 2 December build because its loader could
not map the newer libraries. An initial Pi run crashed under memory
pressure. We reran with JIT disabled. The platform comparisons include
different builds and font sets. They cannot isolate a CPU effect.

The air/OS VM used the engine with the 2 ms clock change in 57909e98.
The Pi, Android and Linux comparisons used builds that still exposed
1 ms ticks. We rebuilt Linux x86_64 and air/OS x86_64 to test the
font and OffscreenCanvas changes. The measurements are small controlled comparisons, not
estimates of how many people share a fingerprint.

1. Serve `tests/fixtures/` on an isolated lab network. Load
   [isolation-lab.html](../tests/fixtures/isolation-lab.html) in a fresh
   profile. Use **Save private samples** after the page finishes.
2. Repeat on a different site in the same session, return to the first
   site, then restart in a fresh profile. Different ports alone do not
   give different sites. Run with protection off as a control.
3. Use `python3 tools/isolation-compare.py first.json second.json`
   (Python 3.10 or newer). Keep the input files private. They contain
   image, PCM, font and timing data. The comparison prints aggregates.
   The optional `?record=NAME` on a lab page sends its report to
   `/record/NAME` on the same server for automation. Omit it on a
   static server. Add `--check` to the comparison to fail on repeated
   read or edit errors. It requires both 2D contexts and checks offline
   audio when both pages expose it.
4. To test font enumeration, install the fixture's own
   [one-glyph font](../tests/fixtures/isolation-lab.ttf) in a disposable
   test environment before starting Summit. It draws a rectangle for
   lowercase m and advances 300 units per 1000 em. Check that the
   unrestricted browser can see it before interpreting a negative result.

## Canvas readback (#565)

The fixture draws a gradient, an arc and multilingual text. It reads a
192 × 24 strip from a 192 × 64 canvas, then does the same in a worker
with OffscreenCanvas. The second column counts pixels where any RGBA
channel changed. The third counts individual channels that still differ
after discarding the lowest three bits.

| Pair | Changed pixels | Changed channels after masking |
| --- | ---: | ---: |
| air/OS VM, return to same site | 0% | 0% |
| air/OS VM, different sites | 9.74% | 1.38% |
| air/OS VM, fresh profile and process | 10.33% | 1.44% |
| Linux x86_64, restart | 9.96% | 1.63% |
| Android arm64 emulator, different sites | 9.57% | 1.41% |
| air/OS VM vs Linux x86_64 | 22.18% | 12.28% |

The first page and worker samples matched. On the page, repeated reads
were stable, a single-pixel edit round-tripped exactly and PNG export
decoded at the original size. In a protected worker, the second read
changed the pixels again. We reproduced that on all three platforms.
Some edits changed by up to three levels. The same test with protection
off was stable.

Offscreen 2D already tracks where a draw happened. We changed readback
to use those regions, like an ordinary 2D canvas. The previous path
reprocessed the whole buffer even when nothing had changed. On the
rebuilt air/OS and Linux x86_64 engines we verified repeated reads, exact edits, drawing in one corner
without changing distant pixels, worker PNG export and continuing
differences between sites or fresh processes. In the patched VM, the
worker sample changed at 8.83% of pixels across sites and 9.18% after
restart. Returning to the first site changed none. A fuzzy comparison
could still group similar renderers. This test cannot identify a person within
a group.

We modeled independent noise up to ±8 in every RGB channel in a
scratch editor, including in Hardened mode. On the VM it changed 69%
of all channels and moved the edited pixel by up to six levels after
PNG export and reimport. The two images still had cosine similarity
0.99938. The original drawing was unchanged. Increasing the noise this
way costs editing fidelity and leaves the broad pattern. We kept it
out of the browser.

## Offline audio (#566)

We rendered a triangle oscillator through a compressor twice at
44.1 kHz and once at 48 kHz. The comparison uses 4096 float samples
starting at frame 4096. The cosine divides the dot product by the two
sample norms, so a change in overall gain cancels out.

In the VM the same-site repeat was identical. Every sampled value
changed between sites and between fresh profiles. Cosines were
0.99957–0.99960 at both rates. The VM against the Pi, Android and
both Linux architectures gave similarly high values. Even the signs agreed on all 4096
samples at 44.1 kHz. The pattern survives normalization but did not
separate these platforms reliably. Offline rendering does not exercise
the speaker or driver.

Both channel APIs agreed, repeated renders matched, explicit rates
were honored and writing back four known samples preserved them.
**Test silent playback** exercises the live destination after a user
gesture. On air/OS the 250 ms oscillator completed at both rates, with
the audio clock advancing 253 and 251 ms. This checks scheduling,
not audible output. Hardened mode already withholds Web Audio on
air/OS. We verified that absence and kept ordinary editing intact.

## JavaScriptCore (#567)

The original 16 values rounded to 15 decimal places agreed across the
test platforms, in the page and worker, before and after warming up the
loop. On air/OS x86_64 we also ran with JIT off and with DFG disabled.
These are configuration checks. We did not trace which optimized tier
compiled a particular call.

A sweep over 128 inputs found differences in sin, acos, atan and tanh
between air/OS and Linux x86_64. Android differed from air/OS in tanh.
The Pi agreed with the air/OS VM on this sweep. Linux arm64 agreed
with Linux x86_64, and the two Android APKs agreed with each other. JavaScriptCore's
MathCommon.h delegates these functions to the platform math library.

To reproduce the deterministic experiment, run
`python3 tools/isolation-math.py /path/to/WebKit > math.html` with the
pinned checkout. Open the generated page locally. Each test gets a new
frame because tests can delete global Math. Keep this generated file
out of the repository.

The experiment substitutes a fixed continued fraction for tanh on
[−1, 1] and delegates everything else. Both versions passed all 327
bundled Test262 Math files in this page harness. Of 2049 evenly
spaced inputs, 792 native results differed between the VM and Linux.
The experimental results agreed. Against 60-decimal-digit mpmath
values rounded to double, maximum error was two units in the last
place for native math and one for the experiment on this grid.

| Median ms for 500,000 calls after the first batch | Native | Experiment |
| --- | ---: | ---: |
| air/OS x86_64 | 16 | 18 |
| air/OS Pi, JIT off | 422 | 1911 |
| Linux x86_64 | 12 | 14 |
| Android x86_64 emulator | 62 | 104 |

The Test262 and accuracy runs covered the four configurations in
the table and the translated Android arm64 APK. Linux arm64 ran the
page and worker sweeps only. These timings compare a JS method to a built-in. The restricted
domain, the large interpreter cost and the other differing operations
make this unsuitable as a general replacement.

## Named fonts and fallback (#568)

On Linux we installed Summit Lab alongside the system fonts. Before
the fix the test string with that family measured about 385 CSS pixels
instead of the missing family's 506. A local FontFace loaded too. The
protected matcher now checks family names before consulting the typeface
cache. The named test face and DejaVu Sans both fell back, local loading
failed and a downloaded copy of the test font still measured exactly
48 px for four m's. CSS, canvas and worker measurements agreed.
Disabling protection restored the installed face in CSS, local
loading, page canvas and worker canvas. Workers without a computed
style had previously started with restricted lookup even in that case.

On air/OS and the patched Linux build, Arial, Verdana and Tahoma
matched sans-serif, Georgia matched serif and Courier New matched
monospace across all three fallback orders. The built-in privacy test
now checks these mappings. A different installed face taking over an
alias still fails the check. Android retains its AOSP mapping, including
a Courier New width different from monospace. The older Pi predates
the shared aliases.

FontFaceSet.check returned true even for the invented missing name.
We used actual widths and local loading to test availability. Changing
element language between English, Arabic, Japanese and Traditional
Chinese did not change the tested integer widths within a machine.
Arabic text in 40 px sans-serif measured 83 px on air/OS, 94 on the
Android emulator and 109 on Linux. Integer widths and fallback glyphs
can still distinguish font sets. The fix does not replace the system
fallback renderer or guarantee identical results across system locales.

## Timing (#569)

In five protected VM visits across two sites and two profiles, page and
worker performance.now advanced in 2 ms steps. Date.now still ticked
at 1 ms and both resource and navigation entries contained odd
millisecond values. A 500-pair loop saw a performance tick in only
4 of 50 page trials and 4 of 50 worker trials. A zero result here does
not mean the clock stopped.

After two warmups the median time for the fixed 4 MiB memory loop
was 10 ms in each of those visits. Sixteen WebGL clear/finish pairs
took 18–20 ms. Under different load the rebuilt VM gave 16 and 33 ms
for the loop and 28–30 ms for the graphics work. The Linux container
gave 8 ms and 4–5 ms, the Android x86_64 emulator 27–34 ms and
3–5 ms. The software renderer, JIT and scheduler all matter. These
numbers cannot reliably establish GPU speed, cache size, GC activity
or temperature.

The frame interval median was 16 ms on the VM. We modeled rounding
all timestamps down on the same grid for a 120 Hz game loop. At 2,
4 and 8 ms all 120 samples stayed distinct. At 16 ms 58 successive
samples repeated. Reading a clock rounded down to 8 ms can understate
elapsed time by almost 8 ms even though the media scheduler still
runs at the requested rate. The live audio test above also shows why
a completion callback's wall time is not a sample clock.

Keep the existing 2 ms policy and Tor's coarser 100 ms policy. A
process-wide change to Date or the resource timing helper would also
affect unprotected pages. Any follow-up should carry each context's
precision through timing entry creation, preserve ordering and zero
sentinels, and avoid rounding actual playback or input scheduling.

## Display (#570)

[The viewport experiment](../tests/fixtures/isolation-viewport.html)
centers a real frame in the available area. It rounds widths down in
100 px steps, or 40 below 600, and heights in 100 px steps. It leaves
widths below 320 and heights below 300 alone. Resize the host or zoom,
then press the button inside the margins to test pointer delivery.

Across seven sizes per run the child layout, visual viewport, size media
queries and DOM hit tests agreed on the VM and Android emulator. In
a 411 × 725 Android viewport the child got 400 × 700 at 2.625 dppx.
The VM's synthesized clicks reached the button at 100% and 125% zoom.
At 125% the resolution query for the reported ratio of 1.25 failed.
In both environments screen dimensions still gave away the host size.

For a simple entropy check we gave ten example sizes per class equal
weight and computed Shannon entropy over width, height and pixel ratio.
This is a sensitivity test, not a population estimate.

| Example set | Exact | Bucketed with real ratio | Bucketed dimensions alone |
| --- | ---: | ---: | ---: |
| Desktop | 3.32 bits | 3.32 | 3.32 |
| Phone | 3.32 bits | 2.92 | 1.92 |

Desktop inputs were 1280×720, 1280×800, 1366×768, 1440×900 @2,
1536×864 @1.25, 1600×900, 1920×1080, 1920×1200, 2560×1440 and
1024×768, otherwise at 1. Phone inputs were 360×800, 360×780,
360×740 and 375×812 at 3, then 384×854 @2.8125, 393×873 @2.75,
400×880 @2.7, 412×915 and 412×892 at 2.625, and 432×960 @2.5.

Do not offer this as a protection switch. The prototype demonstrates
the layout cost and the remaining signals. A native implementation
would need to size the top-level view and coordinate screen metrics,
media queries, zoom and input transforms. Hiding the ratio in JS alone
would give conflicting answers.

## Do Not Track and Global Privacy Control (#571)

Keep DNT unset and decline a separate legacy switch. The
[W3C DNT note](https://www.w3.org/TR/tracking-dnt/) describes a broad
tracking preference. [MDN marks the API deprecated](https://developer.mozilla.org/en-US/docs/Web/API/Navigator/doNotTrack).
[Global Privacy Control](https://www.w3.org/TR/gpc/) expresses a
different choice about sale or sharing of personal information. Enabling
GPC should not silently add a second preference. A rare additional
header also gives sites another way to group users.

The air/OS self-test observed Sec-GPC on every request in two runs
(16 of 16 and 15 of 15) and the JS property was true. The lab also saw
true in the worker and no DNT in the page, worker or request. On the Android and Linux builds the JS
value was true but the cleartext LAN request lacked Sec-GPC. WebKit
checks for a potentially trustworthy origin there. The Haiku session
also sets the header on ordinary HTTP. No GPC behavior changed. The
checker gives no credit for GPC and Summit forgoes its three-point
DNT deduction.

## Network identity (#572)

We ran the [proxy fixture](../tests/privacy-proxy/README.md) in the
air/OS VM with direct access, HTTP and remote-DNS SOCKS5 proxies,
and a Tor window. All 13 routed probe pages completed. The HTTP and
SOCKS runs each covered named, address-literal and secure pages in
normal and private windows. The thirteenth was the onion page.
The Tor stand-in forwards to the controlled SOCKS listener. This tests
the browser's routing and isolation up to that listener. It makes no
claim about a public Tor exit, its latency or its location.

| Route | Observed at the controlled endpoints |
| --- | --- |
| Direct | Origin saw the client route. WebRTC offered masked local names. |
| HTTP and SOCKS5 | Normal and private windows used the relay for named and address-literal probes, including frames, media, WebSocket and secure service-worker fetches. ICE emitted no candidates. |
| Tor window | The onion test used the SOCKS relay with an isolation username. RTCPeerConnection was absent. |

We captured the guest's traffic at the virtual NIC. The positive
control produced DNS queries in both captures. No probe name appeared
in local DNS on the proxy or Tor runs. No unexpected direct fixture
connection or UDP probe was observed on those routes. DNS was checked
with secure DNS off. SOCKS with deliberate local resolution is a
different configuration.

The direct and proxied TLS requests negotiated TLS 1.3 and HTTP/1.1
with a server offering only HTTP/1.1. That agreement cannot rule out
differences in ClientHello, HTTP/2 or QUIC. A tunnel can leave the
browser's TLS handshake visible to the destination. An endpoint also
sees the connecting address and can measure round trips. A time-zone
mismatch alone does not establish VPN use. We kept direct connections
available and made no transport impersonation change. Exit time zone
and Android WebRTC controls remain tracked in
[#520](https://github.com/airos-works/summit/issues/520) and
[#543](https://github.com/airos-works/summit/issues/543).
