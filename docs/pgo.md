# Training Summit’s PGO profiles

Every engine Summit ships is optimized with a profile of typical use: which
functions are hot, which way branches go and, with Clang, which targets
indirect calls reach. [The manifest](../engine/pgo.json) names each
profile by key (a file of the [PGO release](https://github.com/airos-works/summit/releases/tag/pgo-profiles)
and its SHA-256). A missing key gives CI an unprofiled build.

| Key | Compiler | Target used for training | Renderer |
| --- | --- | --- | --- |
| `x86_64-r1beta6` | GCC | Haiku R1/beta6 x86_64 under KVM | llvmpipe |
| `x86_64` | GCC | air/OS on the X399 | GTX 1070, NVK |
| `arm64` | GCC | air/OS on the ROCK 5 ITX | Mali-G610, Panfrost |
| `linux-x86_64` | Clang | the Linux build container on the build server, headless | llvmpipe |
| `windows-x86_64` | clang-cl | Windows 11 in a virtual machine | WARP |
| Android arm64 | Clang (NDK) | a phone ([android.md](android.md)) | its GPU |

The two Haiku x86_64 builds have different SDKs, libraries and graphics
paths: keep their profiles separate.

## The shared workload

All platforms train on the same workload (#612), defined in
[`tools/pgo/workload.json`](../tools/pgo/workload.json) and served by
[`tools/pgo/serve.py`](../tools/pgo/serve.py). It is made of segments, each
started from one URL (`/__pgo/segment/NAME`) in any browser:

| Segment | What runs | Runs | Weight |
| --- | --- | ---: | ---: |
| `speedometer` | Speedometer 3.1 | 3 | 6 |
| `jetstream` | JetStream 3.0 (JavaScript, WebAssembly, the JIT tiers' own code) | 1 | 1 |
| `motionmark` | MotionMark 1.3.1 (canvas, SVG, CSS, path drawing) | 1 | 1 |
| `pages` | the local training pages, below | 2 | 2 |
| `sites` | six live sites, each loaded and scrolled for 15 s | 1 | 1 |

The training pages ([`tools/pgo/pages`](../tools/pgo/pages)) drive
themselves, so they work the same everywhere and give the same work on every
run: a long article (scrolling, selection, links within the page and back,
theme and text-size changes), a grid of 600 cards (column changes, filtering,
transforms read back in the same frame, cards added and removed), a table of
1,500 rows (sorting by column, a search box typed into, JSON both ways and a
large JSON response rendered from a template), a form (typing through the
editing commands, rich text, validation, a background save and a real
submission), a canvas chart (paths, gradients, text, shadows, clipping,
image data, PNG and JPEG encoding; then a WebGL scene textured from it) and
a single-page application (a router on `pushState` and `popstate`,
`localStorage`, observers, IndexedDB, and a frame that a service worker
serves and fills from its cache). They go from one
to the next by navigation, then back through the history (the application's
own entries, then pages from the back/forward cache or loaded again) and
forward. The server fills the article, grid and table into the pages, so the
HTML parser sees large documents. A driver that can adds real input: wheel
notches over the pages and the sites, and keys while a page's title asks for
them (`[keys]`).

The benchmarks are served from their own checkouts, unchanged, with a small
script added to each start page that reports the result and moves on:

```sh
git clone --depth 1 --branch release/3.1 https://github.com/WebKit/Speedometer .cache/speedometer-3.1
git clone --depth 1 --branch JetStream3.0 https://github.com/WebKit/JetStream .cache/jetstream-3.0
git clone --depth 1 --branch release/MotionMark1.3.1 https://github.com/WebKit/MotionMark .cache/motionmark-1.3.1
```

Train each segment in a fresh browser whose counters go to a place of their
own, then merge the captures with their weights:
`tools/pgo/merge.py clang OUT.profdata DIR` (`llvm-profdata merge
-weighted-input`) or `tools/pgo/merge.py gcc OUT_DIR DIR`. A weight
multiplies a capture's counts, so a segment's share does not depend on how
long it ran on a given machine. GCC captures are merged by `merge.py` itself,
as libgcov merges runs: Haiku's `gcov-tool` (GCC 13.3) stops with an internal
compiler error on the value-profile counters in `merge -w` and `rewrite -s`.

Check every capture before it is used: `tools/pgo/check-capture.py clang
FILE.profdata` or `gcc DIR --build BUILD_DIR` fails on an empty or corrupt
capture and on one in which functions that only one process runs have no
counts: the web process's HTML and JavaScript parsers, style, layout and
baseline JIT, the network process's resource loads and the UI process's
page proxy (the checks in `workload.json`). With `--merged` (the merged
profile) the DFG, FTL and B3, WebAssembly and canvas code must have counts
too. A capture whose counters were lost, as in the September 2026 retrain,
fails here instead of making a slower engine.

For comparing builds, the `pageload` segment loads each training page ten
times and reports its Navigation Timing and first paint
(`OUT/serve/reports.jsonl`), and one run of `speedometer`, `jetstream` and
`motionmark` each gives their scores (`OUT/serve/NAME-1.json`).

## Haiku and air/OS (GCC)

### Build and train

Use the same patched WebKit tree, compiler, SDK, dependencies, application
and normal graphics settings for all builds of a given target. Keep a copy
of the previous manifest for the baseline. Use independent build directories
and package each engine with its own WebProcess and NetworkProcess.

Start from the options in [the CI engine build](https://github.com/airos-works/airos-ci/blob/main/summit/build-engine.sh).
For the training build replace the profile options with
`-DSUMMIT_PROFILE_GENERATE=/absolute/path/on/target/gcda -DSUMMIT_PROFILE_USE=`.
The first path is an empty directory writable by the browser and helpers.
GCC’s `-fprofile-prefix-path` makes the counter names relative to the build
directory. All processes must use the same lock file on the target.

Launch a fresh test instance with `SUMMIT_GCOV_DUMP=1`,
`SUMMIT_GCOV_LOCK=/absolute/path/on/target/gcov.lock`, `SUMMIT_MCP=1`,
`SUMMIT_MCP_LOCAL=1`, `SUMMIT_MCP_PORT=7828` and a fresh
`SUMMIT_MCP_TOKEN`. Pass `--testing --profile /new/test/profile about:blank`.
Check the paths with `listimage` for the application and both types of
helper. Wait for `content blocker: ready` in the browser log.

On the runner, set `MCP_TOKEN` to that instance’s token. With an SSH
connection to the target the following forwards keep both servers on
loopback. Run the first command in a separate terminal.

```sh
ssh -N -L 127.0.0.1:7828:127.0.0.1:7828 -R 127.0.0.1:8931:127.0.0.1:8931 "$target"
export MCP_URL=http://127.0.0.1:7828/mcp
python3 tools/bench/pgo-haiku.py train results/training-speedometer --segment speedometer
```

Train one segment of [the shared workload](#the-shared-workload) per
instance (`--segment NAME`, the checkouts in `.cache`, `--bench` for
others). The driver serves the workload itself on `--port` and adds wheel
input and keys. For each segment start a fresh instance whose counters go
to a directory of its own: libgcov puts `GCOV_PREFIX` in front of the
compiled-in path after removing `GCOV_PREFIX_STRIP` of its directories, so
with `-DSUMMIT_PROFILE_GENERATE=/boot/home/pgo/gcda`, `GCOV_PREFIX=/boot/home/pgo/speedometer
GCOV_PREFIX_STRIP=4` writes `/boot/home/pgo/speedometer/*.gcda`. For the
`sites` segment review the recorded host, content type, height and
distance in `report.json`: live sites can redirect, present a challenge or
serve a short response, and a successful navigation alone says little
about the work done on the page.

Quit the test instance with `hey "$team" quit` and wait for the application
and its helpers to exit. Check the log for libgcov errors. Copy each
segment's `.gcda` files into a flat directory on the runner (`DIR/NAME/`),
check each capture, merge them with their weights, check the result and
inspect coverage against the current `build.ninja`.

```sh
export GCOV_DUMP=$cross/x86_64-unknown-haiku-gcov-dump
for name in speedometer jetstream motionmark pages sites; do
    python3 tools/pgo/check-capture.py gcc "$captures/$name" --build "$build"
done
python3 tools/pgo/merge.py gcc "$counters" "$captures"
python3 tools/pgo/check-capture.py gcc "$counters" --build "$build" --merged
python3 "$airos_ci/summit/pgo-coverage.py" "$build" "$counters"
tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -C "$counters" -cf - . |
    zstd -T1 -15 -o "$archive"
sha256sum "$archive"
```

Without `--segment`, `pgo-haiku.py train` runs the earlier recipe in one
instance: Speedometer 3.1 twice and 14 live sites.

CI reports how many WebCore and JavaScriptCore object paths have matching
counter files, including separate counts for layout, rendering, the JIT
tiers and other hot groups. This measures file coverage. GCC can still
discard counters for functions whose control flow has changed.

### Compare release builds

Clear `SUMMIT_PROFILE_GENERATE` for both builds. For the baseline set
`SUMMIT_PROFILE_USE` to the previous SDK-specific profile directory, or
leave it empty for an SDK without a profile. For the candidate use the
directory extracted from the new archive. The package’s
`documentation/packages/summit_webkit/build.json` records the full Haiku
revision, SDK name and archive SHA-256, with `pgo` set to `null` for a
build without counters.

Alternate the two builds on the same target. Start each run with an empty
browser profile, no other Summit running and the same viewport. Omit the
gcov variables. Use a new result directory for each run.

```sh
python3 tools/bench/pgo-haiku.py measure results/candidate-1
python3 tools/bench/pgo-haiku.py measure results/candidate-1-more --segment jetstream --segment motionmark --segment pageload
```

With both builds as bundle folders on one target,
`tools/bench/compare-builds.py` does the alternation, fresh profiles,
settling and paired statistics in one command (see
[Before a release](performance.md#before-a-release)).

The runner checks all ten iterations and twenty suites, the benchmark’s
validity flag, cross-origin isolation and visibility at completion. It
keeps the raw score and the rounded display value. After Speedometer it
measures frame gaps at the view during the same wheel burst on MDN and the
Python documentation. Check the scroll distances before comparing timings.
Keep all scores and report their spread. Publish verified counter archives
under unique names in the [PGO release](https://github.com/airos-works/summit/releases/tag/pgo-profiles)
and verify each download against its checksum before updating the manifest.

### Checking the air/OS x86_64 Clang candidate (#776)

The candidate in [3b1d50658](https://github.com/airos-works/summit/commit/3b1d50658)
uses the 23 December air/OS capture, with paths rewritten for CI.
The compressed file is `summit-pgo-x86_64-20261223.profdata.zst`.
Check its digest against that revision before unpacking it.

```sh
set -e
archive=summit-pgo-x86_64-20261223.profdata.zst
expected=$(git show 3b1d50658:engine/pgo.json | python3 -c 'import json,sys; print(json.load(sys.stdin)["x86_64"]["sha256"])')
printf '%s  %s\n' "$expected" "$archive" | sha256sum --check -
zstd -dc "$archive" > candidate.profdata
python3 tools/pgo/check-capture.py clang candidate.profdata --merged --llvm-profdata llvm-profdata-20
```

On 28 December the candidate matched the digest and all capture checks
passed with 106,623 functions carrying counts. This verifies the training
data. Before changing the compiler in the shipping manifest, build and
test a current package with that profile, including the hardware run
in [#776](https://github.com/airos-works/summit/issues/776), and verify the
profile is downloadable from the pinned release URL.

## Linux (Clang)

`tools/linux/build-engine.sh` builds an instrumented engine with
`SUMMIT_LINUX_PGO=generate` and an optimized one with
`SUMMIT_LINUX_PGO=use:/PATH.profdata` (OptionsWPE.cmake's
`SUMMIT_ANDROID_PGO_*` options, which Android had first), with ThinLTO on
x86_64 ([linux.md](linux.md#building)). CI fetches the profile
`engine/pgo.json` pins for the architecture (`linux-x86_64`;
`tools/pgo/fetch-profile.py`, checked against its SHA-256) and prints
its check in the build log: how many functions with counts each hot group
has.

For x86_64, build and train in the Linux build container on the same machine.

```sh
export SUMMIT_LINUX_ROOT=... SUMMIT_PGO_BENCH=$PWD/.cache SUMMIT_PGO_CPUS=40-47
SUMMIT_LINUX_PGO=generate tools/linux/run.sh tools/linux/build-engine.sh x86_64
cp -a $SUMMIT_LINUX_ROOT/engine/x86_64 $SUMMIT_LINUX_ROOT/engine-generate
tools/pgo/linux.sh train $SUMMIT_LINUX_ROOT/engine-generate results/linux-train
```

`tools/pgo/linux.sh` runs each segment in a fresh windowless browser
(`tools/pgo/linux-trainer.c` on WPE's headless platform, Mesa's software
renderer, web processes without their sandbox), adds wheel input and keys,
merges each segment's `.profraw` files, checks the captures and writes the
weighted `merged.profdata`. The instrumented processes write their counters
every 10 seconds; the trainer waits 25 seconds at the end of each segment for
the last write. `tools/pgo/linux.sh measure ENGINE_DIR OUT` runs one
Speedometer, JetStream and MotionMark and the page loads on any engine.

For arm64, cross-build with the same generate command and an `arm64`
argument. Copy `engine/arm64` and `deps/arm64` together under a private
`SUMMIT_LINUX_ROOT` on an arm64 Linux machine. Use the same Summit checkout
and benchmark versions there. Build the native training container and run
the workload on the board, choosing CPUs available on it.

```sh
. tools/linux/env.sh
docker build -t "$SUMMIT_LINUX_IMAGE" -f tools/linux/Dockerfile tools/linux
SUMMIT_PGO_CPUS=0-3 tools/pgo/linux.sh train "$SUMMIT_LINUX_ROOT/engine/arm64" results/arm64
```

Return `results/arm64/merged.profdata` to the cross-builder. Compare the
baseline, profile alone and profile with `SUMMIT_LINUX_LTO=thin` using
`measure` on the same board before pinning a `linux-arm64` profile. The
training script checks the engine architecture before starting Docker.
For the comparison, install the three engines in separate directories
with the same dependencies. On the native host, run the command below
with a new output directory. It rotates the first build each round,
keeps all raw reports and writes the paired scores to `scores.csv` (#1341).

```sh
SUMMIT_PGO_CPUS=0-3 tools/pgo/compare-linux.py baseline pgo pgo-thin results/paired
```

Clang names a function local to its file by the path of the file compiled,
so a profile only fits an engine built from the same source and build
directories. Build the instrumented and the optimized engine in the same
directories, or rewrite the paths with `tools/pgo/remap-profdata.sh`.
Publish a profile with CI's paths:

```sh
tools/pgo/remap-profdata.sh merged.profdata linux-x86_64.profdata \
    "$SUMMIT_LINUX_ROOT/webkit-src=/data3/airos/summit-linux-ci/webkit-ci" \
    "$SUMMIT_LINUX_ROOT/build/engine-x86_64=/data3/airos/summit-linux-ci/build/engine-x86_64"
zstd -19 linux-x86_64.profdata -o summit-pgo-linux-x86_64-DATE.profdata.zst
sha256sum summit-pgo-linux-x86_64-DATE.profdata.zst
```

Ninja does not track a profile's contents: a new profile has a new name
(fetch-profile.py names it by its SHA-256), so the flags change and the
engine is compiled again.

On the same instrumented engine, the shared workload's default weights
and the previous air/OS mix (Speedometer twice, the site visits three
times) gave the same Speedometer 3.1 score with ThinLTO, 11.01 and
11.14 in ten alternating rounds (medians 11.17 and 11.18; the
difference is within the noise). In one run each, JetStream was equal,
and MotionMark and the page loads were a little better with the new mix
(198.7 against 185.1, and 601 against 614 ms). CI uses the broader mix.
Speedometer improved 27% over the unprofiled engine
([performance.md](performance.md#19-december-2026--linux-engine-with-pgo-and-thinlto-610-612)).
arm64 needs arm64 hardware for training: under
emulation the engine runs far too slowly for the timing-driven parts of the
workload (JIT tier-up, animation frames, the benchmarks' own pacing) to
resemble real use, so the arm64 engine has no profile yet.

## Android and Windows

For Android arm64, [record-profile.py](android.md#profile-guided-optimization-arm64)
automates two Speedometer runs and the six scrolled sites on a phone.
To train with the full workload by hand, serve it on the host and forward the
port (`adb reverse tcp:8940 tcp:8940`), open
`http://127.0.0.1:8940/__pgo/segment/NAME` in the instrumented app, wait
for `OUT/serve/NAME.done`, then stop the app, collect and clear `files/pgo`
([android.md](android.md#profile-guided-optimization-arm64)), merge the
segment's `.profraw` files into `NAME.profdata` with the NDK's `llvm-profdata`
and go on with the next segment. Then `merge.py clang` and
`check-capture.py clang` as above.

### Windows (clang-cl, #611)

CI's cross-build fetches the `windows-x86_64` profile as Linux's does and
prints its check in the build log. Build an instrumented engine
(`SUMMIT_WINDOWS_PGO=generate tools/windows/build-engine.sh`, with a
`SUMMIT_WINDOWS_ROOT` of its own), stage it with a normal `Summit.exe`, copy
it to a Windows test account and train from the build server:

```sh
tools/windows/pgo-guest.py OUT --ssh 'ssh -p PORT -i KEY USER@127.0.0.1' \
    --exe 'C:\path\Summit.exe' --checkouts .cache
```

It runs each segment in a fresh browser on the account's desktop, collects
the counters (`wtf/win/SummitPGOWriter.h` writes them every 10 seconds),
checks each capture with the names clang-cl gives functions
(`check-capture.py --names msvc`) and merges them to `OUT/summit.profdata`.
There is no wheel or key input. Local functions are named by their source
path, as on Linux, so give the profile CI's paths (the resolved ones, as
in the build's `compile_commands.json`) before publishing it:

```sh
LLVM_PROFDATA=llvm-profdata-20 tools/pgo/remap-profdata.sh OUT/summit.profdata windows-x86_64.profdata \
    "$ROOT/webkit=$CI_ROOT/webkit" "$ROOT/engine=$CI_ROOT/engine" "$ROOT/port=$CI_ROOT/port"
```

Then publish it under a new name and enter its address, SHA-256 and how it
was trained as `windows-x86_64` in `engine/pgo.json`:

```sh
zstd -19 windows-x86_64.profdata -o summit-pgo-windows-x86_64-DATE.profdata.zst
sha256sum summit-pgo-windows-x86_64-DATE.profdata.zst
gh release upload pgo-profiles summit-pgo-windows-x86_64-DATE.profdata.zst
```

The next CI run compiles the whole engine again. Before the entry changes,
compare the old and the new profile with Speedometer in alternating runs
([windows.md](windows.md#optimization-of-the-engine-611)).

**When a new profile is due.** An old one never breaks the build. Clang drops
the counts of a function whose control flow has changed and compiles new
functions without counts, and the engine's options silence the warnings about
both. Speed is lost bit by bit instead, and nothing in the build log says so:
CI's check looks only at the profile, not at how well it fits the source.
Train again

- after a merge of upstream WebKit or another change of many engine files,
- after a change of Clang's major version, whose profile format or function
  hashes can differ,
- when a change moves hot code (parser, style, layout, painting, JIT), or
- when Speedometer falls against an older package in alternating runs.

`tools/pgo/check-fit.py BUILD_DIR` shows how old a profile has become. It
compiles about fifty units with hot code again, with the compiler's warnings
about the profile on, and prints how many functions have changed or are new
and what share of the counts the changed ones held. It needs a
configured Clang build that uses a profile, writes nothing into it and takes
about eight minutes with four jobs on a busy server. It has been tried on Linux
x86_64 and Android arm64. The Windows cross-build uses different compiler
options and is unsupported. For Linux, run

```sh
. tools/linux/env.sh
tools/linux/run.sh python3 tools/pgo/check-fit.py "$SUMMIT_LINUX_ROOT/build/engine-x86_64"
```

For Android, use the same host paths as the build and the NDK's tools.

```sh
LLVM="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
tools/pgo/check-fit.py "$SUMMIT_ANDROID_ROOT/build/engine-arm64" \
    --llvm-profdata "$LLVM/llvm-profdata" --llvm-nm "$LLVM/llvm-nm"
```

On 27 December 2026, 47 sampled units covered 12.2 % of the Android
profile of 13 December. Of 12,186 functions, 592 had changed, including
54 of the 500 hottest. They accounted for 21 % of counts in the sample.
The sample measures coverage loss. Compare alternating runs on a phone
to measure the effect on speed.

On 25 December 2026 the Linux x86_64 profile of 18 December, made before the
merge of upstream WebKit on the 19th, had lost 29 % of the counts in that
sample: 953 of 11,785 functions had changed, 80 of the 500 hottest among them,
and 1,555 were new. Another sample of units gave 21 %. What that costs in
speed was not measured. `--warn-above PERCENT` makes the script fail above a
limit, for a warning in CI; CI doesn't run it yet.

A profile for a native build (`native-build.ps1`, `pgo-train.ps1`) has that
machine's paths and compiler version; it does not fit the cross-build.
