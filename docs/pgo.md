# Training Summit’s Haiku PGO profiles

[The manifest](../engine/pgo.json) selects counters by SDK name. The two
x86_64 builds have different SDKs, libraries and graphics paths. Keep their
profiles separate. A missing key gives CI an unprofiled build.

| SDK key | Target used for training | Renderer |
| --- | --- | --- |
| `x86_64-r1beta6` | Haiku R1/beta6 x86_64 under KVM | llvmpipe |
| `x86_64` | air/OS on the X399 | GTX 1070, NVK |
| `arm64` | air/OS on the ROCK 5 ITX | Mali-G610, Panfrost |

## Build and train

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
git clone --depth 1 --branch release/3.1 https://github.com/WebKit/Speedometer .cache/speedometer-3.1
python3 tools/bench/pgo-haiku.py train results/training
```

Training runs full Speedometer 3.1 twice and visits 14 sites with wheel
input. Review the recorded host, content type, height and distance in
`report.json`. Live sites can redirect, present a challenge or serve a
short response. A successful navigation alone says little about the work
done on the page.

Quit the test instance with `hey "$team" quit` and wait for the application
and its helpers to exit. Check the log for libgcov errors. Copy the resulting
`.gcda` files into a flat directory on the runner. Check the run counts of
several hot objects with the toolchain’s `gcov-dump` and inspect coverage
against the current `build.ninja`.

```sh
"$gcov_dump" "$counters"/*UnifiedSource-dom-1.cpp.gcda | grep OBJECT_SUMMARY
"$gcov_dump" "$counters"/*UnifiedSource-runtime-1.cpp.gcda | grep OBJECT_SUMMARY
python3 "$airos_ci/summit/pgo-coverage.py" "$build" "$counters"
tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -C "$counters" -cf - . |
    zstd -T1 -15 -o "$archive"
sha256sum "$archive"
```

CI reports how many WebCore and JavaScriptCore object paths have matching
counter files, including separate counts for layout, rendering, the JIT
tiers and other hot groups. This measures file coverage. GCC can still
discard counters for functions whose control flow has changed.

## Compare release builds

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
```

The runner checks all ten iterations and twenty suites, the benchmark’s
validity flag, cross-origin isolation and visibility at completion. It
keeps the raw score and the rounded display value. After Speedometer it
measures frame gaps at the view during the same wheel burst on MDN and the
Python documentation. Check the scroll distances before comparing timings.
Keep all scores and report their spread. Publish verified counter archives
under unique names in the [PGO release](https://github.com/airos-works/summit/releases/tag/pgo-profiles)
and verify each download against its checksum before updating the manifest.
